/*
 * frank-apple — the menu over the paused Apple (F12, a pad's Select + Start or
 * Home): resume, the disks, restart, settings.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define SHOT_W 320
#define SHOT_H 240

typedef struct {
    const uint8_t *shot;          /* SHOT_W x SHOT_H palette indices: the paused Apple */
    uint8_t border;               /* the colour round it */
    const uint8_t (*rgb)[3];      /* its 256 colours */
    const char *title;            /* what is in the drives, or what it is */
    const char *note;             /* what did not work, or NULL */
} ingame_ctx_t;

typedef enum { IG_RESUME, IG_FILES, IG_RESET, IG_SETTINGS, IG_ITEMS } ig_result_t;

/* Shown over the paused Apple (the screen in its 640x480 mode), until one of
 * those is chosen; faded out. */
ig_result_t ingame_menu(const ingame_ctx_t *c);
