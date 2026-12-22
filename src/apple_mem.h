/*
 * apple_mem.h - the emulator's SRAM lent to the menus' 640x480 screen
 *
 * The menus' screen is 300 KB, more than the SRAM has free while the Apple
 * runs. Its rows are the emulator's own SRAM instead: the two frames with
 * the 80-column text (frank_video_adapter.c) and the page cache of the
 * Apple's RAM (mii.c), 420 rows, and a block of the SRAM heap for the other
 * 60, taken only while the menus are shown. apple_mem_out() puts the
 * emulator's aside in PSRAM, apple_mem_in() brings it back: nothing of the
 * emulator may run meanwhile.
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The stretches it may lend */
void apple_mem_init(void);
/* Row y (0..479) of the screen while it is out; in SRAM */
uint8_t *apple_mem_row(int y);

/* The emulator out of the way and back */
bool apple_mem_out(void);
void apple_mem_in(void);
bool apple_mem_is_out(void);
/* Where a lent stretch is meanwhile (its copy in PSRAM), or p itself */
const void *apple_mem_aside(const void *p);
