/*
 * mii_startscreen.h
 *
 * Start screen display for FRANK Apple before emulator initialization
 * Shows system information before the emulator starts
 */

#ifndef MII_STARTSCREEN_H
#define MII_STARTSCREEN_H

#include <stdint.h>

typedef struct {
    const char *title;
    const char *subtitle;
    const char *version;
    uint32_t cpu_mhz;
#if PSRAM_MAX_FREQ_MHZ
    uint32_t psram_mhz;
    uint32_t psram_sz;
    uint32_t flash_mhz;
#endif
    const char *board;      /* frank-sdk board ID: M2, NA, ... */
} mii_startscreen_info_t;

/**
 * Display a start screen with system information
 * Returns 0 after the display timeout, or -1 if it cannot be drawn
 */
int mii_startscreen_show(mii_startscreen_info_t *info);

#endif // MII_STARTSCREEN_H
