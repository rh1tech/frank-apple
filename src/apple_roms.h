/*
 * frank-apple — the Apple //e's ROMs, read from the SD card (none is in the firmware)
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define APPLE_ROMS_DIR "/apple/roms"

/* The card is mounted: reads them into PSRAM and registers them with
 * mii_rom.c. Before mii_init(). False: one is missing. */
bool apple_roms_load(void);
/* the files, for the screen that asks for them: "name - what", NULL last */
extern const char *const apple_roms_files[];
