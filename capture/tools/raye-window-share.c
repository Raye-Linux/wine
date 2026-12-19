/*
 * raye-window-share: the desktop's windows, for window capture in Windows
 * programs that Raye lets list them.
 *
 * KWin lists windows (org_kde_plasma_window_management) and streams one
 * of them (zkde_screencast_unstable_v1) only for programs a desktop file
 * grants those interfaces to: this helper is one, and the Wine side never
 * is. It answers on $XDG_RUNTIME_DIR/raye-window-share, one request per
 * line:
 *
 *   LIST            W <tab> uuid <tab> pid <tab> width <tab> height <tab>
 *                   app id <tab> title, one line a window, then END
 *   STREAM <uuid>   NODE <pipewire node> once KWin streams it, or FAIL; the
 *                   stream lasts until the connection closes (CLOSED if the
 *                   window goes first)
 *
 * Only processes started with RAYE_WINDOW_SHARE=1 in their environment
 * are answered: Raye's launcher sets it for the programs whose profile
 * asks for it, so other Windows programs cannot read the desktop.
 * Windows that ask not to be captured, and Wine's own (Windows programs
 * already see those), are never listed. It quits a minute after its last
 * client.
 *
 * Copyright 2026 Raye Linux
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>

#include "plasma-window-management-client.h"
#include "zkde-screencast-unstable-v1-client.h"

#define MAX_CLIENTS 32
#define IDLE_QUIT_S 60

#define STATE_MINIMIZED    0x2
#define STATE_SKIPTASKBAR  0x1000
#define STATE_EXCLUDED     0x200000   /* exclude_from_capture */
#define POINTER_EMBEDDED   2

struct window
{
    struct window *next;
    struct org_kde_plasma_window *proxy;
    char *uuid, *title, *app_id, *resource;
    uint32_t pid, state;
    int width, height;
};

struct client
{
    int fd;
    char in[1024];
    size_t in_len;
    struct zkde_screencast_stream_unstable_v1 *stream;
};

static struct wl_display *display;
static struct org_kde_plasma_window_management *management;
static struct zkde_screencast_unstable_v1 *screencast;
static struct window *windows;
static struct client *clients[MAX_CLIENTS];   /* stream callbacks hold the pointer */
static int client_count;
static time_t last_client;

static void set_str( char **dst, const char *src )
{
    free( *dst );
    *dst = strdup( src ? src : "" );
}

/* tabs and line ends would break the line protocol */
static void put_field( char *buf, size_t size, size_t *len, const char *s )
{
    for (; *s && *len + 1 < size; s++) buf[(*len)++] = (*s == '\t' || *s == '\n' || *s == '\r') ? ' ' : *s;
}

static void send_line( struct client *c, const char *line )
{
    size_t len = strlen( line ), done = 0;
    while (done < len)
    {
        ssize_t n = send( c->fd, line + done, len - done, MSG_NOSIGNAL );
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return;
        done += n;
    }
}

/* Wine maps a Windows program's window with its .exe as the class */
static int is_wine_window( const struct window *w )
{
    const char *names[] = { w->app_id, w->resource };
    unsigned int i;

    for (i = 0; i < 2; i++)
    {
        size_t len = names[i] ? strlen( names[i] ) : 0;
        if (len > 4 && !strcasecmp( names[i] + len - 4, ".exe" )) return 1;
    }
    return 0;
}

static int listable( const struct window *w )
{
    if (!w->title || !w->title[0] || w->width <= 0 || w->height <= 0) return 0;
    if (w->state & (STATE_SKIPTASKBAR | STATE_EXCLUDED)) return 0;
    if (w->pid == (uint32_t)getpid()) return 0;
    return !is_wine_window( w );
}

/* --- windows --- */

static void win_title( void *data, struct org_kde_plasma_window *p, const char *title ) { set_str( &((struct window *)data)->title, title ); }
static void win_app_id( void *data, struct org_kde_plasma_window *p, const char *id ) { set_str( &((struct window *)data)->app_id, id ); }
static void win_state( void *data, struct org_kde_plasma_window *p, uint32_t flags ) { ((struct window *)data)->state = flags; }
static void win_int( void *data, struct org_kde_plasma_window *p, int32_t n ) {}
static void win_str( void *data, struct org_kde_plasma_window *p, const char *s ) {}
static void win_void( void *data, struct org_kde_plasma_window *p ) {}
static void win_parent( void *data, struct org_kde_plasma_window *p, struct org_kde_plasma_window *parent ) {}
static void win_menu( void *data, struct org_kde_plasma_window *p, const char *service, const char *path ) {}
static void win_pid( void *data, struct org_kde_plasma_window *p, uint32_t pid ) { ((struct window *)data)->pid = pid; }
static void win_resource( void *data, struct org_kde_plasma_window *p, const char *name ) { set_str( &((struct window *)data)->resource, name ); }

static void win_geometry( void *data, struct org_kde_plasma_window *p, int32_t x, int32_t y, uint32_t width, uint32_t height )
{
    struct window *w = data;
    w->width = width;
    w->height = height;
}

static void win_client_geometry( void *data, struct org_kde_plasma_window *p, int32_t x, int32_t y,
                                 uint32_t width, uint32_t height ) {}

static void win_unmapped( void *data, struct org_kde_plasma_window *p )
{
    struct window *w = data, **pp;

    for (pp = &windows; *pp; pp = &(*pp)->next) if (*pp == w) { *pp = w->next; break; }
    org_kde_plasma_window_destroy( w->proxy );
    free( w->uuid );
    free( w->title );
    free( w->app_id );
    free( w->resource );
    free( w );
}

static const struct org_kde_plasma_window_listener window_listener =
{
    win_title, win_app_id, win_state, win_int, win_str, win_unmapped, win_void, win_parent,
    win_geometry, win_void, win_pid, win_str, win_str, win_menu, win_str, win_str, win_resource,
    win_client_geometry,
};

static void wm_show_desktop( void *data, struct org_kde_plasma_window_management *m, uint32_t state ) {}
static void wm_window( void *data, struct org_kde_plasma_window_management *m, uint32_t id ) {}
static void wm_order( void *data, struct org_kde_plasma_window_management *m, struct wl_array *ids ) {}
static void wm_order_uuid( void *data, struct org_kde_plasma_window_management *m, const char *uuids ) {}
static void wm_order_2( void *data, struct org_kde_plasma_window_management *m ) {}

static void wm_window_with_uuid( void *data, struct org_kde_plasma_window_management *m, uint32_t id, const char *uuid )
{
    struct window *w = calloc( 1, sizeof(*w) );

    if (!w) return;
    w->uuid = strdup( uuid );
    w->proxy = org_kde_plasma_window_management_get_window_by_uuid( management, uuid );
    org_kde_plasma_window_add_listener( w->proxy, &window_listener, w );
    w->next = windows;
    windows = w;
}

static const struct org_kde_plasma_window_management_listener management_listener =
{
    wm_show_desktop, wm_window, wm_order, wm_order_uuid, wm_window_with_uuid, wm_order_2,
};

static void registry_global( void *data, struct wl_registry *registry, uint32_t name, const char *interface,
                             uint32_t version )
{
    if (!strcmp( interface, org_kde_plasma_window_management_interface.name ) && version >= 13)
    {
        management = wl_registry_bind( registry, name, &org_kde_plasma_window_management_interface,
                                       version < 16 ? version : 16 );
        org_kde_plasma_window_management_add_listener( management, &management_listener, NULL );
    }
    else if (!strcmp( interface, zkde_screencast_unstable_v1_interface.name ))
        screencast = wl_registry_bind( registry, name, &zkde_screencast_unstable_v1_interface, 1 );
}

static void registry_remove( void *data, struct wl_registry *registry, uint32_t name ) {}

static const struct wl_registry_listener registry_listener = { registry_global, registry_remove };

/* --- streams --- */

static void stream_closed( void *data, struct zkde_screencast_stream_unstable_v1 *s )
{
    struct client *c = data;
    send_line( c, "CLOSED\n" );
}

static void stream_created( void *data, struct zkde_screencast_stream_unstable_v1 *s, uint32_t node )
{
    struct client *c = data;
    char line[64];

    snprintf( line, sizeof(line), "NODE %u\n", node );
    send_line( c, line );
}

static void stream_failed( void *data, struct zkde_screencast_stream_unstable_v1 *s, const char *error )
{
    struct client *c = data;
    char line[512];
    size_t len = 5;

    strcpy( line, "FAIL " );
    put_field( line, sizeof(line) - 1, &len, error ? error : "" );
    line[len++] = '\n';
    line[len] = 0;
    send_line( c, line );
}

static const struct zkde_screencast_stream_unstable_v1_listener stream_listener =
{
    stream_closed, stream_created, stream_failed,
};

/* --- clients --- */

/* only a process whose environment, as it was started, asks for it */
static int peer_allowed( int fd )
{
    struct ucred cred;
    socklen_t len = sizeof(cred);
    char path[64], *env = NULL, *p;
    size_t size = 0, used = 0;
    int ok = 0, envfd;
    ssize_t n;

    if (getsockopt( fd, SOL_SOCKET, SO_PEERCRED, &cred, &len ) || cred.uid != getuid()) return 0;
    snprintf( path, sizeof(path), "/proc/%d/environ", cred.pid );
    if ((envfd = open( path, O_RDONLY | O_CLOEXEC )) < 0) return 0;
    for (;;)
    {
        if (used == size && !(env = realloc( p = env, size = size ? size * 2 : 65536 ))) { free( p ); close( envfd ); return 0; }
        if ((n = read( envfd, env + used, size - used )) <= 0) break;
        used += n;
    }
    close( envfd );
    for (p = env; p < env + used; p += strlen( p ) + 1)
        if (!strcmp( p, "RAYE_WINDOW_SHARE=1" )) { ok = 1; break; }
    free( env );
    return ok;
}

static void drop_client( int i )
{
    if (clients[i]->stream) zkde_screencast_stream_unstable_v1_close( clients[i]->stream );
    close( clients[i]->fd );
    free( clients[i] );
    clients[i] = clients[--client_count];
    last_client = time( NULL );
}

static void handle_line( struct client *c, char *line )
{
    if (!strcmp( line, "LIST" ))
    {
        struct window *w;
        for (w = windows; w; w = w->next)
        {
            char buf[1024];
            size_t len;

            if (!listable( w )) continue;
            len = snprintf( buf, sizeof(buf), "W\t%s\t%u\t%d\t%d\t", w->uuid, w->pid, w->width, w->height );
            put_field( buf, sizeof(buf) - 2, &len, w->app_id ? w->app_id : "" );
            buf[len++] = '\t';
            put_field( buf, sizeof(buf) - 2, &len, w->title );
            buf[len++] = '\n';
            buf[len] = 0;
            send_line( c, buf );
        }
        send_line( c, "END\n" );
    }
    else if (!strncmp( line, "STREAM ", 7 ) && !c->stream)
    {
        struct window *w;

        for (w = windows; w; w = w->next) if (!strcmp( w->uuid, line + 7 ) && listable( w )) break;
        if (!w || !screencast) { send_line( c, "FAIL no such window\n" ); return; }
        c->stream = zkde_screencast_unstable_v1_stream_window( screencast, w->uuid, POINTER_EMBEDDED );
        zkde_screencast_stream_unstable_v1_add_listener( c->stream, &stream_listener, c );
    }
    else send_line( c, "FAIL bad request\n" );
}

/* returns 0 when the client went away */
static int read_client( struct client *c )
{
    ssize_t n = recv( c->fd, c->in + c->in_len, sizeof(c->in) - 1 - c->in_len, 0 );
    char *start, *end;

    if (n <= 0) return n < 0 && (errno == EINTR || errno == EAGAIN);
    c->in_len += n;
    c->in[c->in_len] = 0;
    start = c->in;
    while ((end = strchr( start, '\n' )))
    {
        *end = 0;
        if (end > start && end[-1] == '\r') end[-1] = 0;
        handle_line( c, start );
        start = end + 1;
    }
    c->in_len -= start - c->in;
    memmove( c->in, start, c->in_len );
    return c->in_len < sizeof(c->in) - 1;  /* a line this long is not a request */
}

static int listen_socket( void )
{
    const char *dir = getenv( "XDG_RUNTIME_DIR" );
    struct sockaddr_un addr = { .sun_family = AF_UNIX };
    int fd;

    if (!dir) return -1;
    if (snprintf( addr.sun_path, sizeof(addr.sun_path), "%s/raye-window-share", dir ) >= (int)sizeof(addr.sun_path))
        return -1;
    if ((fd = socket( AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0 )) < 0) return -1;
    /* a live helper already answers there: leave it be */
    if (!connect( fd, (struct sockaddr *)&addr, sizeof(addr) )) { close( fd ); return -2; }
    unlink( addr.sun_path );
    umask( 077 );
    if (bind( fd, (struct sockaddr *)&addr, sizeof(addr) ) || listen( fd, 8 )) { close( fd ); return -1; }
    return fd;
}

int main( int argc, char **argv )
{
    struct wl_registry *registry;
    int listen_fd, i;

    signal( SIGPIPE, SIG_IGN );
    if (!(display = wl_display_connect( NULL )))
    {
        fprintf( stderr, "raye-window-share: no Wayland display\n" );
        return 1;
    }
    registry = wl_display_get_registry( display );
    wl_registry_add_listener( registry, &registry_listener, NULL );
    wl_display_roundtrip( display );
    if (!management || !screencast)
    {
        fprintf( stderr, "raye-window-share: KWin does not grant the window list and window streams to %s\n",
                 argv[0] );
        return 1;
    }
    wl_display_roundtrip( display );
    wl_display_roundtrip( display );

    if ((listen_fd = listen_socket()) == -2) return 0;
    if (listen_fd < 0)
    {
        fprintf( stderr, "raye-window-share: cannot listen: %s\n", strerror( errno ) );
        return 1;
    }
    last_client = time( NULL );

    for (;;)
    {
        struct pollfd fds[2 + MAX_CLIENTS];
        int count = 2;

        while (wl_display_prepare_read( display )) wl_display_dispatch_pending( display );
        wl_display_flush( display );
        fds[0] = (struct pollfd){ .fd = wl_display_get_fd( display ), .events = POLLIN };
        fds[1] = (struct pollfd){ .fd = listen_fd, .events = POLLIN };
        for (i = 0; i < client_count; i++) fds[count++] = (struct pollfd){ .fd = clients[i]->fd, .events = POLLIN };

        if (poll( fds, count, 5000 ) < 0 && errno != EINTR)
        {
            wl_display_cancel_read( display );
            break;
        }
        if (fds[0].revents & POLLIN) { if (wl_display_read_events( display )) break; }
        else wl_display_cancel_read( display );
        if (fds[0].revents & (POLLERR | POLLHUP)) break;
        if (wl_display_dispatch_pending( display ) < 0) break;

        for (i = count - 1; i >= 2; i--)
            if (fds[i].revents && !read_client( clients[i - 2] )) drop_client( i - 2 );

        if (fds[1].revents & POLLIN)
        {
            int fd = accept4( listen_fd, NULL, NULL, SOCK_CLOEXEC );
            if (fd >= 0)
            {
                struct client *c = NULL;

                if (client_count < MAX_CLIENTS && peer_allowed( fd ) && (c = calloc( 1, sizeof(*c) )))
                {
                    c->fd = fd;
                    clients[client_count++] = c;
                }
                else close( fd );
            }
        }
        wl_display_flush( display );
        if (!client_count && time( NULL ) - last_client > IDLE_QUIT_S) break;
    }
    return 0;
}
