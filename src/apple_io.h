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

/* gamepad button bits */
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
