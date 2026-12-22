/*
 * frank-apple — the welcome screen: an Apple //e in wireframe, its monitor on
 * it and two drives beside it, turning on a monitor's dark glass, a floppy
 * going into the first drive, under FRANK APPLE in the //e's own letters.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once
#include <stdbool.h>

typedef struct {
    const char *board, *version;
    const char *clocks;     /* "504 / 168 / 126 MHz" (CPU, PSRAM, flash) */
    const char *machine;    /* what it is: "APPLE //E ENHANCED 128K" */
    const char *(*notice)(void);   /* a line under it, or NULL; asked every frame */
} welcome_ctx_t;

/* Until a button or about seven seconds; faded out. True: a button ended it */
bool welcome_run(const welcome_ctx_t *c);
