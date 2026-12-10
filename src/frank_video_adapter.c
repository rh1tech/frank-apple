#include "apple_io.h"
#include "frank/platform.h"
#include "frank/video.h"
#include "pico.h"
#include "hardware/sync.h"
#include "mii.h"
#include "mii_bank.h"
#include "mii_sw.h"
#include "ui_canvas.h"

#include <string.h>

/* The F11/F12 menus draw a 640x480 (or 320x240) 4bpp desktop over the very
 * memory of the Apple frame buffers and the 80-column cache: the emulator is
 * paused while a menu is up, and both are rebuilt when it closes. */
static union {
    struct {
        uint8_t framebuffer[2][320 * 240 / 2];
        uint8_t text_pixels[192][640];
    } apple;
    uint8_t ui[640 * 480 / 2];
} vram __attribute__((aligned(4)));
#define framebuffer (vram.apple.framebuffer)
#define text_pixels (vram.apple.text_pixels)
static volatile unsigned front_buffer;
static volatile int pending_buffer = -1;
static uint8_t scanline[640] __attribute__((aligned(4)));
static uint8_t palette[256 * 3];
static volatile bool video_blank;
static uint8_t ui_base = 16;  /* palette entry of menu colour 0 */
static uint16_t ui_pairs[256];  /* a 4bpp byte as two palette entries */

/* a 4bpp frame-buffer byte as its two pixels, and doubled as four */
static uint16_t pixel_pairs[256];
static uint32_t pixel_quads[256];
static const uint8_t *scanline_src;  /* the frame row now in scanline */

static void build_ui_pairs(void)
{
    for (int i = 0; i < 256; i++) {
        uint32_t lo = (uint32_t)(i & 15), hi = (uint32_t)(i >> 4);
        ui_pairs[i] = (uint16_t)((lo + ui_base) | ((hi + ui_base) << 8));
        pixel_pairs[i] = (uint16_t)(lo | hi << 8);
        pixel_quads[i] = lo | lo << 8 | hi << 16 | hi << 24;
    }
}
static uint8_t text_chars[24][80];
static const uint8_t *cached_rom;
static bool text_cache_valid;
static volatile unsigned text_mode;
static volatile bool overlay_active;
static bool hires_output;
volatile int lock_y = -1;

extern void apple_video_idle(void);
void apple_video_commit_palette(void);
uint8_t *apple_video_ui_buffer(int *width, int *height);

static const uint8_t *__not_in_flash_func(apple_row)(uint32_t row)
{
    if (video_blank)
        return NULL;
    if (overlay_active) {
        unsigned words = hires_output ? 80 : 40;
        const uint32_t *src = (const uint32_t *)(vram.ui + row * words * 4);
        uint32_t *dst = (uint32_t *)scanline;
        for (unsigned x = 0; x < words; x++) {
            uint32_t pixels = src[x];
            dst[0] = ui_pairs[pixels & 0xff] | (uint32_t)ui_pairs[(pixels >> 8) & 0xff] << 16;
            dst[1] = ui_pairs[(pixels >> 16) & 0xff] | (uint32_t)ui_pairs[pixels >> 24] << 16;
            dst += 2;
        }
        scanline_src = NULL;
        return scanline;
    }
    unsigned y = hires_output ? row >> 1 : row;
    unsigned mode = text_mode;
    if (hires_output && mode && y >= 24 && y < 216 &&
        (mode == 1 || y >= 184)) {
        return text_pixels[y - 24];
    }
    const uint8_t *src = framebuffer[front_buffer] + y * 160;
    /* each Apple row is two 640x480 lines: the second one reuses the first */
    if (src == scanline_src)
        return scanline;
    const uint32_t *s = (const uint32_t *)src;
    uint32_t *dst = (uint32_t *)scanline;
    if (hires_output) {
        for (unsigned x = 0; x < 40; x++) {
            uint32_t p = s[x];
            dst[0] = pixel_quads[p & 0xff];
            dst[1] = pixel_quads[(p >> 8) & 0xff];
            dst[2] = pixel_quads[(p >> 16) & 0xff];
            dst[3] = pixel_quads[p >> 24];
            dst += 4;
        }
    } else {
        for (unsigned x = 0; x < 40; x++) {
            uint32_t p = s[x];
            dst[0] = pixel_pairs[p & 0xff] | (uint32_t)pixel_pairs[(p >> 8) & 0xff] << 16;
            dst[1] = pixel_pairs[(p >> 16) & 0xff] | (uint32_t)pixel_pairs[p >> 24] << 16;
            dst += 2;
        }
    }
    scanline_src = src;
    return scanline;
}

static void wait_frames(unsigned n)
{
    uint32_t start = frank_video_frame_count();
    while (frank_video_frame_count() - start < n)
        tight_loop_contents();
}

static void load_palette(bool menu_colours)
{
    static uint8_t apple_low[16 * 3];
    static bool saved;
    if (ui_base == 16)
        return;
    /* PIO 640x480 shows palette entries 0..15 only: lend them to the menu */
    if (menu_colours) {
        memcpy(apple_low, palette, sizeof(apple_low));
        saved = true;
        for (int i = 0; i < 16; i++)
            graphics_set_palette((uint8_t)i, ui_palette_rgb[i]);
    } else if (saved) {
        memcpy(palette, apple_low, sizeof(apple_low));
        saved = false;
    }
    apple_video_commit_palette();
    wait_frames(2);
}

/* Emulation paused and no flip pending: hands the frame memory to the menu. */
uint8_t *apple_video_ui_open(int *width, int *height)
{
    video_blank = true;
    __dmb();
    wait_frames(1);
    load_palette(true);
    overlay_active = true;
    memset(vram.ui, 0, sizeof(vram.ui));
    return apple_video_ui_buffer(width, height);
}

uint8_t *apple_video_ui_buffer(int *width, int *height)
{
    if (!overlay_active)
        return NULL;
    *width = hires_output ? 640 : 320;
    *height = hires_output ? 480 : 240;
    return vram.ui;
}

void apple_video_ui_shown(void) { video_blank = false; }

/* Blanks the output and gives the memory back to the Apple frame buffers:
 * the caller renders a frame into apple_video_front_buffer(), then calls
 * apple_video_ui_closed(). */
void apple_video_ui_close(void)
{
    video_blank = true;
    __dmb();
    wait_frames(1);
    overlay_active = false;
    memset(&vram, 0, sizeof(vram));
    text_cache_valid = false;
    text_mode = 0;
    pending_buffer = -1;
    load_palette(false);
}

uint8_t *apple_video_front_buffer(void) { return framebuffer[front_buffer]; }

void apple_video_ui_closed(void)
{
    __dmb();
    video_blank = false;
}

bool apple_video_ui_active(void) { return overlay_active; }

/* Black before a palette change, so no pixel is shown in the wrong colours. */
void apple_video_clear(void)
{
    video_blank = true;
    __dmb();
    wait_frames(1);
    memset(framebuffer, 0, sizeof(framebuffer));
    text_mode = 0;
    __dmb();
    video_blank = false;
}

static void __not_in_flash_func(apple_vsync)(void)
{
    scanline_src = NULL;
    if (pending_buffer >= 0) {
        front_buffer = (unsigned)pending_buffer;
        __dmb();
        pending_buffer = -1;
    }
}

void apple_video_wait_flip(void)
{
    while (pending_buffer >= 0)
        tight_loop_contents();
}

uint8_t *apple_video_back_buffer(void)
{
    return pending_buffer < 0 ? framebuffer[front_buffer ^ 1] : NULL;
}

void apple_video_present(void)
{
    __dmb();
    pending_buffer = (int)(front_buffer ^ 1);
}

void apple_video_update_80(mii_t *mii)
{
    uint32_t sw = mii->sw_state;
    if (!hires_output || !SWW_GETSTATE(sw, SW80COL) ||
        (!SWW_GETSTATE(sw, SWTEXT) && !SWW_GETSTATE(sw, SWMIXED)) ||
        !mii->video.rom || !mii->video.rom->rom) {
        text_mode = 0;
        return;
    }
    const uint8_t *rom = mii->video.rom->rom;
    if (mii->video.rom->len > 4096 && mii->video.rom_bank)
        rom += 4096;
    if (rom != cached_rom) {
        cached_rom = rom;
        text_cache_valid = false;
    }
    bool page2 = SWW_GETSTATE(sw, SW80STORE) ? false : SWW_GETSTATE(sw, SWPAGE2);
    bool alt = SWW_GETSTATE(sw, SWALTCHARSET);
    int flash = (mii->video.frame_count & 0x10) ? -0x40 : 0x40;
    uint16_t base = 0x400 + 0x400 * page2;
    for (unsigned row = 0; row < 24; row++) {
        uint8_t main_row[40], aux_row[40];
        uint16_t addr = base + (row & 7) * 0x80 + (row / 8) * 0x28;
        mii_bank_read(&mii->bank[MII_BANK_MAIN], addr, main_row, 40);
        mii_bank_read(&mii->bank[MII_BANK_AUX_BASE], addr, aux_row, 40);
        for (unsigned col = 0; col < 80; col++) {
            uint8_t c = (col & 1) ? main_row[col >> 1] : aux_row[col >> 1];
            if (!alt && c >= 0x40 && c <= 0x7f)
                c = (uint8_t)(c + flash);
            if (text_cache_valid && text_chars[row][col] == c)
                continue;
            text_chars[row][col] = c;
            for (unsigned y = 0; y < 8; y++) {
                uint8_t bits = rom[c * 8 + y];
                uint8_t *pixels = &text_pixels[row * 8 + y][40 + col * 7];
                for (unsigned bit = 0; bit < 7; bit++)
                    pixels[bit] = (bits & (1u << bit)) ? 0 : 15;
            }
        }
    }
    text_cache_valid = true;
    __dmb();
    text_mode = SWW_GETSTATE(sw, SWTEXT) ? 1 : 2;
}

static void core1_main(void)
{
    frank_video_run(apple_video_idle);
}

uint8_t *graphics_get_buffer(void) { return framebuffer[front_buffer]; }
uint32_t get_frame_count(void) { return frank_video_frame_count(); }
void graphics_set_res(int w, int h) { (void)w; (void)h; }
void graphics_init(g_out out)
{
    (void)out;
    memset(framebuffer, 0, sizeof(framebuffer));
    frank_video_init();
    hires_output = frank_video_set_mode(640, 480);
    if (hires_output && !strcmp(frank_video_backend(), "pio"))
        ui_base = 0;
    build_ui_pairs();
    frank_video_set_row_callback(apple_row);
    frank_video_set_vsync_callback(apple_vsync);
}
void graphics_set_palette(uint8_t i, uint32_t color)
{
    palette[3 * i] = color >> 16;
    palette[3 * i + 1] = color >> 8;
    palette[3 * i + 2] = color;
}
void apple_video_commit_palette(void)
{
    if (ui_base == 16)
        for (int i = 0; i < 16; i++)
            graphics_set_palette((uint8_t)(16 + i), ui_palette_rgb[i]);
    frank_video_set_palette(palette, 3);
}
void graphics_restore_sync_colors(void)
{
    apple_video_commit_palette();
    frank_launch_core1(core1_main);
}
void startVIDEO(uint8_t vol) { (void)vol; }
