/*
 * raye-window-share's LIST lines, read without any service running so the
 * tests can feed them.
 *
 * Copyright 2026 Raye Linux
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include <stdlib.h>
#include <string.h>

#include "private.h"

static const char *field( const char *s, char *dst, size_t size )
{
    const char *end = strchr( s, '\t' );
    size_t len = end ? (size_t)(end - s) : strlen( s );

    if (dst && size)
    {
        size_t n = len < size - 1 ? len : size - 1;
        memcpy( dst, s, n );
        dst[n] = 0;
    }
    return end ? end + 1 : NULL;
}

/* "W\tuuid\tpid\twidth\theight\tapp id\ttitle": 0, or -1 for anything else */
int rcap_window_parse( const char *line, struct rcap_window *w )
{
    char num[16];
    const char *p;

    memset( w, 0, sizeof(*w) );
    if (strncmp( line, "W\t", 2 )) return -1;
    if (!(p = field( line + 2, w->uuid, sizeof(w->uuid) )) || !w->uuid[0]) return -1;
    if (!(p = field( p, num, sizeof(num) ))) return -1;
    w->pid = strtoul( num, NULL, 10 );
    if (!(p = field( p, num, sizeof(num) ))) return -1;
    w->width = atoi( num );
    if (!(p = field( p, num, sizeof(num) ))) return -1;
    w->height = atoi( num );
    if (!(p = field( p, w->app_id, sizeof(w->app_id) ))) return -1;
    field( p, w->title, sizeof(w->title) );
    return w->width > 0 && w->height > 0 ? 0 : -1;
}
