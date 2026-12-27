/*
 * ui_hal_pico.c - the menus' machine (src/ui/ui_hal.h) on the board
 *
 * The screen's rows are the emulator's SRAM (apple_mem.c), the layers
 * frank-sdk's PSRAM heap. The keys come through frank_input_adapter.c's menu
 * queue (the keyboards' and the console's apple-key alike), the pads straight
 * from frank-sdk.
 *
 * SPDX-License-Identifier: MIT
 */
#include <string.h>

#include "apple_io.h"
#include "apple_mem.h"
#include "frank/input.h"
#include "frank/platform.h"
#include "frank/video.h"
#include "pico/stdlib.h"
#include "ui_core.h"

uint8_t *ui_hal_row(int y) { return apple_mem_row(y); }

void ui_hal_wait_vblank(void) {
    frank_watchdog_feed();   /* a menu's loop is the main loop while it is shown */
    frank_crumb_tick();
    frank_console_poll(NULL, NULL);
    apple_video_wait_vsync();
}

void ui_hal_palette(const uint32_t *rgb) {
    static uint8_t pal[256 * 3] UI_PSRAM_BSS;   /* frank-sdk copies it */
    for (int i = 0; i < 256; i++) {
        pal[i * 3] = (uint8_t)(rgb[i] >> 16);
        pal[i * 3 + 1] = (uint8_t)(rgb[i] >> 8);
        pal[i * 3 + 2] = (uint8_t)rgb[i];
    }
    apple_video_set_menus_rgb(pal);
}

uint32_t ui_hal_quantize(uint32_t c) {
    const bool pio = !strcmp(frank_video_backend(), "pio");
    uint32_t out = 0;
    for (int sh = 0; sh <= 16; sh += 8) {
        int v = (c >> sh) & 255;
        v = pio ? ui_balanced_level(v) : (v >> 3) * 255 / 31;
        out |= (uint32_t)v << sh;
    }
    return out;
}

void *ui_hal_alloc(size_t n) { return frank_psram_malloc(n); }

uint32_t ui_hal_ms(void) { return to_ms_since_boot(get_absolute_time()); }

bool ui_hal_shadow(void) {
#if FRANK_VIDEO_OUT_VGA || FRANK_VIDEO_OUT_COMPOSITE || FRANK_VIDEO_OUT_CVBS || FRANK_VIDEO_OUT_TV || FRANK_VIDEO_OUT_TFT
    return false;
#else
    return true;
#endif
}

bool ui_hal_text_crisp(void) {
    return !strcmp(frank_video_backend(), "composite") || !strcmp(frank_video_backend(), "cvbs");
}

/* ---- keys: frank_input_adapter.c's queue, their state kept here ---- */

#define KEY_A 0x04
#define KEY_Z 0x1D
#define KEY_ENTER 0x28
#define KEY_ESC 0x29
#define KEY_BACKSPACE 0x2A
#define KEY_TAB 0x2B
#define KEY_SPACE 0x2C
#define KEY_F11 0x44
#define KEY_F12 0x45
#define KEY_INSERT 0x49
#define KEY_PGUP 0x4B
#define KEY_PGDN 0x4E
#define KEY_RIGHT 0x4F
#define KEY_LEFT 0x50
#define KEY_DOWN 0x51
#define KEY_UP 0x52
#define KEY_KP_ENTER 0x58

static uint8_t held[32];        /* one bit a HID usage */
static uint8_t typed[16];       /* keys pressed, for ui_hal_char / ui_hal_key_pressed */
static unsigned typed_w, typed_r;
static int last_dev;            /* the device a button was last pressed on: 0 none, 1 a pad, 2 a keyboard */

static bool is_held(uint8_t k) { return held[k >> 3] >> (k & 7) & 1; }

static void pump(void) {
    apple_input_ui_poll();
    uint8_t k;
    bool down;
    while (apple_input_ui_key(&k, &down)) {
        if (down) {
            held[k >> 3] |= (uint8_t)(1u << (k & 7));
            if (typed_w - typed_r < sizeof typed) typed[typed_w++ % sizeof typed] = k;
            last_dev = 2;
        } else {
            held[k >> 3] &= (uint8_t)~(1u << (k & 7));
        }
    }
}

bool ui_hal_kbd_hints(void) {
    if (last_dev) return last_dev == 2;
    return frank_input_keyboard() != FRANK_KBD_NONE;
}

/* every pad, the left stick as the D-pad */
static uint32_t pads(void) {
    uint32_t p = frank_input_pad(0) | frank_input_pad(1);
    int8_t ax[4];
    frank_input_pad_axes(0, ax);
    if (ax[1] < -64) p |= FRANK_PAD_UP;
    if (ax[1] > 64) p |= FRANK_PAD_DOWN;
    if (ax[0] < -64) p |= FRANK_PAD_LEFT;
    if (ax[0] > 64) p |= FRANK_PAD_RIGHT;
    return p;
}

uint32_t ui_hal_buttons(void) {
    pump();
    const uint32_t p = pads();
    uint32_t b = 0;
    if (is_held(KEY_UP)) b |= UI_BTN_UP;
    if (is_held(KEY_DOWN)) b |= UI_BTN_DOWN;
    if (is_held(KEY_LEFT)) b |= UI_BTN_LEFT;
    if (is_held(KEY_RIGHT)) b |= UI_BTN_RIGHT;
    if (is_held(KEY_ENTER) || is_held(KEY_KP_ENTER)) b |= UI_BTN_A;
    if (is_held(KEY_ESC) || is_held(KEY_BACKSPACE)) b |= UI_BTN_B;
    if (is_held(KEY_TAB)) b |= UI_BTN_SELECT;
    if (is_held(KEY_PGUP)) b |= UI_BTN_L;
    if (is_held(KEY_PGDN)) b |= UI_BTN_R;
    if (is_held(KEY_F12)) b |= UI_BTN_MENU;
    if (is_held(KEY_F11)) b |= UI_BTN_FILES;
    if (is_held(KEY_INSERT)) b |= UI_BTN_X;
    if (p & FRANK_PAD_UP) b |= UI_BTN_UP;
    if (p & FRANK_PAD_DOWN) b |= UI_BTN_DOWN;
    if (p & FRANK_PAD_LEFT) b |= UI_BTN_LEFT;
    if (p & FRANK_PAD_RIGHT) b |= UI_BTN_RIGHT;
    /* an Xbox pad's layout: A (south) chooses, B goes back, X the second action */
    if (p & FRANK_PAD_SOUTH) b |= UI_BTN_A;
    if (p & FRANK_PAD_EAST) b |= UI_BTN_B;
    if (p & FRANK_PAD_WEST) b |= UI_BTN_X;
    if (p & FRANK_PAD_START) b |= UI_BTN_START;
    if (p & FRANK_PAD_SELECT) b |= UI_BTN_SELECT;
    if (p & FRANK_PAD_L1) b |= UI_BTN_L;
    if (p & FRANK_PAD_R1) b |= UI_BTN_R;
    if (((p & FRANK_PAD_SELECT) && (p & FRANK_PAD_START)) || (p & FRANK_PAD_HOME)) b |= UI_BTN_MENU;
    static uint32_t pads_was;
    if (p & ~pads_was) last_dev = 1;
    pads_was = p;
    return b;
}

/* the next key pressed since the last call (HID usage) */
static int next_typed(void) {
    if (typed_r == typed_w) return 0;
    return typed[typed_r++ % sizeof typed];
}

int ui_hal_key_pressed(void) {
    pump();
    return next_typed();
}

int ui_hal_char(void) {
    int k;
    while ((k = next_typed()) != 0) {
        if (k >= KEY_A && k <= KEY_Z) return 'a' + (k - KEY_A);
        if (k >= 0x1E && k <= 0x26) return '1' + (k - 0x1E);
        if (k == 0x27) return '0';
        if (k == KEY_SPACE) return ' ';
    }
    return 0;
}

/* nothing held: the keys that opened the menus are let go there */
void ui_hal_reset_keys(void) {
    memset(held, 0, sizeof held);
    typed_r = typed_w = 0;
}
