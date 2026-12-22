/*
 * apple_io.h - the emulator's video and input calls, implemented over
 * frank-sdk by frank_video_adapter.c and frank_input_adapter.c
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "hardware/gpio.h"

/* ---- video (frank_video_adapter.c) ---- */
typedef enum g_out { g_out_VGA, g_out_HDMI } g_out;

uint8_t *graphics_get_buffer(void);
void graphics_init(g_out out);
uint32_t get_frame_count(void);
void graphics_set_res(int w, int h);
void graphics_set_palette(uint8_t i, uint32_t color888);
void graphics_restore_sync_colors(void);
void startVIDEO(uint8_t vol);

/* the emulator's side: a back buffer to draw in, shown from the next blank */
struct mii_t;
uint8_t *apple_video_back_buffer(void);
void apple_video_present(void);
void apple_video_wait_flip(void);
void apple_video_update_80(struct mii_t *mii);
void apple_video_commit_palette(void);
void apple_video_clear(void);
void apple_video_wait_vsync(void);

/* the CRT look: 0 off, 1 dark lines, 2 with the aperture grille's stripes;
 * strength 0..10. Only where the output is 640x480. */
bool apple_video_crt_available(void);
void apple_video_set_crt(int mode, int strength);

/* the menus' picture (apple_menu.c): begin, the memory lent, show, then end,
 * the memory back, resume */
void apple_video_menus_begin(void);
void apple_video_menus_show(void);
void apple_video_menus_end(void);
void apple_video_resume(void);
void apple_video_set_menus_rgb(const uint8_t *pal);
const uint8_t *apple_video_shot(void);          /* the paused picture, 320x240 */
const uint8_t (*apple_video_rgb(void))[3];      /* and its colours */

/* ---- keyboard and gamepad (frank_input_adapter.c) ---- */
void ps2kbd_init(void);
void ps2kbd_tick(void);
int ps2kbd_get_key(int *pressed, unsigned char *key);
uint8_t ps2kbd_get_modifiers(void);
bool ps2kbd_is_reset_combo(void);   /* Ctrl+Alt+Delete */
bool ps2kbd_is_turbo(void);
bool ps2kbd_is_show_speed(void);
uint32_t ps2kbd_get_numpad_state(void);
uint32_t apple_input_pad(void);
/* the menus' keys: HID usages, pressed and let go */
void apple_input_set_ui_mode(bool on);
void apple_input_ui_poll(void);
bool apple_input_ui_key(uint8_t *hid, bool *down);
void apple_input_ui_tap(uint8_t hid);

/* gamepad button bits */
#define DPAD_HOME   0x010000
#define DPAD_LEFT   0x001000
#define DPAD_RIGHT  0x004000
#define DPAD_DOWN   0x000400
#define DPAD_UP     0x000100
#define DPAD_START  0x000040
#define DPAD_SELECT 0x000010
#define DPAD_B      0x000004
#define DPAD_A      0x000001

/* the board's activity LED, where it has one */
static inline void apple_led(bool on)
{
#ifdef PICO_DEFAULT_LED_PIN
    gpio_put(PICO_DEFAULT_LED_PIN, on);
#else
    (void)on;
#endif
}
