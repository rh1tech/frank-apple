/*
 * frank-apple — what every menu screen uses: the off-screen layers, putting
 * them on screen, fades, easing and the buttons as events.
 *
 * A screen is composed off-screen (ui_back, PSRAM) over a copy of its
 * background (ui_bg), then copied in at a vertical blank, whole or a
 * rectangle at a time, so the beam never catches a half-drawn frame.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "gfx.h"
#include "palette.h"
#include "pixfont.h"
#include "theme.h"
#include "ui_hal.h"

extern uint8_t *ui_bg;     /* a screen's background */
extern uint8_t *ui_back;   /* the next frame being composed */

/* The layers (when there are none), drawing on the screen */
void ui_init(void);
/* The layers from elsewhere (NULL, NULL: none) */
void ui_set_buffers(uint8_t *bg, uint8_t *back);

/* ui_back <- ui_bg (a rectangle of it) */
void ui_back_restore(int x, int y, int w, int h);
/* The screen <- ui_back, all of it or a rectangle, right after a vblank */
void ui_present(void);
void ui_present_rect(int x, int y, int w, int h);
/* the same without waiting: several rectangles after one ui_hal_wait_vblank */
void ui_copy_rect(int x, int y, int w, int h);

/* The whole palette from pal_master, faded towards black: k 256 shown, 0 black */
void ui_show(int k);
/* Fade the screen in from black / out to black over n frames */
void ui_fade_in(int n);
void ui_fade_out(int n);

/* Ease-out cubic: 0..dist as t goes 0..n */
int ui_ease(int t, int n, int dist);
/* Ease-in-out cubic, 0..256 as t goes 0..n */
int ui_ease_io(int t, int n);

/* Buttons pressed since the last call, with auto-repeat on the directions
 * and L/R (UI_BTN_*); held: what is down now */
uint32_t ui_input(uint32_t *held);
/* Forget what is held: a button held into a new screen does not act there */
void ui_input_flush(void);

/* The 8-bit level nearest v whose TMDS symbol is DC-balanced by itself:
 * what the PIO output can show (52 of 256, 16..239) */
int ui_balanced_level(int v);

/* The footer's buttons as on the pad, at x on the footer row y; the x
 * after them. A and B: the red round buttons; SELECT and START: the dark
 * rubber pills (any other label too: a key name) */
int ui_btn_round(int x, int y, const char *label, const char *action);
int ui_btn_pill(int x, int y, const char *label, const char *action);
/* A footer hint for UI_BTN_A, _B, _MENU or _LEFT|_RIGHT, as the pad's
 * button or the keyboard's key (ui_hal_kbd_hints); the x after it */
int ui_hint(int x, int y, uint32_t btn, const char *action);
/* the hints drawn are for the other device: draw them again */
bool ui_hints_stale(void);
/* "A  <a>     B  <b>", or Enter and Esc for a keyboard, into buf */
const char *ui_hint_line(char *buf, int n, const char *a, const char *b);
/* The rectangle a footer at y0 owns, cleared and redrawn by its screen */
#define UI_FOOTER_Y 428

/* A key cap with a label (font_bold), at x or ending at x (right); its width */
int ui_keycap(int x, int y, const char *label, bool right, uint8_t ramp_cap, uint8_t ramp_text);
