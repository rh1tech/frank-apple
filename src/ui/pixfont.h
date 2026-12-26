/*
 * frank-apple — the menus' pixel font: the Apple //e's own characters, 7x8
 * cells, out of its video ROM (read from the SD card), each dot drawn as a
 * box of xs x ys. For the logo, headings, the disks' catalogs and the
 * welcome screen; running text is Inter (font.h).
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define PIX_W 7
#define PIX_H 8


/* The 4 KB video ROM; before it nothing is drawn */
void pix_set_rom(const uint8_t *rom);
/* Width of s at scale, in pixels (every character PIX_W) */
int pix_width(const char *s, int scale);
/* s with its top at y, each pixel scale x scale; rows: PIX_H palette
 * indices, one per glyph row (a gradient down the letters), or NULL for c
 * everywhere; shadow: a palette index for a drop shadow, or -1. Returns the
 * x after it. */
int pix_draw(int x, int y, const char *s, int scale, uint8_t c, const uint8_t *rows, int shadow);
/* the same, each pixel xs wide and ys high */
int pix_draw_xy(int x, int y, const char *s, int xs, int ys, uint8_t c, const uint8_t *rows, int shadow);
/* Centred on cx */
void pix_draw_center(int cx, int y, const char *s, int scale, uint8_t c, const uint8_t *rows, int shadow);
/* One character by its ASCII code */
void pix_draw_code(int x, int y, uint8_t code, int xs, int ys, uint8_t c);
