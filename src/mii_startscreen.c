/*
 * Apple II-style startup display.
 */
#include "mii_startscreen.h"
#include "apple_io.h"
#include "settings_ui.h"
#include "frank/input.h"
#include "frank/platform.h"
#include "pico/stdlib.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#define WIDTH 320
#define HEIGHT 240
#define GLOW 1
#define TEXT 3
#define CURSOR 4
#define TYPE_DELAY_US 10000u
#define SCREEN_TIME_US 10000000u
#define HID_DELETE 0x4C      /* Delete, and the keypad's Del (. without Num Lock) */
#define HID_KP_DELETE 0x63

extern const uint8_t mii_rom_iiee_video[4096];
extern void apple_video_commit_palette(void);

typedef struct {
    int x, y, scale;
    char text[41];
} terminal_line_t;

static void pixel(uint8_t *buffer, int x, int y, uint8_t color, bool only_black)
{
    if (x < 0 || x >= WIDTH || y < 0 || y >= HEIGHT) return;
    uint8_t *p = buffer + y * (WIDTH / 2) + x / 2;
    unsigned shift = (x & 1) * 4;
    if (only_black && ((*p >> shift) & 15)) return;
    *p = (*p & ~(15u << shift)) | (color << shift);
}

static void cursor(uint8_t *buffer, int x, int y, bool visible)
{
    for (int dy = 0; dy < 8; dy++)
        for (int dx = 0; dx < 8; dx++)
            pixel(buffer, x + dx, y + dy, visible ? CURSOR : 0, false);
}

static void glyph(uint8_t *buffer, int x, int y, int scale, char ch)
{
    unsigned char c = (unsigned char)toupper((unsigned char)ch);
    if (c < 0x20 || c > 0x5f) c = '?';
    const uint8_t *bits = mii_rom_iiee_video + (c & 0x3f) * 8;
    for (int gy = 0; gy < 8; gy++)
        for (int gx = 0; gx < 7; gx++)
            if (bits[gy] & (1u << gx))
                for (int sy = 0; sy < scale; sy++)
                    for (int sx = 0; sx < scale; sx++) {
                        int px = x + gx * scale + sx, py = y + gy * scale + sy;
                        pixel(buffer, px - 1, py, GLOW, true);
                        pixel(buffer, px + 1, py, GLOW, true);
                        pixel(buffer, px, py - 1, GLOW, true);
                        pixel(buffer, px, py + 1, GLOW, true);
                        pixel(buffer, px, py, TEXT, false);
                    }
}

int mii_startscreen_show(mii_startscreen_info_t *info)
{
    if (!info) return -1;
    uint8_t *buffer = graphics_get_buffer();
    if (!buffer) return -1;

    graphics_set_palette(0, 0x000000);
    graphics_set_palette(GLOW, 0x303030);
    graphics_set_palette(2, 0x777777);
    graphics_set_palette(TEXT, 0xd0d0d0);
    graphics_set_palette(CURSOR, 0xffffff);
    apple_video_commit_palette();
    memset(buffer, 0, WIDTH * HEIGHT / 2);

    terminal_line_t lines[] = {
        {116, 22, 1, "FRANK APPLE"},
        {24, 38, 1, ""},
        {24, 59, 1, ""},
        {24, 71, 1, ""},
        {24, 95, 1, "MII EMULATOR (C) MICHEL POLLET"},
        {24, 107, 1, "PORT (C) 2025-2026 MIKHAIL MATVEEV"},
        {24, 119, 1, "MIT LICENSE"},
        {24, 143, 1, "GITHUB.COM/RH1TECH/FRANK-APPLE"},
        {24, 167, 1, "F11 DISKS  /  F12 SETTINGS"},
        {24, 179, 1, "SCROLL LOCK: TURBO"},
    };
    snprintf(lines[1].text, sizeof(lines[1].text), "APPLE //E EMULATOR  %s", info->version);
    snprintf(lines[2].text, sizeof(lines[2].text), "BOARD %s    CPU %lu MHZ",
             info->board, (unsigned long)info->cpu_mhz);
#if PSRAM_MAX_FREQ_MHZ
    snprintf(lines[3].text, sizeof(lines[3].text), "PSRAM %lu MB / %lu MHZ  FLASH %lu MHZ",
             (unsigned long)(info->psram_sz >> 20), (unsigned long)info->psram_mhz,
             (unsigned long)info->flash_mhz);
#endif
    uint32_t start = time_us_32(), next = start;
    unsigned row = 0, col = 0;
    int cursor_x = lines[0].x, cursor_y = lines[0].y;
    bool cursor_visible = true;
    cursor(buffer, cursor_x, cursor_y, true);
    /* DEL held while the board starts, or pressed while this screen is up:
     * DVI for this boot. Watched for as long as the screen is up, so a USB
     * keyboard that enumerates late (behind a hub) still counts; a wireless
     * one's press made before its receiver was up is lost, so a press later
     * counts too. The picture changes over within a frame. DEL does not end
     * the screen. */
    bool dvi = false, del_down = false;
    while (time_us_32() - start < SCREEN_TIME_US) {
        frank_watchdog_feed();
        frank_input_poll();
        if (!dvi && (del_down || frank_input_key_held(HID_DELETE) || frank_input_key_held(HID_KP_DELETE))) {
            dvi = true;
            settings_force_dvi();
            static const char note[] = "DEL: DVI MODE, SOUND ON AUTO";
            for (int i = 0; note[i]; i++) glyph(buffer, 24 + i * 8, 203, 1, note[i]);
        }
        frank_key_t event;
        while (frank_input_key(&event)) {
            if (event.key == HID_DELETE || event.key == HID_KP_DELETE)
                del_down |= event.down;
            else if (event.down)
                return 0;
        }
        uint32_t now = time_us_32();
        if (row < sizeof(lines) / sizeof(lines[0]) && (int32_t)(now - next) >= 0) {
            terminal_line_t *current = &lines[row];
            if (cursor_visible) cursor(buffer, cursor_x, cursor_y, false);
            if (current->text[col]) {
                glyph(buffer, current->x + col * 8 * current->scale, current->y,
                      current->scale, current->text[col]);
                col++;
            }
            cursor_x = current->x + col * 8 * current->scale;
            cursor_y = current->y;
            if (!current->text[col]) {
                row++;
                col = 0;
                if (row < sizeof(lines) / sizeof(lines[0])) {
                    cursor_x = lines[row].x;
                    cursor_y = lines[row].y;
                }
            }
            cursor(buffer, cursor_x, cursor_y, true);
            cursor_visible = true;
            next = now + TYPE_DELAY_US;
        } else if (row == sizeof(lines) / sizeof(lines[0])) {
            bool visible = ((now - start) / 350000u & 1u) == 0;
            if (visible != cursor_visible) {
                cursor(buffer, cursor_x, cursor_y, visible);
                cursor_visible = visible;
            }
        }
        sleep_ms(1);
    }
    return 0;
}
