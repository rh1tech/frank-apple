/*
 * frank-apple — the menus' common machinery (see ui_core.h)
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ui_core.h"

#include <stdio.h>
#include <string.h>

uint8_t *ui_bg, *ui_back;

void ui_init(void) {
    if (!ui_bg) ui_bg = ui_hal_alloc(GFX_W * GFX_H);
    if (!ui_back) ui_back = ui_hal_alloc(GFX_W * GFX_H);
    gfx_target(NULL);
    gfx_noclip();
    text_crisp(ui_hal_text_crisp());   /* composite: text that does not turn to colour */
}

void ui_set_buffers(uint8_t *bg, uint8_t *back) {
    ui_bg = bg;
    ui_back = back;
}

void ui_back_restore(int x, int y, int w, int h) {
    for (int j = y; j < y + h; j++) memcpy(ui_back + j * GFX_W + x, ui_bg + j * GFX_W + x, (size_t)w);
}

void ui_present_rect(int x, int y, int w, int h) {
    ui_hal_wait_vblank();
    ui_copy_rect(x, y, w, h);
}

void ui_copy_rect(int x, int y, int w, int h) {
    if (x < 0) w += x, x = 0;
    if (y < 0) h += y, y = 0;
    if (x + w > GFX_W) w = GFX_W - x;
    if (y + h > GFX_H) h = GFX_H - y;
    if (w <= 0 || h <= 0) return;
    /* top down, ahead of the beam */
    for (int j = y; j < y + h; j++) memcpy(ui_hal_row(j) + x, ui_back + j * GFX_W + x, (size_t)w);
}

void ui_present(void) { ui_present_rect(0, 0, GFX_W, GFX_H); }

void ui_show(int k) {
    pal_begin();
    if (k < 256) pal_fade(0, 256, 0, k < 0 ? 0 : k);
    pal_end();
}

void ui_fade_in(int n) {
    for (int f = 1; f <= n; f++) {
        ui_show(ui_ease_io(f, n));
        ui_hal_wait_vblank();
    }
}

void ui_fade_out(int n) {
    for (int f = n - 1; f >= 0; f--) {
        ui_show(ui_ease_io(f, n));
        ui_hal_wait_vblank();
    }
    ui_hal_wait_vblank();
}

int ui_ease(int t, int n, int dist) {
    if (t >= n) return dist;
    /* 1 - (1 - t/n)^3, in integers */
    int64_t u = n - t;
    return dist - (int)((int64_t)dist * u * u * u / ((int64_t)n * n * n));
}

int ui_ease_io(int t, int n) {
    if (t <= 0) return 0;
    if (t >= n) return 256;
    int64_t x = (int64_t)t * 65536 / n;   /* 0..65536 */
    int64_t y;
    if (x < 32768) y = 4 * x * x / 65536 * x / 65536;
    else {
        int64_t v = 65536 - x;
        y = 65536 - 4 * v * v / 65536 * v / 65536;
    }
    return (int)(y >> 8);
}

/* ---- buttons ---- */

#define REPEAT_FIRST_MS 380
#define REPEAT_EVERY_MS 70
#define REPEATS (UI_BTN_UP | UI_BTN_DOWN | UI_BTN_LEFT | UI_BTN_RIGHT | UI_BTN_L | UI_BTN_R)

static uint32_t prev = 0xFFFFFFFFu;   /* everything "held" at first: nothing fires until let go */
static uint32_t rep_btn, rep_at;

uint32_t ui_input(uint32_t *held) {
    uint32_t now = ui_hal_buttons(), t = ui_hal_ms();
    uint32_t pressed = now & ~prev;
    prev = now;
    uint32_t r = pressed & REPEATS;
    if (r) {
        rep_btn = r & -r;   /* the newest direction repeats */
        rep_at = t + REPEAT_FIRST_MS;
    } else if (rep_btn && (now & rep_btn)) {
        if ((int32_t)(t - rep_at) >= 0) {
            pressed |= rep_btn;
            rep_at = t + REPEAT_EVERY_MS;
        }
    } else {
        rep_btn = 0;
    }
    if (held) *held = now;
    return pressed;
}

void ui_input_flush(void) {
    prev = 0xFFFFFFFFu;
    rep_btn = 0;
}

int ui_balanced_level(int v) {
    static uint8_t snap[256];
    static bool made;
    if (!made) {
        bool ok[256];
        for (int d = 0; d < 256; d++) {
            int n1 = __builtin_popcount((unsigned)d);
            unsigned xnor = n1 > 4 || (n1 == 4 && !(d & 1));
            unsigned q = d & 1;
            for (int i = 1; i < 8; i++) q |= ((((q >> (i - 1)) ^ ((unsigned)d >> i)) & 1) ^ xnor) << i;
            ok[d] = __builtin_popcount(q & 0xff) == 4;
        }
        for (int x = 0; x < 256; x++) {
            int best = 0, bd = 999;
            for (int d = 0; d < 256; d++) {
                int e = d > x ? d - x : x - d;
                if (ok[d] && e < bd) bd = e, best = d;
            }
            snap[x] = (uint8_t)best;
        }
        made = true;
    }
    return snap[v & 255];
}

int ui_btn_round(int x, int y, const char *label, const char *action) {
    gfx_disc(x + 11, y + 13, 11, RAMP_CHROME);   /* the bars' pen colour */
    text_draw_center(&font_bold, x + 11, y + 19, label, RAMP_ONWHITE);
    text_level_max(10);
    int e = text_draw(&font_small, x + 28, y + 18, action, RAMP_CHROME);
    text_level_max(15);
    return e + 18;
}

static int hints_kbd = -1;   /* the device the hints were drawn for */

/* a key: its name in an outline (no card colours: the controls page lends
 * them to its glow) */
static int ui_btn_key(int x, int y, const char *label, const char *action) {
    int w = text_width(&font_small, label, -1) + 14;
    gfx_round_frame(x, y + 4, w, 19, 5, RAMP_CHROME);
    text_draw(&font_small, x + 7, y + 18, label, RAMP_CHROME);
    text_level_max(10);
    int e = text_draw(&font_small, x + w + 7, y + 18, action, RAMP_CHROME);
    text_level_max(15);
    return e + 18;
}

int ui_hint(int x, int y, uint32_t btn, const char *action) {
    const bool kbd = ui_hal_kbd_hints();
    hints_kbd = kbd;
    switch (btn) {
    case UI_BTN_A: return kbd ? ui_btn_key(x, y, "Enter", action) : ui_btn_round(x, y, "A", action);
    case UI_BTN_B: return kbd ? ui_btn_key(x, y, "Esc", action) : ui_btn_round(x, y, "B", action);
    case UI_BTN_MENU: return kbd ? ui_btn_key(x, y, "F12", action) : ui_btn_pill(x, y, "SELECT+START", action);
    case UI_BTN_FILES: return kbd ? ui_btn_key(x, y, "F11", action) : ui_btn_pill(x, y, "START", action);
    case UI_BTN_X: return kbd ? ui_btn_key(x, y, "Ins", action) : ui_btn_round(x, y, "X", action);
    default: return ui_btn_pill(x, y, "\xE2\x97\x80 \xE2\x96\xB6", action);
    }
}

const char *ui_hint_line(char *buf, int n, const char *a, const char *b) {
    const bool kbd = ui_hal_kbd_hints();
    hints_kbd = kbd;
    snprintf(buf, (size_t)n, "%s  %s     %s  %s", kbd ? "Enter" : "A", a, kbd ? "Esc" : "B", b);
    return buf;
}

bool ui_hints_stale(void) { return hints_kbd != (int)ui_hal_kbd_hints(); }

int ui_btn_pill(int x, int y, const char *label, const char *action) {
    int w = text_width(&font_small, label, -1) + 14;
    gfx_round_rect(x, y + 5, w, 17, 8, RAMP_BARDARK);
    text_draw(&font_small, x + 7, y + 18, label, RAMP_TEXT);
    text_level_max(10);
    int e = text_draw(&font_small, x + w + 7, y + 18, action, RAMP_CHROME);
    text_level_max(15);
    return e + 18;
}

int ui_keycap(int x, int y, const char *label, bool right, uint8_t ramp_cap, uint8_t ramp_text) {
    int tw = text_width(&font_bold, label, -1);
    int w = tw + 18;
    if (w < 28) w = 28;
    if (right) x -= w;
    gfx_round_rect(x, y, w, 26, 7, ramp_cap);
    text_draw(&font_bold, x + (w - tw) / 2, y + 18, label, ramp_text);
    return w;
}
