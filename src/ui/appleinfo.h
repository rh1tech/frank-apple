/*
 * frank-apple — what a disk image is to an Apple, for the browser's detail:
 * its CATALOG as DOS 3.3 or ProDOS prints it. DSK, DO, PO, NIB, WOZ and the
 * emulator's own BDSK; from the disk's cache (NAME.bdsk) when there is one,
 * as that is the disk with what the Apple has written. Read with FatFs (on
 * the desktop, tools/host_render.c's stdio stand-in).
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define AI_COLS 40
#define AI_ROWS 24

typedef enum { AF_DISK, AF_OTHER } af_kind_t;

typedef struct {
    char scr[AI_ROWS][AI_COLS + 1];   /* the screen, a row's text */
    int rows;
    char what[48];         /* "DOS 3.3 disk, volume 254" */
    char detail[80];       /* "WOZ image, 12 files, 98K free" */
    char run[40];          /* what starts when it boots: HELLO, or "" */
    bool cached;           /* it has its cache beside it */
} appleinfo_t;

af_kind_t appleinfo_kind(const char *name);
/* path on the card, name its file name */
void appleinfo_read(const char *path, const char *name, appleinfo_t *out);
