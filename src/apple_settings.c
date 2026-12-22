/*
 * apple_settings.c - the settings kept in /apple/frank-apple.cfg, and the
 * CPU clock taken from there at power-on (apple_settings.h)
 *
 * SPDX-License-Identifier: MIT
 */
#include "apple_settings.h"
#include "frank/audio.h"
#include "frank/video.h"
#include "frank/clocks.h"
#include "frank/platform.h"
#include "frank/psram.h"
#include "hardware/clocks.h"
#include "hardware/vreg.h"
#include "ff.h"
#include "mii_audio_i2s.h"

#include <stdio.h>
#include <string.h>

#define CONFIG "/apple/frank-apple.cfg"

/* The sound on Auto by default: I2S or PWM where the board has them, so the
 * picture is plain DVI (frank_audio: HDMI only while the sound is on HDMI)
 * until HDMI sound is chosen; HDMI on a board with no other output (FN) */
apple_settings_t g_settings = {
    .output = FRANK_AUDIO_AUTO, .volume = 16, .crt = 0, .crt_strength = 5, .welcome = 1,
};
static int cpu_cfg;          /* the saved clock in MHz, 0: the image's own (FRANK_CPU_MHZ) */
static bool clock_try;       /* the saved clock is being tried this boot */
static int clock_failed;     /* a clock that did not start, reverted this boot */

/* frank-sdk offers HDMI sound only where the picture is HDMI */
bool settings_output_available(int out)
{
    return frank_audio_available((frank_audio_out_t)out);
}

/* The clocks this build can run: 640x480 wants a multiple of 126 MHz, PIO
 * HDMI and murm's DVI a multiple of 252, composite 504, and PIO-USB a
 * multiple of 12 (378 is not one). The one-pin composite has a clock of its
 * own (501), and no other. */
bool settings_clock_fits(int mhz)
{
    if (mhz != 252 && mhz != 378 && mhz != 504) return false;
#if FRANK_VIDEO_OUT_CVBS
    return false;
#endif
#if FRANK_VIDEO_OUT_COMPOSITE
    if (mhz != 504) return false;
#endif
#if (FRANK_VIDEO_HDMI_BACKEND_PIO || FRANK_VIDEO_USE_PIO || FRANK_VIDEO_HDMI_MURM) && \
    !FRANK_VIDEO_OUT_VGA && !FRANK_VIDEO_OUT_COMPOSITE
    if (mhz == 378) return false;
#endif
#if FRANK_USB_HOST == 2
    if (mhz == 378) return false;
#endif
    return true;
}

int settings_running_mhz(void) { return (int)(clock_get_hz(clk_sys) / 1000000); }
int settings_clock_failed(void) { return clock_failed; }

int settings_audio_output(void) { return g_settings.output; }
int settings_volume(void) { return g_settings.volume; }

static FRESULT write_settings(bool trying);

/* For a monitor that shows nothing of the HDMI picture: DVI (murm386's DEL,
 * DnCraptor). HDMI sound is then not offered; a saved HDMI output goes back
 * to Auto, saved, so the next boots start in DVI too. */
void settings_force_dvi(void)
{
    frank_video_force_dvi();
    if (g_settings.output == FRANK_AUDIO_HDMI) {
        g_settings.output = FRANK_AUDIO_AUTO;
        write_settings(clock_try);   /* a clock on trial keeps its mark */
    }
    printf("settings: DEL: DVI, the sound on Auto\n");
}

void settings_init(void)
{
    FIL file;
    if (f_open(&file, CONFIG, FA_READ) != FR_OK)
        return;
    char line[64];
    while (f_gets(line, sizeof(line), &file)) {
        int value;
        if (sscanf(line, "audio=%d", &value) == 1 && value >= 0 && value <= 3)
            g_settings.output = value;
        else if (sscanf(line, "volume=%d", &value) == 1 && value >= 0 && value <= 16)
            g_settings.volume = value;
        else if (sscanf(line, "crt=%d", &value) == 1 && value >= 0 && value <= 2)
            g_settings.crt = value;
        else if (sscanf(line, "crt_strength=%d", &value) == 1 && value >= 0 && value <= 10)
            g_settings.crt_strength = value;
        else if (sscanf(line, "welcome=%d", &value) == 1)
            g_settings.welcome = value != 0;
        else if (sscanf(line, "cpu=%d", &value) == 1)
            cpu_cfg = settings_clock_fits(value) ? value : 0;
        else if (sscanf(line, "clock_try=%d", &value) == 1)
            clock_try = value != 0;
    }
    if (f_close(&file) != FR_OK)
        printf("settings: error closing config file\n");
    if (!settings_output_available(g_settings.output)) {
        printf("settings: saved audio output unavailable, using auto\n");
        g_settings.output = FRANK_AUDIO_AUTO;
    }
}

/* Writes the settings; FR_OK when every byte reached the card. */
static FRESULT write_settings(bool trying)
{
    FIL file;
    FRESULT result = f_open(&file, CONFIG, FA_CREATE_ALWAYS | FA_WRITE);
    if (result != FR_OK)
        return result;
    char data[160];
    int len = snprintf(data, sizeof(data),
                       "audio=%d\nvolume=%d\ncrt=%d\ncrt_strength=%d\nwelcome=%d\ncpu=%d\nclock_try=%d\n",
                       g_settings.output, g_settings.volume, g_settings.crt, g_settings.crt_strength,
                       g_settings.welcome, cpu_cfg, trying ? 1 : 0);
    UINT written = 0;
    result = f_write(&file, data, len, &written);
    FRESULT closed = f_close(&file);
    if (result != FR_OK) return result;
    if (closed != FR_OK) return closed;
    return written == (UINT)len ? FR_OK : FR_DENIED;
}

bool settings_save(void) { return write_settings(false) == FR_OK; }

/* The board restarts at the clock; false when that could not be saved. The
 * image's own clock is stored as "none", so a 504 MHz image flashed later
 * runs at 504, not at a 252 saved here. */
bool settings_change_clock(int mhz)
{
    const int old = cpu_cfg;
    cpu_cfg = mhz == FRANK_CPU_MHZ ? 0 : mhz;
    if (write_settings(false) != FR_OK) {
        cpu_cfg = old;
        return false;
    }
    frank_reboot_clean(false);
    return true;
}

/* At boot, before the picture starts: the saved clock, tried once. The file
 * says clock_try=1 while a boot at that clock is under way; a boot that
 * never reached the Apple II (a hang, the watchdog) leaves it there, and the
 * next boot goes back to the build's clock. Returns true when the clock
 * moved (the SD card is mounted again by the caller). */
bool settings_boot_clock(void)
{
    if (cpu_cfg == FRANK_CPU_MHZ)
        cpu_cfg = 0;   /* the image's own clock: nothing to override */
    if (!cpu_cfg || cpu_cfg == settings_running_mhz())
        return false;
    if (clock_try) {
        printf("settings: the last boot at %d MHz failed, back to %d MHz\n", cpu_cfg, settings_running_mhz());
        clock_failed = cpu_cfg;
        cpu_cfg = 0;
        write_settings(false);
        return false;
    }
    if (write_settings(true) != FR_OK)
        return false;   /* no way to undo a bad clock: stay */
    clock_try = true;
    const int mhz = cpu_cfg;
    const unsigned vreg = mhz >= 504 ? VREG_VOLTAGE_1_65 : mhz >= 378 ? VREG_VOLTAGE_1_50 : VREG_VOLTAGE_1_10;
#ifdef FRANK_FLASH_RXDELAY
    const int rx = mhz == FRANK_BOARD_CPU_MHZ ? FRANK_FLASH_RXDELAY : -1;
#else
    const int rx = -1;
#endif
    /* frank-sdk orders voltage and clock for either direction, and keeps
     * the board's tuned PSRAM read delay to the board's own clock */
    frank_clocks_apply((unsigned)mhz, vreg, mhz == FRANK_BOARD_CPU_MHZ ? FRANK_FLASH_MHZ : 66, rx);
    frank_psram_retime(mhz == FRANK_BOARD_CPU_MHZ ? FRANK_PSRAM_MHZ : 133);
    printf("settings: clk_sys %d MHz\n", settings_running_mhz());
    return true;
}

/* The Apple II is running: the tried clock is good. */
void settings_boot_ok(void)
{
    if (!clock_try) return;
    clock_try = false;
    write_settings(false);
}
