#include "apple_io.h"
#include "frank/platform.h"
#include "frank/video.h"
#include "pico.h"
#include "pico/time.h"
#include "hardware/sync.h"
#include "mii.h"
#include "mii_bank.h"
#include "mii_sw.h"
#include "apple_mem.h"

#include <string.h>

/* The two frames and the 80-column text. While the F11/F12 menus are shown
 * their 640x480 screen lies in this very memory (apple_mem.c): the emulator
 * is paused then, and its frames wait in PSRAM. */
static struct {
    uint8_t framebuffer[2][320 * 240 / 2];
    uint8_t text_pixels[192][640 / 2];
} frames __attribute__((aligned(4)));
#define framebuffer (frames.framebuffer)
#define text_pixels (frames.text_pixels)
static volatile unsigned front_buffer;
static volatile int pending_buffer = -1;
static uint8_t scanline[640] __attribute__((aligned(4)));
static uint8_t palette[16 * 3];
static volatile bool video_blank;
static volatile uint32_t vsyncs;

/* a 4bpp frame-buffer byte as its two pixels, and doubled as four */
static uint16_t pixel_pairs[256];
static uint32_t pixel_quads[256];
static const uint8_t *scanline_src;  /* the frame row now in scanline */

/* The menus' picture: rows of apple_mem.c; an output without 640x480 shows
 * them halved, each pixel the brightest of its 2x2 */
#define UI_W 640
#define UI_H 480
static volatile bool ui_on;
static uint8_t ui_lum[256];
static uint8_t half_row[2][UI_W / 2] __attribute__((aligned(4)));

/* The CRT look, where an Apple row is two output lines. The Apple uses 16 of
 * the 256 palette entries, so the rest are the same colours as the tube
 * shows them: bits 4..5 the column's stripe (red, green or blue), bit 6 the
 * dark line between two rows. A row is drawn with those bits set, a word at
 * a time: three words are the stripes' period. */
#define CRT_DARK 0x40
static volatile int crt_mode;        /* 0 off, 1 lines, 2 lines and stripes */
static int crt_strength = 5;
static uint32_t crt_bits[2][3];      /* [the second line][word % 3] */

static void build_pixels(void)
{
    for (int i = 0; i < 256; i++) {
        uint32_t lo = (uint32_t)(i & 15), hi = (uint32_t)(i >> 4);
        pixel_pairs[i] = (uint16_t)(lo | hi << 8);
        pixel_quads[i] = lo | lo << 8 | hi << 16 | hi << 24;
    }
}
static uint8_t text_chars[24][80];
static const uint8_t *cached_rom;
static bool text_cache_valid;
static volatile unsigned text_mode;
static bool hires_output;
/* PIO HDMI: its 640x480 of 256 colours costs core 1 a third of a frame at
 * 252 MHz, so the plain picture is shown in frank-sdk's pairs mode instead
 * (320 bytes a line, a byte two pixels); the menus and the CRT look, which
 * need more than the Apple's 16 colours, in the full one. */
static bool has_pairs;
static volatile bool pairs_on;
volatile int lock_y = -1;

extern void apple_video_idle(void);
static void black(void);
static void take_mode(void);

static const uint8_t *__not_in_flash_func(ui_row)(uint32_t row)
{
    if (hires_output)
        return row < UI_H ? apple_mem_row((int)row) : NULL;
    if (row >= UI_H / 2)
        return NULL;
    const uint8_t *a = apple_mem_row(2 * (int)row), *b = apple_mem_row(2 * (int)row + 1);
    uint8_t *d = half_row[row & 1];
    for (int x = 0; x < UI_W / 2; x++, a += 2, b += 2) {
        uint8_t p = a[0], q = a[1], r = b[0], t = b[1];
        if (ui_lum[q] > ui_lum[p]) p = q;
        if (ui_lum[t] > ui_lum[r]) r = t;
        d[x] = ui_lum[r] > ui_lum[p] ? r : p;
    }
    return d;
}

/* 4bpp words as a byte a pixel, into scanline */
static inline __attribute__((always_inline)) void expand(const uint8_t *src, unsigned words)
{
    const uint32_t *s = (const uint32_t *)src;
    uint32_t *dst = (uint32_t *)scanline;
    for (unsigned x = 0; x < words; x++) {
        uint32_t p = s[x];
        dst[0] = pixel_pairs[p & 0xff] | (uint32_t)pixel_pairs[(p >> 8) & 0xff] << 16;
        dst[1] = pixel_pairs[(p >> 16) & 0xff] | (uint32_t)pixel_pairs[p >> 24] << 16;
        dst += 2;
    }
}

/* An Apple row (4bpp, doubled) or a row of 80-column text as one of its two
 * lines on the tube */
static const uint8_t *__not_in_flash_func(crt_row)(const uint8_t *src, bool text, unsigned second)
{
    uint32_t a = crt_bits[second][0], b = crt_bits[second][1], c = crt_bits[second][2];
    const uint32_t *s = (const uint32_t *)src;
    uint32_t *dst = (uint32_t *)scanline;
    for (unsigned x = 0; x < 40; x++) {
        if (text) {
            uint32_t p = s[0], q = s[1];
            dst[0] = (pixel_pairs[p & 0xff] | (uint32_t)pixel_pairs[(p >> 8) & 0xff] << 16) | a;
            dst[1] = (pixel_pairs[(p >> 16) & 0xff] | (uint32_t)pixel_pairs[p >> 24] << 16) | b;
            dst[2] = (pixel_pairs[q & 0xff] | (uint32_t)pixel_pairs[(q >> 8) & 0xff] << 16) | c;
            dst[3] = (pixel_pairs[(q >> 16) & 0xff] | (uint32_t)pixel_pairs[q >> 24] << 16) | a;
            s += 2;
        } else {
            uint32_t p = *s++;
            dst[0] = pixel_quads[p & 0xff] | a;
            dst[1] = pixel_quads[(p >> 8) & 0xff] | b;
            dst[2] = pixel_quads[(p >> 16) & 0xff] | c;
            dst[3] = pixel_quads[p >> 24] | a;
        }
        uint32_t t = a;
        a = b;
        b = c;
        c = t;
        dst += 4;
    }
    scanline_src = NULL;
    return scanline;
}

static const uint8_t *__not_in_flash_func(apple_row)(uint32_t row)
{
    if (video_blank)
        return NULL;
    if (ui_on)
        return ui_row(row);
    unsigned y = hires_output ? row >> 1 : row;
    unsigned mode = text_mode;
    if (hires_output && mode && y >= 24 && y < 216 &&
        (mode == 1 || y >= 184)) {
        const uint8_t *text = text_pixels[y - 24];
        if (pairs_on)
            return text;   /* two pixels a byte already */
        if (crt_mode)
            return crt_row(text, true, row & 1);
        if (text == scanline_src)
            return scanline;
        expand(text, 80);
        scanline_src = text;
        return scanline;
    }
    const uint8_t *src = framebuffer[front_buffer] + y * 160;
    if (crt_mode && hires_output)
        return crt_row(src, false, row & 1);
    /* each Apple row is two 640x480 lines: the second one reuses the first */
    if (src == scanline_src)
        return scanline;
    const uint32_t *s = (const uint32_t *)src;
    uint32_t *dst = (uint32_t *)scanline;
    if (pairs_on) {
        for (unsigned x = 0; x < 40; x++) {
            uint32_t p = s[x];
            uint32_t a = pixel_pairs[p & 0xff] | (uint32_t)pixel_pairs[(p >> 8) & 0xff] << 16;
            uint32_t b = pixel_pairs[(p >> 16) & 0xff] | (uint32_t)pixel_pairs[p >> 24] << 16;
            dst[0] = a | a << 4;
            dst[1] = b | b << 4;
            dst += 2;
        }
    } else if (hires_output) {
        for (unsigned x = 0; x < 40; x++) {
            uint32_t p = s[x];
            dst[0] = pixel_quads[p & 0xff];
            dst[1] = pixel_quads[(p >> 8) & 0xff];
            dst[2] = pixel_quads[(p >> 16) & 0xff];
            dst[3] = pixel_quads[p >> 24];
            dst += 4;
        }
    } else {
        expand(src, 40);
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
    vsyncs++;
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
                uint8_t *line = text_pixels[row * 8 + y];
                for (unsigned bit = 0, x = 40 + col * 7; bit < 7; bit++, x++) {
                    uint8_t half = (x & 1) ? 0xf0 : 0x0f;
                    if (bits & (1u << bit)) line[x >> 1] &= (uint8_t)~half;
                    else line[x >> 1] |= half;
                }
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
#if FRANK_VIDEO_PAIRS
    has_pairs = hires_output && !strcmp(frank_video_backend(), "pio");
    take_mode();
#endif
    build_pixels();
    frank_video_set_row_callback(apple_row);
    frank_video_set_vsync_callback(apple_vsync);
}
void graphics_set_palette(uint8_t i, uint32_t color)
{
    if (i >= 16) return;
    palette[3 * i] = color >> 16;
    palette[3 * i + 1] = color >> 8;
    palette[3 * i + 2] = color;
}

/* The Apple's 16 colours, and what the tube makes of them: `strength` darkens
 * the line between two rows and lifts the row itself, a stripe keeps its own
 * colour and most of the other two (frank-sdk's CRT look) */
void apple_video_commit_palette(void)
{
    static uint8_t shown[256 * 3] FRANK_PSRAM_BSS;   /* frank-sdk copies it */
    const int lift = 256 + crt_strength * 5, dark = 256 - crt_strength * 18;
    for (int i = 0; i < 256; i++) {
        const uint8_t *rgb = palette + (i & 15) * 3;
        const int stripe = i >> 4 & 3;
        for (int c = 0; c < 3; c++) {
            int v = rgb[c];
            if (crt_mode) {
                v = v * (i & CRT_DARK ? dark : lift) >> 8;
                if (crt_mode == 2 && stripe < 3 && stripe != c) v = v * 180 >> 8;
                if (v > 255) v = 255;
            }
            shown[i * 3 + c] = (uint8_t)v;
        }
    }
    if (!ui_on) frank_video_set_palette(shown, 3);
#if FRANK_VIDEO_PAIRS
    if (has_pairs) {
        static uint8_t a[256 * 3] FRANK_PSRAM_BSS, b[256 * 3] FRANK_PSRAM_BSS;
        for (int i = 0; i < 256; i++) {
            memcpy(a + i * 3, palette + (i & 15) * 3, 3);
            memcpy(b + i * 3, palette + (i >> 4) * 3, 3);
        }
        frank_video_set_pairs(a, b, 3);
    }
#endif
}

bool apple_video_crt_available(void) { return hires_output; }

void apple_video_set_crt(int mode, int strength)
{
    if (!hires_output) mode = 0;
    for (unsigned line = 0; line < 2; line++)
        for (unsigned w = 0; w < 3; w++) {
            uint32_t bits = 0;
            for (unsigned b = 0; b < 4; b++) {
                uint32_t v = (mode == 2 ? (w + b) % 3 << 4 : 0) | (line ? CRT_DARK : 0);
                bits |= v << (8 * b);
            }
            crt_bits[line][w] = bits;
        }
    crt_strength = strength;
    const bool turned = !crt_mode != !mode && has_pairs;   /* PIO: another mode */
    if (turned) black();
    __dmb();
    crt_mode = mode;
    if (turned) {
        take_mode();
        apple_video_resume();
    } else {
        apple_video_commit_palette();
    }
}

/* ---- the menus ---- */

uint8_t *apple_video_memory(size_t *n)
{
    *n = sizeof(frames);
    return (uint8_t *)&frames;
}

void apple_video_wait_vsync(void)
{
    const uint32_t f = vsyncs;
    const absolute_time_t until = make_timeout_time_ms(40);
    while (vsyncs == f && !time_reached(until))
        tight_loop_contents();
}

/* The mode the picture needs now; the caller has the output black */
static void take_mode(void)
{
    const bool on = has_pairs && !ui_on && !crt_mode;
    if (on == pairs_on)
        return;
    if (frank_video_set_mode(on ? 320 : 640, 480))
        pairs_on = on;
}

static void black(void)
{
    static const uint8_t none[256 * 3];
    video_blank = true;
    __dmb();
    apple_video_wait_vsync();
    frank_video_set_palette(none, 3);
}

/* The output black: the frames' memory may change hands */
void apple_video_menus_begin(void)
{
    black();
}

/* The menus' rows on the screen (in apple_mem.c's), still black until their
 * palette comes */
void apple_video_menus_show(void)
{
    ui_on = true;
    take_mode();
    __dmb();
    video_blank = false;
    apple_video_wait_vsync();
}

/* Black again, the menus' rows no longer read */
void apple_video_menus_end(void)
{
    black();
    ui_on = false;
    take_mode();
    __dmb();
    apple_video_wait_vsync();
}

/* The Apple's picture, its memory back */
void apple_video_resume(void)
{
    apple_video_commit_palette();
    apple_video_wait_vsync();
    __dmb();
    video_blank = false;
}

void apple_video_set_menus_rgb(const uint8_t *pal)
{
    for (int i = 0; i < 256; i++) {
        const uint8_t *c = pal + i * 3;
        ui_lum[i] = (uint8_t)((c[0] * 77 + c[1] * 150 + c[2] * 29) >> 8);
    }
    if (ui_on) frank_video_set_palette(pal, 3);
}

/* The paused picture as 320x240 bytes, from wherever its memory is: the
 * 80-column text halved */
const uint8_t *apple_video_shot(void)
{
    static uint8_t shot[320 * 240] FRANK_PSRAM_BSS;
    const uint8_t *fb = apple_mem_aside(framebuffer[front_buffer]);
    const uint8_t *text = apple_mem_aside(text_pixels);
    for (unsigned y = 0; y < 240; y++) {
        uint8_t *d = shot + y * 320;
        if (hires_output && text_mode && y >= 24 && y < 216 && (text_mode == 1 || y >= 184)) {
            const uint8_t *t = text + (y - 24) * 320;
            for (unsigned x = 0; x < 320; x++) d[x] = (t[x] | t[x] >> 4) & 15;
        } else {
            const uint8_t *s = fb + y * 160;
            for (unsigned x = 0; x < 160; x++) {
                d[2 * x] = s[x] & 15;
                d[2 * x + 1] = s[x] >> 4;
            }
        }
    }
    return shot;
}

/* its colours, 256 for ingame.h */
const uint8_t (*apple_video_rgb(void))[3]
{
    static uint8_t rgb[256][3] FRANK_PSRAM_BSS;
    for (int i = 0; i < 256; i++) memcpy(rgb[i], palette + (i & 15) * 3, 3);
    return (const uint8_t (*)[3])rgb;
}

void graphics_restore_sync_colors(void)
{
    apple_video_commit_palette();
    frank_launch_core1(core1_main);
}
void startVIDEO(uint8_t vol) { (void)vol; }
