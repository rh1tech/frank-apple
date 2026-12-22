/*
 * frank-apple — the disk browser: the card's folders and disk images, the
 * chosen one's CATALOG beside the list.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "browser_view.h"

typedef enum { BROWSER_PICKED, BROWSER_BACK, BROWSER_MENU } browser_result_t;

typedef struct {
    char path[300];
    bv_place_t place;
    bool start;     /* the Apple restarted to boot it */
    bool eject;     /* the disk in `place` out, not this one in */
    bool rebuild;   /* its cache (NAME.bdsk) made again from the image */
} browser_pick_t;

typedef struct {
    const char *board, *version;
    char *dir;                 /* the folder shown first, and the one left in */
    size_t dir_size;
    const char *in[BV_PLACES]; /* the file names of what is in the drives, or NULL */
    int *protect;              /* disks go in write-protected; the user's to change */
    bool (*busy)(const char *dir, const char *name);   /* it, or its cache, is in a drive */
} browser_ctx_t;

/* Faded in, until a disk is chosen (Enter: into drive 1 and started; Insert
 * asks where to, and has the rest that can be done with it), B (back to the
 * Apple) or the menu is asked for; faded out. */
browser_result_t browser_run(const browser_ctx_t *c, browser_pick_t *pick);
