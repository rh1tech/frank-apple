#include "settings_ui.h"
#include "frank/audio.h"
#include "frank/video.h"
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
static int selected, output = FRANK_AUDIO_HDMI, volume = 16;
static char status[40];
static const char *const labels[] = {"Sound output", "Volume", "Save settings", "Reset Apple II"};
static const char *const outputs[] = {"Auto", "I2S", "PWM", "HDMI"};
static const char *const help[] = {
    "Where the Apple II speaker plays. Left/Right\nchanges it; greyed outputs are not fitted.",
    "Speaker loudness. Left/Right changes it;\n16 is full volume, 0 is silent.",
    "Writes the output and volume to\n/apple/frank-apple.cfg on the SD card.",
    "Cold-restarts the emulated Apple II;\nprograms in its memory are lost.",
};

/* frank-sdk's video keeps its HDMI audio ring in VGA and composite builds
 * too, so frank_audio_available() says yes to HDMI there: the sound would
 * go nowhere. HDMI audio only where the picture goes out over HDMI. */
bool settings_output_available(int out)
{
    if (out == FRANK_AUDIO_HDMI) {
        const char *video = frank_video_backend();
        if (!strcmp(video, "vga") || !strcmp(video, "composite"))
            return false;
    }
    return frank_audio_available((frank_audio_out_t)out);
}

int settings_audio_output(void) { return output; }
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
    if (!settings_output_available(FRANK_AUDIO_HDMI))
        output = FRANK_AUDIO_AUTO;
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
    }
    if (f_close(&file) != FR_OK)
        printf("settings: error closing config file\n");
    if (!settings_output_available(output)) {
        printf("settings: saved audio output unavailable, using auto\n");
        output = FRANK_AUDIO_AUTO;
    }
}

static void save_settings(void)
{
    FIL file;
    FRESULT result = f_open(&file, "/apple/frank-apple.cfg", FA_CREATE_ALWAYS | FA_WRITE);
    if (result != FR_OK) {
        snprintf(status, sizeof(status), "Save failed: %s", ui_fs_error(result));
        return;
    }
    char data[64];
    int len = snprintf(data, sizeof(data), "audio=%d\nvolume=%d\n", output, volume);
    UINT written = 0;
    result = f_write(&file, data, len, &written);
    FRESULT closed = f_close(&file);
    if (result == FR_OK && closed == FR_OK && written == (UINT)len)
        snprintf(status, sizeof(status), "Saved to SD card");
    else
        snprintf(status, sizeof(status), "Save failed: %s",
                 ui_fs_error(result != FR_OK ? result : closed != FR_OK ? closed : FR_DENIED));
}

bool settings_handle_key(uint8_t key)
{
    if (!visible) return false;
    dirty = true;
    if (key == 0x1b || key == 0xfc) {
        visible = false;
    } else if (key == 0x0b) {
        selected = (selected + 3) % 4;
    } else if (key == 0x0a) {
        selected = (selected + 1) % 4;
    } else if (key == 0x08 || key == 0x15 || key == 0x0d) {
        int delta = key == 0x08 ? -1 : 1;
        if (selected == 0) {
            int next = (output + delta + 4) % 4;
            if (!settings_output_available(next)) {
                snprintf(status, sizeof(status), "Output unavailable");
            } else if (mii_audio_set_output(next)) {
                output = next;
                snprintf(status, sizeof(status), "Output: %s", output_name());
            } else {
                snprintf(status, sizeof(status), "Audio switch failed");
            }
        } else if (selected == 1) {
            int next = volume + delta;
            if (next >= 0 && next <= 16) volume = next;
            frank_audio_set_volume(16 - volume);
        } else if (key == 0x0d && selected == 2) {
            save_settings();
        } else if (key == 0x0d && selected == 3) {
            mii_reset(&g_mii, true);
            visible = false;
        }
    }
    return true;
}

static const ui_icon_t icons[] = {UI_ICON_SPEAKER, UI_ICON_VOLUME, UI_ICON_SAVE, UI_ICON_RESET};

static void draw_value(int x, int y, int w)
{
    if (selected == 0) {
        int bw = (w - 3 * 6) / 4;
        for (int i = 0; i < 4; i++) {
            bool on = settings_output_available(i);
            ui_button(x + i * (bw + 6), y, bw, 22, outputs[i], i == output, on);
        }
        char now[40];
        snprintf(now, sizeof(now), "Playing through: %s", output_name());
        ui_text(x, y + 32, now, UI_GREY5);
    } else if (selected == 1) {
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
        ui_button(x, y, 120, 22, selected == 2 ? "Save" : "Reset", true, true);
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
    int lw = wide ? 250 : width - 10, lh = wide ? 268 : 76;  /* as tall as the detail window */
    int row_h = wide ? 26 : 13;
    int top = ui_window(lx, ly, lw, lh, "Settings", true);
    for (int i = 0; i < 4; i++) {
        int ry = top + 4 + i * row_h;
        bool sel = i == selected;
        if (sel) ui_fill(lx + 4, ry, lw - 8, row_h - 2, UI_ACCENT);
        uint8_t fg = sel ? UI_WHITE : UI_BLACK;
        int ty = ry + (row_h - 2 - UI_FONT_H) / 2;
        if (wide) ui_icon(lx + 10, ry + (row_h - 14) / 2, icons[i], fg);
        ui_text(lx + (wide ? 30 : 8), ty, labels[i], fg);
        char value[16] = "";
        if (i == 0) snprintf(value, sizeof(value), "%s", outputs[output]);
        else if (i == 1) snprintf(value, sizeof(value), "%d", volume);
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
            ui_text(dx + 12, sy + 2, "Changes apply at once; Save keeps them.", UI_GREY5);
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
