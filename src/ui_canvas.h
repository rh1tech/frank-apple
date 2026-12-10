/*
 * ui_canvas.h - 4bpp drawing toolkit for the F11/F12 desktop menus
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Colour slots of the menu palette (shown through palette entries 16..31). */
enum {
    UI_WHITE, UI_PAPER, UI_GREY1, UI_GREY2, UI_GREY3, UI_GREY4, UI_GREY5, UI_BLACK,
    UI_ACCENT, UI_ACCENT_LT, UI_OK, UI_OK_LT, UI_FAIL, UI_FAIL_LT, UI_WARN, UI_DESKTOP,
};

#define UI_FONT_W 6
#define UI_FONT_H 8

typedef enum {
    UI_ICON_DISK, UI_ICON_FOLDER, UI_ICON_PARENT, UI_ICON_DRIVE, UI_ICON_SPEAKER,
    UI_ICON_VOLUME, UI_ICON_SAVE, UI_ICON_RESET, UI_ICON_WARNING, UI_ICON_INFO, UI_ICON_CLOCK,
} ui_icon_t;

extern const uint32_t ui_palette_rgb[16];

void ui_bind(uint8_t *buf, int width, int height);
int ui_width(void);
int ui_height(void);

void ui_fill(int x, int y, int w, int h, uint8_t c);
void ui_frame(int x, int y, int w, int h, uint8_t c);
void ui_bevel(int x, int y, int w, int h, bool sunken);

int ui_text(int x, int y, const char *s, uint8_t c);
int ui_text_bold(int x, int y, const char *s, uint8_t c);
/* draws at most max_w pixels of s, ending in "..." when it is cut */
void ui_text_fit(int x, int y, const char *s, int max_w, uint8_t c);
void ui_text_right(int right, int y, const char *s, uint8_t c);
int ui_text_width(const char *s);

/* desktop background and menu bar; active_tab 0 = Disks (F11), 1 = Settings (F12) */
void ui_desktop(int active_tab, const char *hint);
/* window frame and title bar; returns the y of the first body row */
int ui_window(int x, int y, int w, int h, const char *title, bool active);
void ui_button(int x, int y, int w, int h, const char *label, bool focused, bool enabled);
void ui_checkbox(int x, int y, bool checked, const char *label);
void ui_scrollbar(int x, int y, int w, int h, int total, int shown, int first);
void ui_icon(int x, int y, ui_icon_t icon, uint8_t c);

/* a short reason for a FatFs result code, for on-screen messages */
const char *ui_fs_error(int fr);

/* 6x8 text into an Apple 320-pixel 4bpp frame (the speed overlay) */
void draw_string(uint8_t *fb, int fb_width, int x, int y, const char *str, uint8_t color);
