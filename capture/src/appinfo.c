/*
 * The name and icon of the program a desktop window belongs to, from its
 * desktop file, for the window list Windows programs see.
 *
 * Copyright 2026 Raye Linux
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "private.h"

#define PATH_SIZE 1024

/* calls find for "$XDG_DATA_HOME", then each of $XDG_DATA_DIRS, until it answers 1 */
static int each_data_dir( int (*find)( const char *dir, void *data ), void *data )
{
    const char *home = getenv( "XDG_DATA_HOME" ), *dirs = getenv( "XDG_DATA_DIRS" ), *p, *end;
    char dir[PATH_SIZE];
    int len = 0;

    if (home && home[0]) len = snprintf( dir, sizeof(dir), "%s", home );
    else if ((home = getenv( "HOME" ))) len = snprintf( dir, sizeof(dir), "%s/.local/share", home );
    if (len > 0 && len < (int)sizeof(dir) && find( dir, data )) return 1;

    if (!dirs || !dirs[0]) dirs = "/usr/local/share:/usr/share";
    for (p = dirs; *p; p = *end ? end + 1 : end)
    {
        if (!(end = strchr( p, ':' ))) end = p + strlen( p );
        if (end == p || end - p >= (int)sizeof(dir)) continue;
        memcpy( dir, p, end - p );
        dir[end - p] = 0;
        if (find( dir, data )) return 1;
    }
    return 0;
}

struct entry
{
    const char *app_id;
    char *name, *icon;
    size_t name_size, icon_size;
};

static void read_value( const char *line, const char *key, char *dst, size_t size )
{
    size_t len = strlen( key );

    if (!dst[0] && !strncmp( line, key, len ) && line[len] == '=')
        snprintf( dst, size, "%.*s", (int)strcspn( line + len + 1, "\r\n" ), line + len + 1 );
}

static int find_entry( const char *dir, void *data )
{
    struct entry *e = data;
    char path[PATH_SIZE], line[1024];
    int in_entry = 0;
    FILE *f;

    if (snprintf( path, sizeof(path), "%s/applications/%s.desktop", dir, e->app_id ) >= (int)sizeof(path)) return 0;
    if (!(f = fopen( path, "re" ))) return 0;
    while (fgets( line, sizeof(line), f ))
    {
        if (line[0] == '[') in_entry = !strncmp( line, "[Desktop Entry]", 15 );
        if (!in_entry) continue;
        read_value( line, "Name", e->name, e->name_size );
        read_value( line, "Icon", e->icon, e->icon_size );
    }
    fclose( f );
    return e->name[0] != 0;
}

static int find_icon( const char *dir, void *data )
{
    static const char *const places[] =
    {
        "icons/hicolor/48x48/apps", "icons/hicolor/64x64/apps", "icons/hicolor/128x128/apps",
        "icons/hicolor/256x256/apps", "icons/hicolor/32x32/apps", "icons/hicolor/512x512/apps", "pixmaps",
    };
    struct entry *e = data;
    char path[PATH_SIZE];
    unsigned int i;

    for (i = 0; i < sizeof(places) / sizeof(places[0]); i++)
    {
        if (snprintf( path, sizeof(path), "%s/%s/%s.png", dir, places[i], e->icon ) >= (int)sizeof(path)) continue;
        if (access( path, R_OK )) continue;
        if (snprintf( e->icon, e->icon_size, "%s", path ) >= (int)e->icon_size) e->icon[0] = 0;
        return 1;
    }
    return 0;
}

/* a name for a program without a desktop file: org.kde.kate is Kate */
static void name_from_id( const char *app_id, char *name, size_t size )
{
    const char *dot = strrchr( app_id, '.' );

    snprintf( name, size, "%s", dot && dot[1] ? dot + 1 : app_id );
    if (name[0] >= 'a' && name[0] <= 'z') name[0] -= 'a' - 'A';
}

void rcap_app_info( const char *app_id, char *name, size_t name_size, char *icon, size_t icon_size )
{
    struct entry e = { app_id, name, icon, name_size, icon_size };
    size_t len;

    name[0] = icon[0] = 0;
    /* the window names itself: never let that name another folder */
    if (app_id[0] && !strchr( app_id, '/' )) each_data_dir( find_entry, &e );
    if (!name[0]) name_from_id( app_id, name, name_size );

    len = strlen( icon );
    if (icon[0] == '/')
    {
        if (len < 4 || strcmp( icon + len - 4, ".png" ) || access( icon, R_OK )) icon[0] = 0;
    }
    else if (icon[0] && (strchr( icon, '/' ) || !each_data_dir( find_icon, &e ))) icon[0] = 0;
}
