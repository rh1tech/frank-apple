/*
 * frank-apple — the menus' pixel font (see pixfont.h)
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "pixfont.h"

#include <string.h>

#include "gfx.h"

/* the //e's video ROM (mii_rom_iiee_video.c): 8 rows a character, the dots
 * from bit 0 on, lit where the bit is clear; from 0x80 on the characters
 * not inverted, in ASCII's order */
extern const uint8_t mii_rom_iiee_video[4096];

static inline const uint8_t *glyph(uint8_t c) { return mii_rom_iiee_video + ((c < 0x80 ? c : '?') | 0x80) * 8; }
static inline bool dot(uint8_t bits, int k) { return !(bits >> k & 1); }

int pix_width(const char *s, int scale) { return (int)strlen(s) * PIX_W * scale; }

void pix_draw_code(int x, int y, uint8_t code, int xs, int ys, uint8_t c) {
    const uint8_t *g = glyph(code);
    for (int j = 0; j < PIX_H; j++)
        for (int i = 0; i < PIX_W; i++)
            if (dot(g[j], i)) gfx_fill(x + i * xs, y + j * ys, xs, ys, c);
}

static int draw_pass(int x, int y, const char *s, int xs, int ys, uint8_t c, const uint8_t *rows) {
    for (; *s; s++, x += PIX_W * xs) {
        const uint8_t *g = glyph((uint8_t)*s);
        for (int j = 0; j < PIX_H; j++) {
            const uint8_t col = rows ? rows[j] : c;
            for (int i = 0; i < PIX_W; i++)
                if (dot(g[j], i)) gfx_fill(x + i * xs, y + j * ys, xs, ys, col);
        }
    }
    return x;
}

int pix_draw_xy(int x, int y, const char *s, int xs, int ys, uint8_t c, const uint8_t *rows, int shadow) {
    if (shadow >= 0) draw_pass(x + xs, y + ys, s, xs, ys, (uint8_t)shadow, NULL);
    return draw_pass(x, y, s, xs, ys, c, rows);
}

int pix_draw(int x, int y, const char *s, int scale, uint8_t c, const uint8_t *rows, int shadow) {
    return pix_draw_xy(x, y, s, scale, scale, c, rows, shadow);
}

void pix_draw_center(int cx, int y, const char *s, int scale, uint8_t c, const uint8_t *rows, int shadow) {
    pix_draw(cx - pix_width(s, scale) / 2, y, s, scale, c, rows, shadow);
}
