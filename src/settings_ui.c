#include "settings_ui.h"
#include "frank/audio.h"
#include "frank/video.h"
#include "frank/clocks.h"
#include "frank/platform.h"
#include "frank/psram.h"
#include "hardware/clocks.h"
#include "hardware/vreg.h"
#include "ff.h"
#include "mii.h"
#include "mii_audio_i2s.h"
#include "ui_canvas.h"
#include "version.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern mii_t g_mii;

static bool visible;
static bool dirty;
enum { ITEM_OUTPUT, ITEM_VOLUME, ITEM_CLOCK, ITEM_SAVE, ITEM_RESET, ITEM_COUNT };
/* Auto by default: I2S or PWM where the board has them, so the picture is
 * plain DVI (frank_audio: HDMI only while the sound is on HDMI) until HDMI
 * sound is chosen; HDMI on a board with no other output (FN) */
static int selected, output = FRANK_AUDIO_AUTO, volume = 16;
static int cpu_cfg;          /* the saved clock in MHz, 0: the image's own (FRANK_CPU_MHZ) */
static int cpu_pick;         /* the clock chosen in the menu, not yet applied */
static bool clock_try;       /* the saved clock is being tried this boot */
static int clock_failed;     /* a clock that did not start, reverted this boot */
static char status[40];
static const char *const labels[] = {"Sound output", "Volume", "CPU clock", "Save settings", "Reset Apple II"};
static const int clocks[] = {252, 378, 504};
static const char *const outputs[] = {"Auto", "I2S", "PWM", "HDMI"};
static const char *const help[] = {
    "Where the Apple II speaker plays. Left/Right\nchanges it; greyed outputs are not fitted.",
    "Speaker loudness. Left/Right changes it;\n16 is full volume, 0 is silent.",
    "Left/Right picks the clock, Enter saves it\nand restarts. Greyed clocks do not fit.",
    "Writes the output and volume to\n/apple/frank-apple.cfg on the SD card.",
    "Cold-restarts the emulated Apple II;\nprograms in its memory are lost.",
};

/* frank-sdk offers HDMI sound only where the picture is HDMI */
bool settings_output_available(int out)
{
    return frank_audio_available((frank_audio_out_t)out);
}

/* The clocks this build can run: 640x480 wants a multiple of 126 MHz, PIO
 * HDMI and murm's DVI a multiple of 252, composite 504, and PIO-USB a
 * multiple of 12 (378 is not one). */
static bool clock_fits(int mhz)
{
    if (mhz != 252 && mhz != 378 && mhz != 504) return false;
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

static int running_mhz(void) { return (int)(clock_get_hz(clk_sys) / 1000000); }

int settings_audio_output(void) { return output; }

static FRESULT write_settings(bool trying);

/* For a monitor that shows nothing of the HDMI picture: DVI (murm386's DEL,
 * DnCraptor). HDMI sound is then not offered; a saved HDMI output goes back
 * to Auto, saved, so the next boots start in DVI too. */
void settings_force_dvi(void)
{
    frank_video_force_dvi();
    if (output == FRANK_AUDIO_HDMI) {
        output = FRANK_AUDIO_AUTO;
        write_settings(clock_try);   /* a clock on trial keeps its mark */
    }
    printf("settings: DEL held at power-on: DVI, the sound on Auto\n");
}
int settings_volume(void) { return volume; }
bool settings_visible(void) { return visible; }

/* the output in use, named as on the buttons (frank_audio_name() is the
 * driver's lowercase log name) */
static const char *output_name(void)
{
    static const char *const names[][2] = {
        {"i2s", "I2S"}, {"pwm", "PWM"}, {"hdmi", "HDMI"}, {"speaker", "Speaker"},
        {"headphones", "Headphones"}, {"pcm5122", "PCM5122 DAC"}, {"none", "None"},
    };
    const char *name = frank_audio_name();
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++)
        if (!strcmp(name, names[i][0])) return names[i][1];
    return name;
}
bool settings_needs_redraw(void) { return dirty; }
void settings_toggle(void) { visible = !visible; dirty = visible; status[0] = 0; }

void settings_init(void)
{
    FIL file;
    if (f_open(&file, "/apple/frank-apple.cfg", FA_READ) != FR_OK)
        return;
    char line[64];
    while (f_gets(line, sizeof(line), &file)) {
        int value;
        if (sscanf(line, "audio=%d", &value) == 1 && value >= 0 && value <= 3)
            output = value;
        else if (sscanf(line, "volume=%d", &value) == 1 && value >= 0 && value <= 16)
            volume = value;
        else if (sscanf(line, "cpu=%d", &value) == 1)
            cpu_cfg = clock_fits(value) ? value : 0;
        else if (sscanf(line, "clock_try=%d", &value) == 1)
            clock_try = value != 0;
    }
    if (f_close(&file) != FR_OK)
        printf("settings: error closing config file\n");
    if (!settings_output_available(output)) {
        printf("settings: saved audio output unavailable, using auto\n");
        output = FRANK_AUDIO_AUTO;
    }
}

/* Writes the settings; FR_OK when every byte reached the card. */
static FRESULT write_settings(bool trying)
{
    FIL file;
    FRESULT result = f_open(&file, "/apple/frank-apple.cfg", FA_CREATE_ALWAYS | FA_WRITE);
    if (result != FR_OK)
        return result;
    char data[96];
    int len = snprintf(data, sizeof(data), "audio=%d\nvolume=%d\ncpu=%d\nclock_try=%d\n",
                       output, volume, cpu_cfg, trying ? 1 : 0);
    UINT written = 0;
    result = f_write(&file, data, len, &written);
    FRESULT closed = f_close(&file);
    if (result != FR_OK) return result;
    if (closed != FR_OK) return closed;
    return written == (UINT)len ? FR_OK : FR_DENIED;
}

static void save_settings(void)
{
    FRESULT result = write_settings(false);
    if (result == FR_OK)
        snprintf(status, sizeof(status), "Saved to SD card");
    else
        snprintf(status, sizeof(status), "Save failed: %s", ui_fs_error(result));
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
    cpu_pick = cpu_cfg ? cpu_cfg : running_mhz();
    if (!cpu_cfg || cpu_cfg == running_mhz())
        return false;
    if (clock_try) {
        printf("settings: the last boot at %d MHz failed, back to %d MHz\n", cpu_cfg, running_mhz());
        clock_failed = cpu_cfg;
        cpu_cfg = 0;
        cpu_pick = running_mhz();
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
    printf("settings: clk_sys %d MHz\n", running_mhz());
    return true;
}

/* The Apple II is running: the tried clock is good. */
void settings_boot_ok(void)
{
    if (!clock_try) return;
    clock_try = false;
    write_settings(false);
}

bool settings_handle_key(uint8_t key)
{
    if (!visible) return false;
    dirty = true;
    if (key == 0x1b || key == 0xfc) {
        visible = false;
    } else if (key == 0x0b) {
        selected = (selected + ITEM_COUNT - 1) % ITEM_COUNT;
    } else if (key == 0x0a) {
        selected = (selected + 1) % ITEM_COUNT;
    } else if (key == 0x08 || key == 0x15 || key == 0x0d) {
        int delta = key == 0x08 ? -1 : 1;
        if (selected == ITEM_OUTPUT) {
            int next = (output + delta + 4) % 4;
            if (!settings_output_available(next)) {
                snprintf(status, sizeof(status), "Output unavailable");
            } else if (mii_audio_set_output(next)) {
                output = next;
                snprintf(status, sizeof(status), "Output: %s", output_name());
            } else {
                snprintf(status, sizeof(status), "Audio switch failed");
            }
        } else if (selected == ITEM_VOLUME) {
            int next = volume + delta;
            if (next >= 0 && next <= 16) volume = next;
            frank_audio_set_volume(16 - volume);
        } else if (selected == ITEM_CLOCK && key != 0x0d) {
            int i = 0;
            while (i < 3 && clocks[i] != cpu_pick) i++;
            for (int step = 0; step < 3; step++) {
                i = (i + delta + 3) % 3;
                if (clock_fits(clocks[i])) break;
            }
            cpu_pick = clocks[i];
        } else if (selected == ITEM_CLOCK) {
            if (cpu_pick == running_mhz()) {
                snprintf(status, sizeof(status), "Already at %d MHz", cpu_pick);
            } else {
                int old = cpu_cfg;
                /* the image's own clock is stored as "none", so a 504 MHz
                 * image flashed later runs at 504, not at a 252 saved here */
                cpu_cfg = cpu_pick == FRANK_CPU_MHZ ? 0 : cpu_pick;
                FRESULT r = write_settings(false);
                if (r != FR_OK) {
                    cpu_cfg = old;
                    snprintf(status, sizeof(status), "Save failed: %s", ui_fs_error(r));
                } else {
                    frank_reboot_clean(false);
                }
            }
        } else if (key == 0x0d && selected == ITEM_SAVE) {
            save_settings();
        } else if (key == 0x0d && selected == ITEM_RESET) {
            mii_reset(&g_mii, true);
            visible = false;
        }
    }
    return true;
}

static const ui_icon_t icons[] = {UI_ICON_SPEAKER, UI_ICON_VOLUME, UI_ICON_CLOCK, UI_ICON_SAVE, UI_ICON_RESET};

static void draw_value(int x, int y, int w)
{
    if (selected == ITEM_CLOCK) {
        int bw = (w - 2 * 6) / 3;
        for (int i = 0; i < 3; i++) {
            char label[12];
            snprintf(label, sizeof(label), "%d MHz", clocks[i]);
            ui_button(x + i * (bw + 6), y, bw, 22, label, clocks[i] == cpu_pick, clock_fits(clocks[i]));
        }
        char now[48];
        snprintf(now, sizeof(now), "Running at %d MHz", running_mhz());
        ui_text(x, y + 32, now, UI_GREY5);
        if (clock_failed) {
            snprintf(now, sizeof(now), "%d MHz did not start: back to %d", clock_failed, running_mhz());
            ui_text(x, y + 46, now, UI_FAIL);
        }
        return;
    }
    if (selected == ITEM_OUTPUT) {
        int bw = (w - 3 * 6) / 4;
        for (int i = 0; i < 4; i++) {
            bool on = settings_output_available(i);
            ui_button(x + i * (bw + 6), y, bw, 22, outputs[i], i == output, on);
        }
        char now[40];
        snprintf(now, sizeof(now), "Playing through: %s", output_name());
        ui_text(x, y + 32, now, UI_GREY5);
    } else if (selected == ITEM_VOLUME) {
        int seg = (w - 2) / 16;
        ui_fill(x, y, seg * 16 + 2, 22, UI_WHITE);
        ui_frame(x, y, seg * 16 + 2, 22, UI_BLACK);
        for (int i = 0; i < 16; i++) {
            int h = 4 + i;
            ui_fill(x + 2 + i * seg, y + 20 - h, seg - 2, h,
                    i < volume ? (i >= 13 ? UI_WARN : UI_ACCENT) : UI_GREY2);
        }
        char now[24];
        snprintf(now, sizeof(now), volume ? "%d of 16" : "Muted", volume);
        ui_text(x, y + 32, now, UI_GREY5);
    } else {
        ui_button(x, y, 120, 22, selected == ITEM_SAVE ? "Save" : "Reset", true, true);
    }
}

static void draw_help(int x, int y, int w)
{
    char line[48];
    const char *p = help[selected];
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t n = nl ? (size_t)(nl - p) : strlen(p);
        if (n >= sizeof(line)) n = sizeof(line) - 1;
        memcpy(line, p, n);
        line[n] = 0;
        ui_text_fit(x, y, line, w, UI_BLACK);
        y += 12;
        p += n;
        if (*p == '\n') p++;
    }
}

void settings_render(uint8_t *fb, int width, int height)
{
    ui_bind(fb, width, height);
    bool wide = width >= 480;
    ui_desktop(1, wide ? "Up/Down: select   Left/Right: change   Enter: apply   Esc/F12: close" : NULL);
    int lx = wide ? 12 : 4, ly = wide ? 30 : 22;
    int lw = wide ? 250 : width - 10, lh = wide ? 268 : 89;  /* as tall as the detail window */
    int row_h = wide ? 26 : 13;
    int top = ui_window(lx, ly, lw, lh, "Settings", true);
    for (int i = 0; i < ITEM_COUNT; i++) {
        int ry = top + 4 + i * row_h;
        bool sel = i == selected;
        if (sel) ui_fill(lx + 4, ry, lw - 8, row_h - 2, UI_ACCENT);
        uint8_t fg = sel ? UI_WHITE : UI_BLACK;
        int ty = ry + (row_h - 2 - UI_FONT_H) / 2;
        if (wide) ui_icon(lx + 10, ry + (row_h - 14) / 2, icons[i], fg);
        ui_text(lx + (wide ? 30 : 8), ty, labels[i], fg);
        char value[16] = "";
        if (i == ITEM_OUTPUT) snprintf(value, sizeof(value), "%s", outputs[output]);
        else if (i == ITEM_VOLUME) snprintf(value, sizeof(value), "%d", volume);
        else if (i == ITEM_CLOCK) snprintf(value, sizeof(value), "%d MHz", running_mhz());
        if (value[0]) ui_text_right(lx + lw - 12, ty, value, sel ? UI_ACCENT_LT : UI_GREY5);
    }

    int dx = wide ? 274 : 4, dy = wide ? 30 : ly + lh + 8;
    int dw = wide ? 354 : width - 10, dh = wide ? 268 : height - dy - 16;
    top = ui_window(dx, dy, dw, dh, labels[selected], false);
    if (wide) {
        ui_icon(dx + 14, top + 12, icons[selected], UI_BLACK);
        ui_text_bold(dx + 34, top + 14, labels[selected], UI_BLACK);
        draw_help(dx + 14, top + 36, dw - 28);
        draw_value(dx + 14, top + 72, dw - 28);
        int sy = dy + dh - 30;
        ui_fill(dx + 6, sy - 6, dw - 12, 1, UI_GREY3);
        if (status[0]) {
            bool err = strstr(status, "fail") || strstr(status, "unavailable");
            ui_icon(dx + 12, sy, err ? UI_ICON_WARNING : UI_ICON_INFO, UI_BLACK);
            ui_text(dx + 30, sy + 2, status, err ? UI_FAIL : UI_OK);
        } else {
            ui_text(dx + 12, sy + 2, selected == ITEM_CLOCK ? "Enter restarts the board at the clock." :
                    "Changes apply at once; Save keeps them.", UI_GREY5);
        }

        int iy = 310;
        top = ui_window(12, iy, 616, 144, "About", false);
        static const char *const about[][2] = {
            {"Emulator", "FRANK Apple v" APPLE_VERSION " - Apple //e emulator"},
            {"Project", "github.com/rh1tech/frank-apple"},
            {"Core", "MII by Michel Pollet, ported to the RP2350"},
            {"License", "MIT (see LICENSE)"},
        };
        ui_text(24, top + 10, "Audio device", UI_GREY5);
        ui_text(120, top + 10, output_name(), UI_BLACK);
        for (int i = 0; i < 4; i++) {
            ui_text(24, top + 28 + i * 18, about[i][0], UI_GREY5);
            ui_text(120, top + 28 + i * 18, about[i][1], UI_BLACK);
        }
    } else {
        draw_value(dx + 8, top + 8, dw - 16);
        ui_text_fit(6, height - 11, status[0] ? status : "Arrows: select/change  Esc: close",
                    width - 12, UI_WHITE);
    }
    dirty = false;
}
