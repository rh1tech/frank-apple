/*
 * frank-apple — the missing ROMs' screen (need_roms.h)
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "need_roms.h"

#include <stdio.h>

#include "font.h"
#include "ui_core.h"

void need_roms_draw(const char *machine, const char *dir, const char *const *files) {
    char ln[128];
    theme_load_palette();
    gfx_target(NULL);
    gfx_noclip();
    gfx_fill(0, 0, GFX_W, GFX_H, C_BG);
    snprintf(ln, sizeof ln, "The %s ROMs are missing", machine);
    text_draw(&font_title, 48, 84, ln, RAMP_TEXT);
    gfx_hline(48, 104, GFX_W - 96, C_DIVIDER);
    snprintf(ln, sizeof ln, "Put these files in %s on the SD card:", dir);
    text_draw(&font_body, 48, 142, ln, RAMP_TEXT);
    int y = 176;
    for (; *files; files++, y += 24) text_draw(&font_bold, 72, y, *files, RAMP_ACCENT);
    text_draw(&font_body, 48, y + 16, "They are not part of this firmware: use dumps of your own machine.", RAMP_MUTED);
    text_draw(&font_body, 48, y + 40, "The machine starts by itself when they are on the card.", RAMP_MUTED);
    ui_show(256);
    ui_present_rect(0, 0, GFX_W, GFX_H);   /* drawn in the back buffer */
}
