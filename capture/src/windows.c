/*
 * Desktop windows through raye-window-share: the list, and one window's
 * stream for a RCAP_KIND_WINDOW session. KWin grants the window list and
 * window streams to the helper only, so this side only talks to it.
 *
 * Copyright 2026 Raye Linux
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <glib-unix.h>

#include "session.h"

#define HELPER_PATH "/usr/lib/raye/raye-window-share"

extern char **environ;

static int socket_path( struct sockaddr_un *addr )
{
    const char *dir = getenv( "XDG_RUNTIME_DIR" );

    memset( addr, 0, sizeof(*addr) );
    addr->sun_family = AF_UNIX;
    if (!dir) return -ENOENT;
    if (snprintf( addr->sun_path, sizeof(addr->sun_path), "%s/raye-window-share", dir ) >= (int)sizeof(addr->sun_path))
        return -ENAMETOOLONG;
    return 0;
}

static int try_connect( const struct sockaddr_un *addr )
{
    int fd = socket( AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0 );

    if (fd < 0) return -errno;
    if (!connect( fd, (const struct sockaddr *)addr, sizeof(*addr) )) return fd;
    close( fd );
    return -errno;
}

/* the helper outlives this process: a grandchild in its own session */
static void start_helper( void )
{
    const char *path = getenv( "RAYE_WINDOW_SHARE_HELPER" );
    char *argv[] = { (char *)"raye-window-share", NULL };
    pid_t pid;

    if (!path || !path[0]) path = HELPER_PATH;
    if ((pid = fork()) < 0) return;
    if (!pid)
    {
        /* only what is safe between fork and exec in a threaded process */
        setsid();
        if (!fork()) execve( path, argv, environ );
        _exit( 0 );
    }
    while (waitpid( pid, NULL, 0 ) < 0 && errno == EINTR);
}

static int helper_connect( void )
{
    struct sockaddr_un addr;
    int fd, i, ret;

    if ((ret = socket_path( &addr ))) return ret;
    if ((fd = try_connect( &addr )) >= 0) return fd;
    start_helper();
    for (i = 0; i < 40; i++)
    {
        struct timespec ts = { 0, 50000000 };
        if ((fd = try_connect( &addr )) >= 0) return fd;
        nanosleep( &ts, NULL );
    }
    return fd;
}

/* one line of the answer, without its end; 0, or a negative errno */
static int read_line( int fd, char *buf, size_t size, size_t *have, char *line, size_t line_size, int timeout_ms )
{
    for (;;)
    {
        char *end = memchr( buf, '\n', *have );
        struct pollfd pfd = { .fd = fd, .events = POLLIN };
        ssize_t n;

        if (end)
        {
            size_t len = end - buf, copy = len < line_size - 1 ? len : line_size - 1;
            memcpy( line, buf, copy );
            line[copy] = 0;
            *have -= len + 1;
            memmove( buf, end + 1, *have );
            return 0;
        }
        if (*have == size) return -E2BIG;
        if (poll( &pfd, 1, timeout_ms ) <= 0) return -ETIMEDOUT;
        if ((n = recv( fd, buf + *have, size - *have, 0 )) <= 0) return n ? -errno : -EPIPE;
        *have += n;
    }
}

int rcap_window_list( struct rcap_window *windows, int max )
{
    char buf[8192], line[1024];
    size_t have = 0;
    int fd, count = 0, ret;

    if ((fd = helper_connect()) < 0) return fd;
    if (send( fd, "LIST\n", 5, MSG_NOSIGNAL ) != 5) { close( fd ); return -EPIPE; }
    while (!(ret = read_line( fd, buf, sizeof(buf), &have, line, sizeof(line), 2000 )))
    {
        if (!strcmp( line, "END" )) break;
        if (count < max && !rcap_window_parse( line, &windows[count] )) count++;
    }
    close( fd );
    /* the helper closes at once on a process it does not answer */
    return ret ? (ret == -EPIPE ? -EACCES : ret) : count;
}

/* starts the window's stream: one stream, read from the desktop's own PipeWire */
int rcap_window_start( struct rcap_session *s, int *pw_fd )
{
    char request[128], buf[1024], line[512];
    size_t have = 0;
    unsigned int node;
    int fd, ret;

    *pw_fd = -1;
    if (snprintf( request, sizeof(request), "STREAM %s\n", s->app_key ) >= (int)sizeof(request)) return -EINVAL;
    if ((fd = helper_connect()) < 0) return fd;
    if (send( fd, request, strlen( request ), MSG_NOSIGNAL ) != (ssize_t)strlen( request ))
    {
        close( fd );
        return -EPIPE;
    }
    if ((ret = read_line( fd, buf, sizeof(buf), &have, line, sizeof(line), 10000 )) ||
        sscanf( line, "NODE %u", &node ) != 1)
    {
        if (!ret) fprintf( stderr, "raye-capture: window %s: %s\n", s->app_key, line );
        close( fd );
        return ret == -EPIPE ? -EACCES : -ENOENT;
    }
    if (!(s->streams = calloc( 1, sizeof(*s->streams) )))
    {
        close( fd );
        return -ENOMEM;
    }
    s->streams[0].session = s;
    s->streams[0].info.node_id = node;
    s->streams[0].info.source = RCAP_SOURCE_WINDOW;
    s->stream_count = 1;
    s->window_fd = fd;
    return 0;
}

static gboolean on_helper( gint fd, GIOCondition cond, gpointer data )
{
    struct rcap_session *s = data;
    char buf[256];
    ssize_t n = (cond & G_IO_IN) ? recv( fd, buf, sizeof(buf), MSG_DONTWAIT ) : 0;

    /* the window closed, or the helper went: the stream ends with it */
    if (n <= 0 || memmem( buf, n, "CLOSED", 6 ))
    {
        rcap_session_set_state( s, RCAP_STATE_CLOSED );
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

void rcap_window_run( struct rcap_session *s )
{
    GSource *source = g_unix_fd_source_new( s->window_fd, G_IO_IN | G_IO_HUP | G_IO_ERR );

    g_source_set_callback( source, (GSourceFunc)(void (*)(void))on_helper, s, NULL );
    g_source_attach( source, s->context );
    while (!s->quit) g_main_context_iteration( s->context, TRUE );
    g_source_destroy( source );
    g_source_unref( source );
}

void rcap_window_close( struct rcap_session *s )
{
    if (s->window_fd >= 0) close( s->window_fd );
    s->window_fd = -1;
}
