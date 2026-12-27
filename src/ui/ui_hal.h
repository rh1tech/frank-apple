/*
 * frank-apple — what the menus need from the machine. The firmware's side is
 * src/ui_hal_pico.c; tools/host_render.c has its own, so the same
 * screens render to PNG files on the desktop.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* data only the menus use: in PSRAM on the board (the SRAM is the Apple's) */
#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE && !PICO_RP2040
#define UI_PSRAM_BSS __attribute__((section(".psram_bss")))
#else
#define UI_PSRAM_BSS
#endif

#define UI_SCREEN_W 640
#define UI_SCREEN_H 480

/* A row of the screen on show (UI_SCREEN_W palette indices, y 0..479). The
 * screen is not one buffer: its rows are lent by the emulator's SRAM
 * (src/apple_mem.c), so only whole rows are contiguous. */
uint8_t *ui_hal_row(int y);
/* Until the next vertical blank */
void ui_hal_wait_vblank(void);
/* 256 colours (0xRRGGBB), shown from the next vertical blank */
void ui_hal_palette(const uint32_t *rgb);
/* The colour the output really shows for 0xRRGGBB (HSTX: 5 bits a channel;
 * PIO: the DC-balanced levels), for gradients that dither between them */
uint32_t ui_hal_quantize(uint32_t rgb);
/* Off-screen memory for whole screens (PSRAM): never freed */
void *ui_hal_alloc(size_t n);
uint32_t ui_hal_ms(void);

/* Buttons held now, from every pad and keyboard (UI_BTN_*) */
#define UI_BTN_UP     0x0001u
#define UI_BTN_DOWN   0x0002u
#define UI_BTN_LEFT   0x0004u
#define UI_BTN_RIGHT  0x0008u
#define UI_BTN_A      0x0010u   /* OK: A, Enter */
#define UI_BTN_B      0x0020u   /* back: B, Esc, Backspace */
#define UI_BTN_START  0x0040u
#define UI_BTN_SELECT 0x0080u
#define UI_BTN_L      0x0100u   /* page up: L, PgUp */
#define UI_BTN_R      0x0200u   /* page down: R, PgDn */
#define UI_BTN_MENU   0x0400u   /* the menu, the settings: the pad's Back or Home, F12 */
#define UI_BTN_FILES  0x0800u   /* the file browser: F11 */
#define UI_BTN_X      0x1000u   /* a second action (where a file goes): the pad's X, Insert */
uint32_t ui_hal_buttons(void);
/* The hints for a keyboard (Enter, Esc, F12) rather than a pad: the device
 * a button was last pressed on; before any, whether a keyboard is there */
bool ui_hal_kbd_hints(void);
/* The picture is composite: text without edge levels, bolder (gfx.h text_crisp) */
bool ui_hal_text_crisp(void);
/* Soft shadows: on HDMI only, the other outputs have too few levels for them */
bool ui_hal_shadow(void);
/* A typed character for search (0: none) */
int ui_hal_char(void);
/* the first keyboard key pressed since the last call (HID usage), 0: none */
int ui_hal_key_pressed(void);
/* forget the keys held and typed (a new screen) */
void ui_hal_reset_keys(void);
