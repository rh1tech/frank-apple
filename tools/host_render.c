/*
 * frank-apple — the menu screens rendered on the desktop, through the same
 * drawing code as the firmware, to PPM files (tools/host_render.sh makes
 * PNGs of them). The browser's files come from $SD (a copy of the card).
 *
 *   SD=/path/to/card host_render OUT_DIR
 *
 * FN_PIO=1 shows the colours of the PIO output (the DC-balanced levels);
 * CVBS=1 composite's text; KBD=1 the keyboard's hints.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "ff.h"
#include "ui/browser.h"
#include "ui/ingame.h"
#include "ui/settings_ui.h"
#include "ui/ui_core.h"
#include "ui/welcome.h"
#include "need_roms.h"
#include "pixfont.h"

/* ---- FatFs on stdio ---- */

static void sd_path(char *out, size_t n, const char *p) {
    const char *root = getenv("SD") ? getenv("SD") : ".";
    snprintf(out, n, "%s/%s", root, p);
}
FRESULT f_open(FIL *f, const char *path, int mode) {
    (void)mode;
    char p[512];
    sd_path(p, sizeof p, path);
    f->fp = fopen(p, "rb");
    return f->fp ? FR_OK : FR_NO_FILE;
}
FRESULT f_read(FIL *f, void *buf, UINT n, UINT *got) {
    *got = (UINT)fread(buf, 1, n, f->fp);
    return FR_OK;
}
FRESULT f_lseek(FIL *f, FSIZE_t pos) { return fseek(f->fp, (long)pos, SEEK_SET) ? FR_NO_FILE : FR_OK; }
FSIZE_t f_size(FIL *f) {
    const long at = ftell(f->fp);
    fseek(f->fp, 0, SEEK_END);
    const long n = ftell(f->fp);
    fseek(f->fp, at, SEEK_SET);
    return (FSIZE_t)n;
}
FRESULT f_close(FIL *f) {
    fclose(f->fp);
    return FR_OK;
}
FRESULT f_stat(const char *path, FILINFO *fi) {
    char p[512];
    sd_path(p, sizeof p, path);
    struct stat st;
    if (stat(p, &st)) return FR_NO_FILE;
    if (fi) fi->fsize = (FSIZE_t)st.st_size;
    return FR_OK;
}
FRESULT f_unlink(const char *path) {
    (void)path;
    return FR_OK;
}
FRESULT f_opendir(FFDIR *d, const char *path) {
    sd_path(d->path, sizeof d->path, path);
    d->d = opendir(d->path);
    return d->d ? FR_OK : FR_NO_FILE;
}
FRESULT f_readdir(FFDIR *d, FILINFO *fi) {
    struct dirent *e = readdir(d->d);
    if (!e) {
        fi->fname[0] = 0;
        return FR_OK;
    }
    snprintf(fi->fname, sizeof fi->fname, "%s", e->d_name);
    char p[1024];
    snprintf(p, sizeof p, "%s/%s", d->path, e->d_name);
    struct stat st;
    stat(p, &st);
    fi->fsize = (FSIZE_t)st.st_size;
    fi->fattrib = S_ISDIR(st.st_mode) ? AM_DIR : 0;
    return FR_OK;
}
FRESULT f_closedir(FFDIR *d) {
    closedir(d->d);
    return FR_OK;
}

/* ---- ui_hal on the desktop ---- */

static uint8_t fb[UI_SCREEN_W * UI_SCREEN_H];
static uint32_t pal_shown[256];
static uint32_t ms;
static int pio;
static const char *out_dir;

typedef struct {
    int frame;
    uint32_t buttons;   /* held from this frame on */
    const char *dump;   /* or the screen saved as this */
} step_t;
static const step_t *script;
static int frame;
static uint32_t held_now;

static void write_ppm(const char *name) {
    char p[512];
    snprintf(p, sizeof p, "%s/%s%s.ppm", out_dir, name, pio ? "_pio" : "");
    FILE *f = fopen(p, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", UI_SCREEN_W, UI_SCREEN_H);
    for (int i = 0; i < UI_SCREEN_W * UI_SCREEN_H; i++) {
        const uint32_t c = ui_hal_quantize(pal_shown[fb[i]]);
        fputc((int)(c >> 16 & 255), f), fputc((int)(c >> 8 & 255), f), fputc((int)(c & 255), f);
    }
    fclose(f);
    printf("%s\n", p);
}

uint8_t *ui_hal_row(int y) { return fb + y * UI_SCREEN_W; }
void ui_hal_wait_vblank(void) {
    ms += 16;
    frame++;
    for (const step_t *st = script; st && st->frame >= 0; st++) {
        if (st->frame != frame) continue;
        if (st->dump) write_ppm(st->dump);
        else held_now = st->buttons;
    }
}
void ui_hal_palette(const uint32_t *rgb) { memcpy(pal_shown, rgb, sizeof pal_shown); }
void *ui_hal_alloc(size_t n) { return calloc(1, n); }
uint32_t ui_hal_ms(void) { return ms; }
uint32_t ui_hal_buttons(void) { return held_now; }
bool ui_hal_kbd_hints(void) { return getenv("KBD") != NULL; }
bool ui_hal_shadow(void) { return !getenv("NOSHADOW"); }
bool ui_hal_text_crisp(void) { return getenv("CVBS") != NULL; }
int ui_hal_char(void) { return 0; }
int ui_hal_key_pressed(void) { return 0; }
void ui_hal_reset_keys(void) {}
uint32_t ui_hal_quantize(uint32_t c) {
    uint32_t out = 0;
    for (int sh = 0; sh <= 16; sh += 8) {
        int v = (c >> sh) & 255;
        v = pio ? ui_balanced_level(v) : (v >> 3) * 255 / 31;
        out |= (uint32_t)v << sh;
    }
    return out;
}

static void run(const step_t *s) {
    script = s;
    frame = 0;
    held_now = 0;
}

/* ---- a settings page to look at (the firmware's are src/apple_menu.c's) ---- */

static int v_vol = 9, v_crt = 1, v_wp = 1;
static const char *const crt_opts[] = {"Off", "Scanlines", "Aperture grille"};
static const char *txt_in(void) { return "Prince of Persia.dsk"; }
static const char *txt_empty(void) { return "Empty"; }
static void nothing(void) {}
static const si_item_t media[] = {
    {"Drive 1", SI_INFO, .text = txt_in, .help = "The disk in the first drive."},
    {"Eject drive 1", SI_ACTION, .run = nothing, .help = "Written back to the card first."},
    {"Drive 2", SI_INFO, .text = txt_empty, .help = "The disk in the second drive."},
    {"Write-protect disks", SI_BOOL, .var = &v_wp, .help = "Disks go in write-protected."},
};
static const si_item_t picture[] = {
    {"CRT effect", SI_RADIO, 0, 2, crt_opts, .var = &v_crt, .help = "A tube's look on the Apple's picture."}};
static const si_item_t sound[] = {{"Volume", SI_INT, 0, 16, .var = &v_vol, .help = "The speaker's and the cards' level."}};
static const si_cat_t cats[] = {
    {"Disks", media, 4, NULL}, {"Picture", picture, 1, NULL}, {"Sound", sound, 1, NULL}, {"System", sound, 1, NULL},
};

/* a BASIC screen for the paused Apple */
static const uint8_t *video_rom;
static void basic_shot(uint8_t *shot, uint8_t (*rgb)[3]) {
    static const char *const text[] = {"               APPLE //E", "", "", "PRODOS BASIC 1.5", "COPYRIGHT APPLE  1983-92", "",
                                       "]PRINT \"HELLO\"", "HELLO", "", "]"};
    memset(rgb, 0, 256 * 3);
    rgb[15][0] = rgb[15][1] = rgb[15][2] = 0xFF;
    memset(shot, 0, SHOT_W * SHOT_H);
    for (unsigned r = 0; r < sizeof text / sizeof text[0]; r++)
        for (int c = 0; text[r][c]; c++)
            for (int j = 0; j < 8; j++)
                for (int i = 0; i < 7; i++)
                    if (!(video_rom[((uint8_t)text[r][c] | 0x80) * 8 + j] >> i & 1))
                        shot[(24 + r * 8 + j) * SHOT_W + 20 + c * 7 + i] = 15;
}

static const char *notice(void) { return getenv("NOTICE"); }
static bool busy(const char *dir, const char *name) {
    (void)dir;
    return getenv("BUSY") && !strcmp(name, "DOS33.dsk");
}

/* a ROM out of the card's copy ($SD): the firmware carries none */
static const uint8_t *card_rom(const char *path, size_t size) {
    char p[512];
    snprintf(p, sizeof p, "%s%s", getenv("SD") ? getenv("SD") : ".", path);
    FILE *f = fopen(p, "rb");
    uint8_t *rom = calloc(1, size);
    if (!f || fread(rom, 1, size, f) != size) {
        fprintf(stderr, "%s is needed\n", p);
        exit(1);
    }
    fclose(f);
    return rom;
}

int main(int argc, char **argv) {
    out_dir = argc > 1 ? argv[1] : ".";
    pio = getenv("FN_PIO") != NULL;
    ui_init();
    video_rom = card_rom("/apple/roms/video.rom", 4096);
    pix_set_rom(video_rom);

    static const step_t s_need[] = {{2, 0, "need_roms"}, {-1, 0, NULL}};
    run(s_need);
    static const char *const files[] = {"apple2e.rom - the enhanced //e, 16 KB (342-0304 + 342-0303)", "video.rom - its characters, 4 KB (342-0265)", "disk2.rom - the Disk II card, 256 bytes (341-0027)", NULL};
    need_roms_draw("Apple //e", "/apple/roms", files);
    ui_hal_wait_vblank();   /* the frame that is saved: after the one that presents it */
    static const step_t s_welcome[] = {{40, 0, "welcome"}, {110, 0, "welcome_2"}, {160, 0, "welcome_3"},
                                       {260, 0, "welcome_4"}, {330, 0, "welcome_5"}, {400, 0, "welcome_6"}, {405, UI_BTN_A, NULL}, {-1, 0, NULL}};
    run(s_welcome);
    const welcome_ctx_t wc = {.board = "M2", .version = "2.07", .clocks = "252 / 126 / 126 MHz", .machine = "APPLE //E ENHANCED 128K",
                              .notice = notice};
    welcome_run(&wc);

    char dir[128] = "/apple";
    browser_pick_t pick;
    const browser_ctx_t bc = {.board = "M2", .version = "2.07", .dir = dir, .dir_size = sizeof dir,
                              .in = {[BV_DRIVE_1] = "DOS33.dsk"}, .protect = &v_wp, .busy = busy};
#define N 8
    static char names[N][24];
    static step_t s_browser[N * 5 + 16];
    int n = 0;
    s_browser[n++] = (step_t){2, UI_BTN_LEFT, NULL};
    s_browser[n++] = (step_t){4, 0, NULL};
    for (int i = 0; i < N; i++) {
        const int t = 60 + i * 60;
        snprintf(names[i], sizeof names[i], "browser_%02d", i);
        s_browser[n++] = (step_t){t, 0, names[i]};
        s_browser[n++] = (step_t){t + 2, UI_BTN_DOWN, NULL};
        s_browser[n++] = (step_t){t + 4, 0, NULL};
    }
    s_browser[n++] = (step_t){60 + N * 60, UI_BTN_X, NULL};
    s_browser[n++] = (step_t){62 + N * 60, 0, NULL};
    s_browser[n++] = (step_t){70 + N * 60, 0, "browser_where"};
    s_browser[n++] = (step_t){71 + N * 60, UI_BTN_UP, NULL};
    s_browser[n++] = (step_t){73 + N * 60, 0, NULL};
    s_browser[n++] = (step_t){75 + N * 60, UI_BTN_A, NULL};
    s_browser[n++] = (step_t){77 + N * 60, 0, NULL};
    s_browser[n++] = (step_t){79 + N * 60, 0, "browser_delete"};
    s_browser[n++] = (step_t){81 + N * 60, UI_BTN_B, NULL};
    s_browser[n++] = (step_t){83 + N * 60, 0, NULL};
    s_browser[n++] = (step_t){85 + N * 60, 0, "browser_after"};
    s_browser[n++] = (step_t){87 + N * 60, UI_BTN_FILES, NULL};
    s_browser[n++] = (step_t){89 + N * 60, 0, NULL};
    s_browser[n++] = (step_t){95 + N * 60, UI_BTN_FILES, NULL};
    s_browser[n++] = (step_t){-1, 0, NULL};
    run(s_browser);
    browser_run(&bc, &pick);

    static const step_t s_settings[] = {
        {30, UI_BTN_A, NULL}, {32, 0, NULL}, {34, UI_BTN_DOWN, NULL}, {36, 0, NULL}, {60, 0, "settings"},
        {62, UI_BTN_B, NULL}, {64, 0, NULL}, {66, UI_BTN_B, NULL}, {68, 0, NULL}, {-1, 0, NULL}};
    run(s_settings);
    static const settings_ui_ctx_t sc = {.board = "M2", .version = "2.07", .cats = cats, .ncats = 4};
    settings_ui_run(&sc);

    static uint8_t shot[SHOT_W * SHOT_H];
    static uint8_t rgb[256][3];
    basic_shot(shot, rgb);
    static const step_t s_ingame[] = {{30, 0, "ingame"}, {32, UI_BTN_DOWN, NULL}, {34, 0, NULL}, {36, UI_BTN_DOWN, NULL},
                                      {38, 0, NULL}, {50, 0, "ingame_2"}, {52, UI_BTN_B, NULL}, {-1, 0, NULL}};
    run(s_ingame);
    const ingame_ctx_t ic = {.shot = shot, .border = 0, .rgb = (const uint8_t (*)[3])rgb, .title = "Prince of Persia (side A).dsk"};
    ingame_menu(&ic);
    return 0;
}
