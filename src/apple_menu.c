/*
 * apple_menu.c - the 640x480 menus in the emulator's flow (apple_menu.h),
 * and the settings they show
 *
 * While the menus are shown their screen is the emulator's SRAM
 * (apple_mem.c): nothing of the emulator may run. So the settings are
 * changed in a copy (V), and an eject, a disk chosen, a reset are written
 * down and done after the emulator is back. When one of them fails the menu
 * comes up again and says so.
 *
 * SPDX-License-Identifier: MIT
 */
#include "apple_menu.h"

#include <stdio.h>
#include <string.h>

#include "apple_io.h"
#include "apple_mem.h"
#include "apple_roms.h"
#include "apple_settings.h"
#include "disk_loader.h"
#include "ff.h"
#include "frank/audio.h"
#include "frank/input.h"
#include "frank/platform.h"
#include "hardware/clocks.h"
#include "hardware/structs/qmi.h"
#include "pico/time.h"
#include "mii.h"
#include "mii_audio_i2s.h"
#include "mii_bank.h"
#include "mii_sw.h"
#include "version.h"

#include "browser.h"
#include "browser_view.h"
#include "ingame.h"
#include "need_roms.h"
#include "settings_ui.h"
#include "ui_core.h"
#include "ui_hal.h"
#include "welcome.h"

#define BOARD APPLE_BOARD_ID
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define DRIVES 2
#define HID_DELETE 0x4c
#define HID_KP_DELETE 0x63

_Static_assert((int)BV_DRIVE_1 == 0 && (int)BV_DRIVE_2 == 1 && (int)BV_PLACES == DRIVES, "the browser's places");

extern char selected_dir[128];   /* disk_loader.c: the folder the browser is in */
extern void clear_held_key(void);

static mii_t *apple;
static bool is_open;
static int protect = 1;          /* disks go in write-protected until told otherwise */

/* ---- the settings while the menus are shown ---- */

static apple_settings_t V;
static int V_mhz;
static struct {
    bool eject[DRIVES];
} todo;

/* ---- texts ---- */

static const char *clocks_text(void)
{
    static char buf[48];
    const unsigned sys = (unsigned)settings_running_mhz();
    const unsigned m1 = (qmi_hw->m[1].timing & QMI_M1_TIMING_CLKDIV_BITS) >> QMI_M1_TIMING_CLKDIV_LSB;
    const unsigned m0 = (qmi_hw->m[0].timing & QMI_M0_TIMING_CLKDIV_BITS) >> QMI_M0_TIMING_CLKDIV_LSB;
    snprintf(buf, sizeof(buf), "%u / %u / %u MHz", sys, m1 ? sys / m1 : 0, m0 ? sys / m0 : 0);
    return buf;
}

static const char *version_text(void)
{
    static char buf[48];
    snprintf(buf, sizeof(buf), "v%s  \xC2\xB7  %s", APPLE_VERSION, BOARD);
    return buf;
}

/* the disk in a drive, or NULL */
static const char *in_drive(int d) { return g_loaded_disks[d].loaded ? g_loaded_disks[d].filename : NULL; }

static const char *drive_text(int d)
{
    static char buf[DRIVES][MAX_FILENAME_LEN + 24];
    if (!in_drive(d)) return "empty";
    if (todo.eject[d]) return "comes out";
    snprintf(buf[d], sizeof(buf[d]), "%s%s", in_drive(d), g_loaded_disks[d].write_back ? "" : " (protected)");
    return buf[d];
}

/* ---- the items ---- */

static const char *drive_1_text(void) { return drive_text(0); }
static const char *drive_2_text(void) { return drive_text(1); }
static bool drive_1_in(void) { return in_drive(0) && !todo.eject[0]; }
static bool drive_2_in(void) { return in_drive(1) && !todo.eject[1]; }
static void eject_1(void) { todo.eject[0] = true; }
static void eject_2(void) { todo.eject[1] = true; }

static const char *const audio_opts[] = {"Auto", "I2S DAC", "PWM", "HDMI"};
static bool audio_ok(int v) { return settings_output_available(v); }

static const int cpu_mhz[] = {252, 378, 504};
static const char *const cpu_opts[] = {"252 MHz", "378 MHz", "504 MHz"};
static bool cpu_ok(int v) { return settings_clock_fits(cpu_mhz[v]); }
static bool cpu_offered(void) { return cpu_ok(0) + cpu_ok(1) + cpu_ok(2) > 1; }
static int get_cpu(void) { return V_mhz >= 500 ? 2 : V_mhz >= 378 ? 1 : 0; }
static void set_cpu(int v) { V_mhz = cpu_mhz[v]; }

static const char *const crt_opts[] = {"Off", "Scanlines", "Aperture grille"};
static bool crt_on(void) { return apple_video_crt_available() && V.crt; }

static const si_item_t disks[] = {
    {"Drive 1", SI_INFO, .text = drive_1_text, .help = "The disk the Apple starts from. F11 chooses one."},
    {"Drive 2", SI_INFO, .text = drive_2_text, .help = "The second disk. F11 chooses one; X or Insert asks where."},
    {"Take out drive 1", SI_ACTION, .visible = drive_1_in, .run = eject_1, .help = "What was written to it is saved."},
    {"Take out drive 2", SI_ACTION, .visible = drive_2_in, .run = eject_2, .help = "What was written to it is saved."},
    {"Write-protect", SI_BOOL, .var = &protect,
     .help = "The next disk goes in write-protected. Off: what the Apple writes is kept in the disk's .bdsk file."},
};

static const si_item_t picture[] = {
    {"CRT effect", SI_RADIO, 0, 2, crt_opts, apple_video_crt_available, .var = &V.crt,
     .help = "A tube's look on the Apple's picture: dark lines between its lines, and with the grille its red, green "
             "and blue stripes."},
    {"Scanlines", SI_INT, 0, 10, .visible = crt_on, .var = &V.crt_strength,
     .help = "How dark the lines between the picture's lines are."},
};

static const si_item_t sound[] = {
    {"Output", SI_RADIO, 0, COUNT(audio_opts) - 1, audio_opts, NULL, audio_ok, .var = &V.output,
     .help = "HDMI: in the cable; the others: on the board, the picture plain DVI. DEL held at power-on: on the board."},
    {"Volume", SI_INT, 0, 16, .var = &V.volume, .help = "The speaker's loudness."},
};

static const si_item_t system_items[] = {
    {"CPU clock", SI_RADIO, 0, 2, cpu_opts, cpu_offered, cpu_ok, .get = get_cpu, .set = set_cpu,
     .help = "The board restarts at it on leaving. If it fails to start, the build's comes back."},
    {"Welcome screen", SI_BOOL, .var = &V.welcome, .help = "The turning Apple when the board starts."},
    {"Clocks now", SI_INFO, .text = clocks_text, .help = "CPU, PSRAM and flash, as they run."},
    {"Version", SI_INFO, .text = version_text, .help = "FRANK Apple: the Apple //e for the FRANK boards. rh1.tech"},
};

static const si_cat_t cats[] = {
    {"Disks", disks, COUNT(disks), NULL},
    {"Picture", picture, COUNT(picture), apple_video_crt_available},
    {"Sound", sound, COUNT(sound), NULL},
    {"System", system_items, COUNT(system_items), NULL},
};

static void run_settings(void)
{
    static const settings_ui_ctx_t ctx = {.board = BOARD, .version = APPLE_VERSION, .cats = cats, .ncats = COUNT(cats)};
    settings_ui_run(&ctx);
}

/* ---- the screen ---- */

void apple_menu_init(struct mii_t *mii)
{
    apple = mii;
    apple_mem_init();
    ui_init();
}

bool apple_menu_is_open(void) { return is_open; }

static bool screen_on(void)
{
    apple_input_set_ui_mode(true);
    ui_hal_reset_keys();
    apple_video_menus_begin();
    if (!apple_mem_out()) {
        apple_video_resume();
        apple_input_set_ui_mode(false);
        return false;
    }
    apple_video_menus_show();
    return is_open = true;
}

static void screen_off(void)
{
    apple_video_menus_end();
    apple_mem_in();
    apple_video_resume();
    apple_input_set_ui_mode(false);
    is_open = false;
}

void apple_menu_need_roms(void)
{
    apple_menu_init(NULL);
    if (screen_on()) need_roms_draw("Apple //e", APPLE_ROMS_DIR, apple_roms_files);
    settings_boot_ok();   /* not the clocks' fault */
    frank_boot_ok();
    printf("roms: waiting for them in " APPLE_ROMS_DIR "\n");
    for (uint32_t t = 0;; t++) {
        frank_watchdog_feed();
        frank_console_poll(NULL, NULL);
        sleep_ms(20);
        if (t % 100 != 99) continue;
        f_unmount("");
        if (disk_loader_init() == 0 && apple_roms_load()) frank_reboot_clean(false);
    }
}

/* Asked every frame. DEL held while the board starts, or pressed while this
 * screen is up: DVI for this boot. Watched for as long as the screen is up,
 * so a USB keyboard that enumerates late (behind a hub) still counts. DEL
 * does not end the screen. */
static const char *welcome_notice(void)
{
    static bool dvi;
    static char buf[40];
    if (!dvi && (frank_input_key_held(HID_DELETE) || frank_input_key_held(HID_KP_DELETE))) {
        dvi = true;
        settings_force_dvi();
    }
    if (dvi) return "DEL: DVI, SOUND ON THE BOARD";
    if (!settings_clock_failed()) return NULL;
    snprintf(buf, sizeof(buf), "%d MHz DID NOT START", settings_clock_failed());
    return buf;
}

void apple_menu_dvi_check(void)
{
    static bool done;
    if (done || g_settings.welcome || ui_hal_ms() > 8000) return;
    if (!frank_input_key_held(HID_DELETE) || ps2kbd_get_modifiers()) return;   /* not Ctrl+Alt+Del */
    done = true;
    settings_force_dvi();
    mii_audio_set_output(g_settings.output);
}

void apple_menu_welcome(void)
{
    if (!g_settings.welcome || !screen_on()) return;
    const welcome_ctx_t c = {.board = BOARD, .version = APPLE_VERSION, .clocks = clocks_text(),
                             .machine = "APPLE //E ENHANCED 128K", .notice = welcome_notice};
    welcome_run(&c);
    screen_off();
}

/* ---- over the Apple ---- */

static void title_text(char *out, int n)
{
    for (int d = 0; d < DRIVES; d++)
        if (in_drive(d)) {
            bv_clean_name(in_drive(d), out, n);
            return;
        }
    snprintf(out, (size_t)n, "Apple //e");
}

static const char *do_eject(int d)
{
    if (!in_drive(d)) return NULL;
    if (disk_eject_from_emulator(d, apple, g_disk2_slot) != 0) return "The disk cannot be saved: it stays in";
    disk_unload_image(d);
    return NULL;
}

/* the keys and buttons the old program was waiting on */
static void forget_keys(void)
{
    mii_bank_t *sw = &apple->bank[MII_BANK_SW];
    mii_bank_poke(sw, SWKBD, 0);
    mii_bank_poke(sw, SWAKD, 0);
    clear_held_key();
}

static const char *do_mount(const browser_pick_t *p)
{
    const int d = (int)p->place;
    if (p->eject) return do_eject(d);
    if (disk_select_path(d, p->path, !protect) != 0) return "This disk cannot be read";
    if (disk_mount_to_emulator(d, apple, g_disk2_slot, !p->start, protect, p->rebuild) != 0) {
        const char *slash = strrchr(p->path, '/');
        char dir[sizeof(selected_dir)];
        snprintf(dir, sizeof(dir), "%.*s", slash == p->path ? 1 : (int)(slash - p->path), p->path);
        return disk_path_in_use(dir, slash + 1) ? "It is in the other drive already" : "This disk cannot be used";
    }
    if (p->start) {
        mii_reset(apple, true);
        forget_keys();
        uint8_t ignored = 0;
        mii_mem_access(apple, SWINTCXROMOFF, &ignored, true, true);
    } else {
        mii_bank_t *sw = &apple->bank[MII_BANK_SW];
        forget_keys();
        for (uint16_t button = 0xc061; button <= 0xc063; button++) mii_bank_poke(sw, button, 0);
    }
    return NULL;
}

static const char *apply_settings(const apple_settings_t *before)
{
    const char *bad = NULL;
    if (V.output != before->output && !mii_audio_set_output(V.output)) {
        V.output = before->output;
        bad = "This sound output does not start";
    }
    g_settings = V;
    if (V.volume != before->volume) frank_audio_set_volume(16 - V.volume);
    if (V.crt != before->crt || V.crt_strength != before->crt_strength) apple_video_set_crt(V.crt, V.crt_strength);
    if (memcmp(&g_settings, before, sizeof(*before)) && !settings_save()) bad = "The settings cannot be saved";
    return bad;
}

/* the menu once, and what was chosen; a line for the next time when that
 * failed */
static const char *menu_once(bool files, const char *note)
{
    static browser_pick_t pick UI_PSRAM_BSS;
    static char title[MAX_FILENAME_LEN] UI_PSRAM_BSS;
    title_text(title, sizeof(title));
    const apple_settings_t before = g_settings;
    V = before;
    V_mhz = settings_running_mhz();
    const int was_mhz = V_mhz;
    memset(&todo, 0, sizeof(todo));
    if (!screen_on()) return NULL;
    const uint8_t *shot = apple_video_shot();
    const uint8_t (*rgb)[3] = apple_video_rgb();

    bool picked = false, from_menu = false;
    ig_result_t action = IG_RESUME;
    for (;;) {
        if (files) {
            browser_ctx_t bc = {.board = BOARD, .version = APPLE_VERSION, .dir = selected_dir,
                                .dir_size = sizeof(selected_dir), .protect = &protect, .busy = disk_path_in_use};
            for (int d = 0; d < DRIVES; d++) bc.in[d] = todo.eject[d] ? NULL : in_drive(d);
            const browser_result_t r = browser_run(&bc, &pick);
            picked = r == BROWSER_PICKED;
            if (picked || (r == BROWSER_BACK && !from_menu)) break;
            files = false;
            continue;
        }
        const ingame_ctx_t ic = {.shot = shot, .border = 0, .rgb = rgb, .title = title, .note = note};
        action = ingame_menu(&ic);
        note = NULL;
        if (action == IG_SETTINGS) {
            run_settings();
        } else if (action == IG_FILES) {
            files = from_menu = true;
        } else {
            break;
        }
    }
    screen_off();

    /* the emulator is back: what changed, to work */
    const char *bad = apply_settings(&before);
    for (int d = 0; d < DRIVES; d++)
        if (todo.eject[d]) {
            const char *failed = do_eject(d);
            if (failed) bad = failed;
        }
    if (V_mhz != was_mhz) {
        disk_flush(apple);
        if (!settings_change_clock(V_mhz)) bad = "The clock cannot be saved";   /* or no return */
    }

    if (picked) {
        const char *failed = do_mount(&pick);
        if (failed) bad = failed;
    } else if (action == IG_RESET) {
        mii_reset(apple, true);
        forget_keys();
    }
    return bad;
}

void apple_menu_run(bool files)
{
    const char *note = menu_once(files, NULL);
    while (note) note = menu_once(false, note);
}
