/*
 * frank-apple — the Apple //e's ROMs from the SD card (apple_roms.h)
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: MIT
 */
#include "apple_roms.h"

#include <stdio.h>
#include <string.h>

#include "ff.h"
#include "frank/platform.h"
#include "mii_rom.h"
#include "pixfont.h"

#define MAIN_SIZE 0x4000u
#define VIDEO_SIZE 0x1000u
#define DISK2_SIZE 0x100u

static mii_rom_t main_rom = {.name = "iiee", .class = "main", .description = "Apple IIe Enhanced ROM", .len = MAIN_SIZE};
static mii_rom_t video_rom = {.name = "iiee_video", .class = "video", .description = "Apple IIe Video ROM", .len = VIDEO_SIZE};
static mii_rom_t disk2_rom = {.name = "disk2_p5", .class = "disk2_p5", .description = "Disk II P5", .len = DISK2_SIZE};

const char *const apple_roms_files[] = {
    "apple2e.rom - the enhanced //e, 16 KB (342-0304 + 342-0303)",
    "video.rom - its characters, 4 KB (342-0265)",
    "disk2.rom - the Disk II card, 256 bytes (341-0027)",
    NULL};

/* the first of the names (separated by '|') that is n bytes long, in dir */
static bool read_rom(const char *dir, const char *names, uint8_t *to, unsigned n) {
    char path[96];
    while (*names) {
        const char *end = strchr(names, '|');
        const int len = end ? (int)(end - names) : (int)strlen(names);
        snprintf(path, sizeof path, "%s/%.*s", dir, len, names);
        names += end ? len + 1 : len;
        FIL f;
        if (f_open(&f, path, FA_READ) != FR_OK) continue;
        UINT got = 0;
        const bool ok = f_size(&f) == n && f_read(&f, to, n, &got) == FR_OK && got == n;
        if (!ok) printf("roms: %s: %lu bytes, not %u: left alone\n", path, (unsigned long)f_size(&f), n);
        f_close(&f);
        if (ok) {
            printf("roms: %s\n", path);
            return true;
        }
    }
    return false;
}

bool apple_roms_load(void)
{
    static uint8_t *mem;
    if (!mem) mem = frank_psram_malloc(MAIN_SIZE + VIDEO_SIZE + DISK2_SIZE);
    if (!mem) {
        printf("roms: no PSRAM for them\n");
        return false;
    }
    uint8_t *const video = mem + MAIN_SIZE, *const disk2 = video + VIDEO_SIZE;
    const char *const d = APPLE_ROMS_DIR;
    /* one file, or the two chips */
    const bool main_ok = read_rom(d, "apple2e.rom|Apple2e_Enhanced.rom|apple2ee.rom", mem, MAIN_SIZE) ||
                         (read_rom(d, "342-0304-a.e10|342-0304-a.bin|cd.rom", mem, MAIN_SIZE / 2) &&
                          read_rom(d, "342-0303-a.e8|342-0303-a.bin|ef.rom", mem + MAIN_SIZE / 2, MAIN_SIZE / 2));
    const bool video_ok = read_rom(d, "video.rom|342-0265-a.chr|342-0265-a.bin", video, VIDEO_SIZE);
    const bool disk2_ok = read_rom(d, "disk2.rom|341-0027-a.p5|341-0027-a.bin|DISK2.rom", disk2, DISK2_SIZE);
    printf("roms: main %s, video %s, Disk II %s\n", main_ok ? "ok" : "missing", video_ok ? "ok" : "missing",
           disk2_ok ? "ok" : "missing");
    if (!main_ok || !video_ok || !disk2_ok) return false;
    pix_set_rom(video);
    if (!main_rom.rom) {
        main_rom.rom = mem;
        video_rom.rom = video;
        disk2_rom.rom = disk2;
        mii_rom_register(&main_rom);
        mii_rom_register(&video_rom);
        mii_rom_register(&disk2_rom);
    }
    return true;
}
