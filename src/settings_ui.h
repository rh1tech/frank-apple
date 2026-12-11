#pragma once
#include <stdbool.h>
#include <stdint.h>

void settings_init(void);
void settings_toggle(void);
bool settings_visible(void);
bool settings_needs_redraw(void);
bool settings_handle_key(uint8_t key);
void settings_render(uint8_t *fb, int width, int height);
int settings_audio_output(void);
bool settings_output_available(int out);
int settings_volume(void);
bool settings_boot_clock(void);
/* DEL held at power-on: DVI for this boot, the sound off HDMI (not saved) */
void settings_force_dvi(void);
void settings_boot_ok(void);
