/*
 * apple_settings.h - the settings, kept in /apple/frank-apple.cfg
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include <stdbool.h>

typedef struct {
    int output;          /* FRANK_AUDIO_AUTO, I2S, PWM, HDMI */
    int volume;          /* 0..16 */
    int crt;             /* 0 off, 1 scanlines, 2 aperture grille */
    int crt_strength;    /* 0..10 */
    int welcome;         /* the welcome screen at power-on */
} apple_settings_t;

extern apple_settings_t g_settings;

void settings_init(void);
bool settings_save(void);

int settings_audio_output(void);
bool settings_output_available(int out);
int settings_volume(void);
/* DEL held at power-on: DVI for this boot, the sound off HDMI */
void settings_force_dvi(void);

/* The CPU clock: the saved one is tried once at power-on (true: it moved,
 * mount the card again), and kept once the Apple II runs */
bool settings_boot_clock(void);
void settings_boot_ok(void);
int settings_running_mhz(void);
bool settings_clock_fits(int mhz);
int settings_clock_failed(void);   /* the one that did not start this boot, or 0 */
bool settings_change_clock(int mhz);
