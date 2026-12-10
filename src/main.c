/*
 * main.c - Apple IIe Emulator for RP2350
 * Entry point with overclocking, PSRAM, and HDMI initialization
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pico.h>
#include "pico/stdlib.h"
#include "pico/multicore.h"
#include "hardware/vreg.h"
#include "hardware/clocks.h"
#if PICO_RP2350
#include "hardware/structs/qmi.h"
#endif
#include "hardware/dma.h"  // Include DMA header early before mii_sw.h

#include "apple_io.h"
#include "mii.h"
#include "mii_sw.h"
#include "mii_bank.h"
#include "mii_rom.h"
#include "mii_video.h"
#include "mii_65c02.h"
#include "mii_analog.h"
#include "mii_speaker.h"
#include "mii_audio_i2s.h"
#include "mii_slot.h"
#include "mii_disk2.h"
#include "disk_loader.h"
#include "mii_startscreen.h"
#include "disk_ui.h"
#include "debug_log.h"
#include "frank/platform.h"
#include "settings_ui.h"
#include "console_upload.h"

#include "version.h"

#ifdef MII_RP2350
#include "mii_disk2_asm.h"
#endif

// Special key codes from keyboard driver
#define KEY_F11 0xFB
#define KEY_F12 0xFC

#define CPU_STAT_WINDOW 16

// Flag to indicate emulator is ready
static volatile bool g_emulator_ready = false;
static volatile bool video_core_iteration_in_progress = false;
static volatile bool video_core_paused = false;
static volatile bool video_render_requested;
extern void apple_video_update_80(mii_t *mii);
extern void apple_video_commit_palette(void);
extern void apple_video_wait_flip(void);
extern uint8_t *apple_video_back_buffer(void);
extern void apple_video_present(void);
extern uint8_t *apple_video_ui_open(int *width, int *height);
extern uint8_t *apple_video_ui_buffer(int *width, int *height);
extern void apple_video_ui_shown(void);
extern void apple_video_ui_close(void);
extern uint8_t *apple_video_front_buffer(void);
extern void apple_video_ui_closed(void);
extern bool apple_video_ui_active(void);
extern void apple_video_clear(void);

/* Pauses the emulated picture and toggles a menu; the menu takes over the
 * frame memory until the main loop sees it closed and rebuilds the picture. */
static void toggle_ui(void (*toggle)(void), bool (*visible)(void))
{
    video_core_paused = true;
    __dmb();
    while (video_core_iteration_in_progress)
        tight_loop_contents();
    apple_video_wait_flip();
    toggle();
    if (visible() && !apple_video_ui_active()) {
        int width, height;
        apple_video_ui_open(&width, &height);
    }
}
static void toggle_disk_ui(void) {
    if (!settings_visible())
        toggle_ui(disk_ui_toggle, disk_ui_is_visible);
}
static void toggle_settings_ui(void) {
    if (!disk_ui_is_visible())
        toggle_ui(settings_toggle, settings_visible);
}
static bool ui_visible(void) { return disk_ui_is_visible() || settings_visible(); }
static void ui_handle_key(uint8_t key) {
    if (settings_visible()) settings_handle_key(key);
    else disk_ui_handle_key(key);
}

typedef struct {
    uint32_t cycles;
    uint32_t time_us;
} cpu_frame_stat_t;

static cpu_frame_stat_t cpu_stat[CPU_STAT_WINDOW];
static uint8_t cpu_stat_pos = 0;
static uint8_t cpu_stat_count = 0;
static uint32_t perf_start_us, perf_frames, perf_slow_frames, perf_max_us;
static uint64_t perf_work_us;
static volatile uint32_t render_frames, render_total_us, render_max_us;
static uint32_t perf_render_start, perf_render_time_start, perf_video_start;
static bool test80_mode;
static char upload_request[256];
static bool upload_pending;
extern char selected_dir[128];
extern mii_t g_mii;

static void cmd_perf_reset(const char *args) {
    (void)args;
    perf_start_us = time_us_32();
    perf_frames = perf_slow_frames = perf_max_us = 0;
    perf_work_us = 0;
    perf_render_start = render_frames;
    perf_render_time_start = render_total_us;
    perf_video_start = get_frame_count();
    printf("apple: performance counters reset\n");
}

static void cmd_perf(const char *args) {
    (void)args;
    uint32_t elapsed = time_us_32() - perf_start_us;
    uint32_t renders = render_frames - perf_render_start;
    printf("apple: frames=%lu elapsed_ms=%lu fps_x100=%lu work_avg_us=%lu "
           "work_max_us=%lu slow=%lu video_frames=%lu renders=%lu "
           "render_avg_us=%lu render_max_us=%lu\n",
           (unsigned long)perf_frames, (unsigned long)(elapsed / 1000),
           (unsigned long)(elapsed ? (uint64_t)perf_frames * 100000000 / elapsed : 0),
           (unsigned long)(perf_frames ? perf_work_us / perf_frames : 0),
           (unsigned long)perf_max_us, (unsigned long)perf_slow_frames,
           (unsigned long)(get_frame_count() - perf_video_start),
           (unsigned long)renders,
           (unsigned long)(renders ? (render_total_us - perf_render_time_start) / renders : 0),
           (unsigned long)render_max_us);
}

static void cmd_files(const char *args) {
    if (ui_visible()) { printf("apple: close the UI first\n"); return; }
    const char *dir = *args ? args : "/apple";
    FILINFO info;
    if (f_stat(dir, &info) != FR_OK || !(info.fattrib & AM_DIR)) {
        printf("apple: cannot open directory %s\n", dir);
        return;
    }
    int count = disk_scan_directory(dir);
    if (count < 0) {
        printf("apple: directory scan failed\n");
        return;
    }
    for (int i = 0; i < count; i++)
        printf("%s %s\n", g_disk_list[i].type == DIR_TYPE ? "dir " : "file",
               g_disk_list[i].filename);
    printf("apple: %d entries\n", count);
}

static void cmd_boot_disk(const char *args) {
    if (ui_visible()) { printf("apple: close the UI first\n"); return; }
    char directory[sizeof(selected_dir)];
    const char *slash = strrchr(args, '/');
    if (!slash || !slash[1] || (size_t)(slash - args) >= sizeof(directory)) {
        printf("apple: expected /directory/disk.dsk\n");
        return;
    }
    size_t n = slash - args;
    if (!n) {
        directory[0] = '/';
        directory[1] = 0;
    } else {
        memcpy(directory, args, n);
        directory[n] = 0;
    }
    FILINFO info;
    if (f_stat(directory, &info) != FR_OK || !(info.fattrib & AM_DIR)) {
        printf("apple: directory not found\n");
        return;
    }
    int count = disk_scan_directory(directory);
    int index = -1;
    for (int i = 0; i < count; i++)
        if (!strcasecmp(g_disk_list[i].filename, slash + 1)) {
            index = i;
            break;
        }
    if (index < 0) {
        printf("apple: disk not found\n");
        return;
    }
    video_core_paused = true;
    __dmb();
    while (video_core_iteration_in_progress) tight_loop_contents();
    snprintf(selected_dir, sizeof(selected_dir), "%s", directory);
    if (disk_load_image(0, index, false) == 0 &&
        disk_mount_to_emulator(0, &g_mii, 6, 0, true, false) == 0) {
        mii_reset(&g_mii, true);
        uint8_t ignored = 0;
        mii_mem_access(&g_mii, SWINTCXROMOFF, &ignored, true, true);
        printf("apple: booting %s\n", args);
    } else {
        printf("apple: disk mount failed\n");
    }
    video_core_paused = false;
}

static void cmd_key(const char *args) {
    if (!strcmp(args, "f11")) toggle_disk_ui();
    else if (!strcmp(args, "f12")) toggle_settings_ui();
    else {
        uint8_t key = !strcmp(args, "up") ? 0x0b :
                      !strcmp(args, "down") ? 0x0a :
                      !strcmp(args, "left") ? 0x08 :
                      !strcmp(args, "right") ? 0x15 :
                      !strcmp(args, "enter") ? 0x0d :
                      !strcmp(args, "escape") ? 0x1b :
                      !strcmp(args, "space") ? ' ' : (uint8_t)args[0];
        if (!key) { printf("apple: key required\n"); return; }
        if (ui_visible()) ui_handle_key(key);
        else mii_keypress(&g_mii, key);
    }
}

static void cmd_upload(const char *args) {
    if (upload_pending || strlen(args) >= sizeof(upload_request)) {
        printf("UPLOAD ERROR busy or request too long\n");
        return;
    }
    strcpy(upload_request, args);
    upload_pending = true;
}

static void cmd_test80(const char *args) {
    if (!strcmp(args, "off")) {
        test80_mode = false;
        mii_reset(&g_mii, true);
        printf("apple: 80-column test ended\n");
        return;
    }
    if (ui_visible()) { printf("apple: close the UI first\n"); return; }
    test80_mode = true;
    uint8_t ignored = 0;
    mii_mem_access(&g_mii, SW80COLON, &ignored, true, true);
    mii_mem_access(&g_mii, SWTEXTON, &ignored, true, true);
    for (unsigned row = 0; row < 24; row++) {
        char text[81];
        snprintf(text, sizeof(text), "%02u  80-COLUMN TEST  ABCDEFGHIJKLMNOPQRSTUVWXYZ  0123456789  "
                 "THE QUICK BROWN FOX", row + 1);
        size_t len = strlen(text);
        uint16_t addr = 0x400 + (row & 7) * 0x80 + (row / 8) * 0x28;
        for (unsigned col = 0; col < 80; col++) {
            uint8_t c = (col < len ? text[col] : ' ') | 0x80;
            mii_bank_poke(&g_mii.bank[(col & 1) ? MII_BANK_MAIN : MII_BANK_AUX_BASE],
                          addr + col / 2, c);
        }
    }
    printf("apple: 80-column test shown; apple-test80 off to reset\n");
}

static void cpu_calc_speed(
        uint32_t *out_khz,
        uint32_t *out_percent
) {
    if (cpu_stat_count == 0) {
        *out_khz = 0;
        *out_percent = 0;
        return;
    }

    uint64_t cycles = 0;
    uint64_t time_us = 0;

    for (uint8_t i = 0; i < cpu_stat_count; i++) {
        cycles  += cpu_stat[i].cycles;
        time_us += cpu_stat[i].time_us;
    }

    if (time_us == 0) {
        *out_khz = 0;
        *out_percent = 0;
        return;
    }

    uint32_t cycles_per_sec =
        (uint32_t)((cycles * 1000000ULL) / time_us);

    uint32_t khz = cycles_per_sec / 1000;
    uint32_t percent = (khz * 100) / 1023;

    *out_khz = khz;
    *out_percent = percent;
}

void draw_string(uint8_t *fb, int fb_width, int x, int y, const char *str, uint8_t color);

// Stubs for desktop-only functions we don't use on RP2350
// Note: mii_analog_access is now provided by mii_analog.c for paddle timing

void mii_speaker_click(mii_speaker_t *speaker) {
    (void)speaker;
    // Forward speaker clicks to I2S audio driver
    extern mii_t g_mii;
    if (mii_audio_i2s_is_init()) {
        mii_audio_speaker_click(g_mii.cpu.total_cycle);
    }
}

int mii_cpu_disasm_one(char *buf, size_t buflen, mii_cpu_t *cpu,
                       uint8_t (*read_byte)(void*, uint16_t), void *param) {
    (void)buf; (void)buflen; (void)cpu; (void)read_byte; (void)param;
    return 0;  // No disassembly support
}

// External ROM data (from ROM files)
extern const uint8_t mii_rom_iiee[16384];
extern uint8_t mii_rom_iiee_video[4096];

// HDMI framebuffer dimensions (driver line-doubles to 640x480)
#undef HDMI_WIDTH
#undef HDMI_HEIGHT
#define HDMI_WIDTH 320
#define HDMI_HEIGHT 240

// PS/2 keyboard interface
#ifndef ENABLE_PS2_KEYBOARD
#define ENABLE_PS2_KEYBOARD 1
#endif

#ifndef ENABLE_DEBUG_LOGS
#define ENABLE_DEBUG_LOGS 0
#endif

// Keyboard modifier bits (from hid_codes.h)
#define KEYBOARD_MODIFIER_LEFTALT    (1 << 2)
#define KEYBOARD_MODIFIER_RIGHTALT   (1 << 6)
#define KEYBOARD_MODIFIER_LEFTCTRL   (1 << 0)
#define KEYBOARD_MODIFIER_RIGHTCTRL  (1 << 4)

// Global emulator state (non-static for access from mii_speaker_click stub)
mii_t g_mii;

// Apple II color palette (RGB888)
static const uint32_t apple2_rgb888[16] = {
    0x000000, // Black
    0xDD0033, // Magenta
    0x000099, // Dark Blue
    0xDD22DD, // Purple
    0x007722, // Dark Green
    0x555555, // Grey1
    0x2222FF, // Medium Blue
    0x66AAFF, // Light Blue
    0x885500, // Brown
    0xFF6600, // Orange
    0xAAAAAA, // Grey2
    0xFF9988, // Pink
    0x11DD00, // Light Green
    0xFFFF00, // Yellow
    0x44FF99, // Aqua
    0xFFFFFF, // White
};

// Initialize the HDMI palette
static void init_palette(void) {
    for (int i = 0; i < 16; i++) {
        graphics_set_palette(i, apple2_rgb888[i]);
    }
    // Fill remaining entries with grayscale
    for (int i = 16; i < 256; i++) {
        uint32_t gray = ((i & 0xE0) << 16) | ((i & 0x1C) << 11) | ((i & 0x03) << 6);
        graphics_set_palette(i, gray);
    }
}

// Process PS/2 keyboard input
// Track currently held key for games that need key-hold detection
// Apple II keyboard repeat: ~500ms initial delay, then ~67ms repeat rate
static uint8_t currently_held_key = 0;
static uint32_t key_hold_frames = 0;  // Frames since key was first pressed
#define KEY_REPEAT_INITIAL_DELAY 30   // ~500ms at 60fps before repeat starts
#define KEY_REPEAT_RATE 4             // ~67ms between repeats

static void process_keyboard(void) {
    int pressed;
    unsigned char key;
    
    // Process PS/2 keyboard events
#if ENABLE_PS2_KEYBOARD
    while (ps2kbd_get_key(&pressed, &key)) {
        if (pressed) {
            if (key == KEY_F12) {
                toggle_settings_ui();
                continue;
            }
            // Check for F11 - disk selector toggle
            if (key == KEY_F11) {
                toggle_disk_ui();
                continue;
            }
            
            // If disk UI is visible, send keys to it
            if (ui_visible()) {
                ui_handle_key(key);
                currently_held_key = key;
                key_hold_frames = 0;
                sleep_ms(33);
                continue;
            }
            
            // Normal key - send to emulator and track as held
            mii_keypress(&g_mii, key);
            currently_held_key = key;
            key_hold_frames = 0;  // Reset repeat timer
        } else {
            // Key released - clear if it was the held key
            if (key == currently_held_key) {
                currently_held_key = 0;
                key_hold_frames = 0;
            }
        }
    }
#endif
    
    
    // Re-latch held key with proper repeat timing (like real Apple II keyboard)
    // Initial delay before repeat, then steady repeat rate
    if (currently_held_key != 0) {
        key_hold_frames++;
        
        // Only repeat after initial delay, and at the proper repeat rate
        if (key_hold_frames > KEY_REPEAT_INITIAL_DELAY) {
            uint32_t frames_since_delay = key_hold_frames - KEY_REPEAT_INITIAL_DELAY;
            if ((frames_since_delay % KEY_REPEAT_RATE) == 0) {
                // If disk UI is visible, repeat keys there
                if (ui_visible()) {
                    ui_handle_key(currently_held_key);
                    sleep_ms(33);
                } else {
                    mii_bank_t *sw = &g_mii.bank[MII_BANK_SW];
                    uint8_t strobe = mii_bank_peek(sw, 0xc010);
                    if (!(strobe & 0x80)) {
                        // Strobe is clear, game processed the key - re-latch
                        mii_keypress(&g_mii, currently_held_key);
                    }
                }
            }
        }
    }
}

// Call this to check if we should re-latch a held key
// Returns the currently held key, or 0 if none
uint8_t get_held_key(void) {
    return currently_held_key;
}

// Clear held key state (call after disk load or reset)
void clear_held_key(void) {
    currently_held_key = 0;
    key_hold_frames = 0;
}

static __not_in_flash() void video_core_iteration(void) {
    video_core_iteration_in_progress = true;
    __dmb();
    if (video_core_paused) {
        video_core_iteration_in_progress = false;
        return;
    }
    uint8_t *buffer = apple_video_back_buffer();
    if (!buffer) {
        video_core_iteration_in_progress = false;
        return;
    }
    uint32_t start = time_us_32();
    mii_video_scale_to_hdmi(&g_mii.video, buffer);
    apple_video_update_80(&g_mii);
    if (ps2kbd_is_show_speed()) {
        uint32_t khz, percent;
        cpu_calc_speed(&khz, &percent);
        char tmp[32];
        snprintf(tmp, sizeof(tmp), "CPU %4u kHz %3u%%", khz, percent);
        memset(buffer, 0, 320 * 8 / 2);
        draw_string(buffer, 320, 0, 8, tmp, 15);
    }
    apple_video_present();
    uint32_t elapsed = time_us_32() - start;
    render_frames++;
    render_total_us += elapsed;
    if (elapsed > render_max_us) render_max_us = elapsed;
    video_core_iteration_in_progress = false;
}

void apple_video_capture_at_vblank(void) {
    if (!g_emulator_ready || video_core_paused || ps2kbd_is_turbo())
        return;
    video_render_requested = true;
    __dmb();
    while (video_render_requested)
        tight_loop_contents();
}

void __not_in_flash_func(apple_video_idle)(void) {
    static uint32_t last_frame;
    if (video_render_requested && !video_core_paused && apple_video_back_buffer()) {
        video_core_iteration();
        __dmb();
        video_render_requested = false;
        return;
    }
    uint32_t frame = get_frame_count();
    if (frame == last_frame || !g_emulator_ready)
        return;
    last_frame = frame;
    if (!video_core_paused && (test80_mode || ps2kbd_is_turbo()))
        video_core_iteration();
}

// Static ROM structure for character ROM (in case auto-registration fails)
static mii_rom_t char_rom_fallback = {
    .name = "iiee_video",
    .class = "video",
    .description = "Apple IIe Video ROM",
    .rom = NULL, // Will be set in load_char_rom
    .len = 4096,
};

// Static ROM structure for main Apple IIe ROM
static mii_rom_t main_rom_struct = {
    .name = "iiee",
    .class = "main",
    .description = "Apple IIe Enhanced ROM",
    .rom = NULL, // Will be set in load_rom
    .len = 16384,
};

// Load ROM into memory bank and register with ROM system
static void load_rom(mii_t *mii, const uint8_t *rom, size_t len, uint16_t addr) {
    // Register with the ROM system so mii_rom_get("iiee") works
    main_rom_struct.rom = rom;
    main_rom_struct.len = len;
    mii_rom_register(&main_rom_struct);
    MII_DEBUG_PRINTF("Loaded %zu bytes ROM at $%04X\n", len, addr);
}

// Load character ROM
static void load_char_rom(mii_t *mii, const uint8_t *rom, size_t len) {
    // Ensure we always end up with a descriptor whose .rom points at real bytes.
    // On RP2350 we don't run the desktop ROM loader, so any auto-registered
    // descriptor may exist but still have a NULL .rom.
    mii_rom_t *video_rom = mii_rom_get("iiee_video");
    if (video_rom && video_rom->rom) {
        mii->video.rom = video_rom;
        MII_DEBUG_PRINTF("Loaded %zu bytes character ROM (auto-registered)\n", len);
        return;
    }

    // Fall back to direct pointer (or patch the descriptor if it exists but is empty).
    if (video_rom) {
        video_rom->rom = rom;
        video_rom->len = len;
        mii->video.rom = video_rom;
        MII_DEBUG_PRINTF("Loaded %zu bytes character ROM (patched descriptor)\n", len);
    } else {
        char_rom_fallback.rom = rom;
        char_rom_fallback.len = len;
        mii->video.rom = &char_rom_fallback;
        MII_DEBUG_PRINTF("Loaded %zu bytes character ROM (fallback)\n", len);
    }
}

const uint32_t a2_cycles_per_second = 1023000;
const uint32_t cycles_per_frame = 17030;  // 12480 visible + 4550 vblank


int main() {
    frank_init("frank-apple", APPLE_VERSION);
    if (frank_psram_size() < 2 * BDSK_BYTES) {
        printf("frank-apple requires PSRAM for disk caches\n");
        while (true) tight_loop_contents();
    }
    
#ifdef PICO_DEFAULT_LED_PIN
    gpio_init(PICO_DEFAULT_LED_PIN);
    gpio_set_dir(PICO_DEFAULT_LED_PIN, GPIO_OUT);
    for (int i = 0; i < 6; i++) {
        sleep_ms(33);
        gpio_put(PICO_DEFAULT_LED_PIN, true);
        sleep_ms(33);
        gpio_put(PICO_DEFAULT_LED_PIN, false);
    }
#endif

    MII_DEBUG_PRINTF("\n\n");
    MII_DEBUG_PRINTF("=================================\n");
#if PICO_RP2040
    MII_DEBUG_PRINTF("  FRANK Apple - Apple IIe on RP2040\n");
#else
    MII_DEBUG_PRINTF("  FRANK Apple - Apple IIe on RP2350\n");
#endif
    MII_DEBUG_PRINTF("=================================\n");
    MII_DEBUG_PRINTF("System Clock: %lu MHz\n", clock_get_hz(clk_sys) / 1000000);
    
    /* The SD card and the settings first: a saved CPU clock is applied
     * before the picture and the sound start. */
    bool sd_ok = disk_loader_init() == 0;
    settings_init();
    if (settings_boot_clock() && sd_ok) {
        f_unmount("");
        sd_ok = disk_loader_init() == 0;   /* clk_peri moved with clk_sys */
    }

    // IMPORTANT: Set buffer and resolution BEFORE graphics_init()
    // because DMA/IRQs start immediately and will read from the buffer
    graphics_set_res(HDMI_WIDTH, HDMI_HEIGHT);

    // Pre-fill framebuffer with black before HDMI starts
    // This ensures valid data when DMA begins
    memset(graphics_get_buffer(), 0, HDMI_WIDTH * HDMI_HEIGHT / 2);

    // Initialize HDMI graphics (starts DMA/IRQs)
    MII_DEBUG_PRINTF("Initializing HDMI...\n");
    graphics_init(g_out_HDMI);

    // Initialize palette
    init_palette();
    graphics_restore_sync_colors();  // Restore HDMI sync colors after palette init

    // Allow HDMI signal to stabilize before drawing anything
    // This gives the monitor time to lock onto the sync signal
    sleep_ms(500);

    // Initialize PS/2 keyboard
    MII_DEBUG_PRINTF("Initializing PS/2 keyboard...\n");
#if ENABLE_PS2_KEYBOARD
    ps2kbd_init();
    MII_DEBUG_PRINTF("PS/2 keyboard init complete\n");
#else
    MII_DEBUG_PRINTF("PS/2 keyboard disabled\n");
#endif
    
    // Initialize USB HID keyboard/gamepad (if enabled)
    
    // Initialize SD card and scan for disk images
    if (!sd_ok)
        printf("apple: no SD card (running without disks)\n");
    
    // Initialize the Apple IIe emulator
    MII_DEBUG_PRINTF("Initializing Apple IIe emulator...\n");
    mii_init(&g_mii);

    // RP2350 mii_init() skips mii_video_init(); seed video-related SW registers.
    // Default AN3 register to color mode (matches desktop init).
    mii_bank_poke(&g_mii.bank[MII_BANK_SW], SWAN3_REGISTER, 1);
    g_mii.video.an3_mode = 1;
    
    // Install Disk II controller in slot 6
    MII_DEBUG_PRINTF("Installing Disk II controller in slot 6...\n");
    int slot_res = mii_slot_drv_register(&g_mii, 6, "disk2");
    if (slot_res < 0) {
        MII_DEBUG_PRINTF("ERROR: Failed to install Disk II controller: %d\n", slot_res);
    } else {
        MII_DEBUG_PRINTF("Disk II controller installed in slot 6\n");
        
#ifdef MII_RP2350
        // Print struct offsets for assembly verification
        mii_disk2_print_offsets();
#endif
        
        // Debug: dump first few bytes of slot 6 ROM
        mii_bank_t *card_rom = &g_mii.bank[MII_BANK_CARD_ROM];
        MII_DEBUG_PRINTF("Card ROM bank: base=$%04X, mem=%p\n", card_rom->base, card_rom->mem);
        MII_DEBUG_PRINTF("Slot 6 ROM at $C600: ");
        for (int i = 0; i < 16; i++) {
            MII_DEBUG_PRINTF("%02X ", mii_bank_peek(card_rom, 0xC600 + i));
        }
        MII_DEBUG_PRINTF("\n");
        
        // Debug: Check empty slot 2 area (should be all zeros)
        MII_DEBUG_PRINTF("Slot 2 ROM at $C200: ");
        for (int i = 0; i < 16; i++) {
            MII_DEBUG_PRINTF("%02X ", mii_bank_peek(card_rom, 0xC200 + i));
        }
        MII_DEBUG_PRINTF("\n");
        MII_DEBUG_PRINTF("Slot 2 signature bytes: $C205=%02X, $C207=%02X\n",
               mii_bank_peek(card_rom, 0xC205), mii_bank_peek(card_rom, 0xC207));
    }
    slot_res = mii_slot_drv_register(&g_mii, 5, "smartport");
    // TODO: log
    
    // Initialize disk UI with emulator pointer (slot 6 is standard for Disk II)
    disk_ui_init_with_emulator(&g_mii, 6);
    
    // Load Apple IIe ROM (16K at $C000-$FFFF)
    MII_DEBUG_PRINTF("Loading Apple IIe ROM...\n");
    load_rom(&g_mii, mii_rom_iiee, 16384, 0xC000);

    // Debug: Check reset vector in ROM
    mii_bank_t *rom_bank = &g_mii.bank[MII_BANK_ROM];
    uint8_t rst_lo = mii_bank_peek(rom_bank, 0xFFFC);
    uint8_t rst_hi = mii_bank_peek(rom_bank, 0xFFFD);
    MII_DEBUG_PRINTF("ROM Reset vector at $FFFC-$FFFD: $%02X%02X\n", rst_hi, rst_lo);
    MII_DEBUG_PRINTF("ROM bank: base=$%04X, mem=%p\n", (unsigned)rom_bank->base, rom_bank->mem);
    
    // Also check raw ROM data
    MII_DEBUG_PRINTF("Raw ROM bytes at offset 0x3FFC-0x3FFD: %02X %02X\n", 
           mii_rom_iiee[0x3FFC], mii_rom_iiee[0x3FFD]);
    
    // Debug: Check slot 3 ROM area ($C3FC)
        MII_DEBUG_PRINTF("Slot 3 area: ROM @$C300-$C3FF:\n");
        MII_DEBUG_PRINTF("  Raw ROM offset 0x0300: %02X %02X %02X %02X\n",
           mii_rom_iiee[0x0300], mii_rom_iiee[0x0301], mii_rom_iiee[0x0302], mii_rom_iiee[0x0303]);
        MII_DEBUG_PRINTF("  Raw ROM offset 0x03FC: %02X %02X %02X %02X\n",
           mii_rom_iiee[0x03FC], mii_rom_iiee[0x03FD], mii_rom_iiee[0x03FE], mii_rom_iiee[0x03FF]);
        MII_DEBUG_PRINTF("  Bank peek $C3FC: %02X\n", mii_bank_peek(rom_bank, 0xC3FC));
        MII_DEBUG_PRINTF("  Direct mem[0x03FC]: %02X\n", rom_bank->mem[0x03FC]);
    
    // Load character ROM
    MII_DEBUG_PRINTF("Loading character ROM...\n");
    load_char_rom(&g_mii, mii_rom_iiee_video, 4096);
    if (g_mii.video.rom && g_mii.video.rom->rom) {
        const uint8_t *p = (const uint8_t *)g_mii.video.rom->rom;
        MII_DEBUG_PRINTF("Char ROM: desc=%p bytes=%p len=%u first=%02X %02X %02X %02X\n",
               (void *)g_mii.video.rom, (void *)p, (unsigned)g_mii.video.rom->len,
               p[0], p[1], p[2], p[3]);
    } else {
        MII_DEBUG_PRINTF("ERROR: Char ROM missing (desc=%p)\n", (void *)g_mii.video.rom);
        while(1);
    }
    
    // Reset the emulator - this sets reset flag and state to RUNNING
    MII_DEBUG_PRINTF("Resetting emulator...\n");
    mii_reset(&g_mii, true);
    MII_DEBUG_PRINTF("Reset complete, state=%d\n", g_mii.state);
    
    // Start HDMI output (stub - HDMI was started in graphics_init)
    startVIDEO(0);
    MII_DEBUG_PRINTF("HDMI started\n");
    
    // Display start screen with system information
    MII_DEBUG_PRINTF("Displaying start screen...\n");

#if PSRAM_MAX_FREQ_MHZ
    uint32_t bs = frank_psram_size();
#endif
    mii_startscreen_info_t screen_info = {
        .title = "FRANK Apple",
        .subtitle = "Apple IIe Emulator",
        .version = "V" APPLE_VERSION,
        .cpu_mhz = clock_get_hz(clk_sys) / 1000000,
#if PSRAM_MAX_FREQ_MHZ
        .psram_mhz = clock_get_hz(clk_sys) / 1000000 /
            ((qmi_hw->m[1].timing & QMI_M1_TIMING_CLKDIV_BITS) >> QMI_M1_TIMING_CLKDIV_LSB),
        .psram_sz = bs,
        .flash_mhz = clock_get_hz(clk_sys) / 1000000 /
            ((qmi_hw->m[0].timing & QMI_M0_TIMING_CLKDIV_BITS) >> QMI_M0_TIMING_CLKDIV_LSB),
#endif
        .board = FRANK_BOARD_ID,
    };
    mii_startscreen_show(&screen_info);
    apple_video_clear();
    init_palette();
    apple_video_commit_palette();

    // Let ROM boot naturally
    MII_DEBUG_PRINTF("Running ROM boot sequence (1M cycles)...\n");
    mii_run_cycles(&g_mii, 1000000);
    MII_DEBUG_PRINTF("ROM boot complete, PC=$%04X\n", g_mii.cpu.PC);
    
    // Debug: Check state after boot
    MII_DEBUG_PRINTF("Post-boot: Text page $0400: %02X %02X %02X %02X\n",
           mii_read_one(&g_mii, 0x400), mii_read_one(&g_mii, 0x401),
           mii_read_one(&g_mii, 0x402), mii_read_one(&g_mii, 0x403));

    // Signal that emulator is ready for Core 1 BEFORE launching it
    g_emulator_ready = true;
    
    if (!mii_audio_i2s_init())
        printf("apple: no sound output\n");

    MII_DEBUG_PRINTF("Starting emulation on core 0...\n");
    MII_DEBUG_PRINTF("Initial PC: $%04X\n", g_mii.cpu.PC);
    MII_DEBUG_PRINTF("=================================\n\n");
    frank_console_add("apple-perf", cmd_perf, "Apple II frame timing");
    frank_console_add("apple-perf-reset", cmd_perf_reset, "reset frame timing");
    frank_console_add("apple-files", cmd_files, "list an SD directory");
    frank_console_add("apple-boot", cmd_boot_disk, "boot a disk image");
    frank_console_add("apple-key", cmd_key, "send a key to the emulator or UI");
    frank_console_add("apple-test80", cmd_test80, "show 80-column diagnostic text");
    frank_console_add("upload", cmd_upload, "SIZE CRC32 /PATH: upload to SD");
    cmd_perf_reset("");
    frank_boot_ok();
    settings_boot_ok();
    frank_watchdog_start(10000);
    
    // Main emulation loop on core 0
    // Apple II runs at ~1.023 MHz = 1,023,000 cycles/second.
    // VBL timing is handled by mii_video_vbl_timer_cb at proper cycle counts.
    // Video timing: visible=12480 cycles, VBL=4550 cycles (total 17030/frame)
    const uint32_t target_frame_us = (uint32_t)((1000000ULL * cycles_per_frame + (a2_cycles_per_second / 2)) / a2_cycles_per_second);
    
    uint32_t frame_count = 0;
    uint32_t total_emu_time = 0;
    uint16_t last_pc = 0;
    uint32_t boot_time_us = time_us_32();  // Track real wall-clock time
    uint32_t next_frame_deadline = boot_time_us;

    // Debug state (printed from core0 to avoid disturbing HDMI DMA on core1)
    uint32_t last_mode_key = 0xffffffffu;
    uint32_t last_fb_hash = 0;
    int last_fb_nonzero = -1;
    
    while (1) {
        frank_watchdog_feed();
        frank_crumb_tick();
        frank_console_poll(NULL, NULL);
        if (upload_pending) {
            upload_pending = false;
            apple_console_upload(upload_request);
        }
        uint32_t frame_start = time_us_32();
        uint64_t cycles_before = 0;
        uint64_t cycles_after  = 0;
        bool cpu_ran = false;

        // Poll keyboard at start of frame
#if ENABLE_PS2_KEYBOARD
        ps2kbd_tick();
#endif
        
        
        // Check for Ctrl+Alt+Delete reset combo
        static bool reset_combo_active = false;
        bool reset_combo = false;
    #if ENABLE_PS2_KEYBOARD
        reset_combo |= ps2kbd_is_reset_combo();
    #endif
        if (reset_combo) {
            if (!reset_combo_active) {
                reset_combo_active = true;
                MII_DEBUG_PRINTF("Reset combo detected (Ctrl+Alt+Delete)\n");
                mii_reset(&g_mii, true);
            }
        } else {
            reset_combo_active = false;
        }
        
        process_keyboard();
        
        // Poll NES gamepad and update Apple II buttons
        uint32_t combined_gamepad_state = apple_input_pad();
        
        {
            // Track previous gamepad state for edge detection
            static uint32_t prev_gamepad_state = 0;
            static uint32_t gamepad_hold_frames = 0;
            static uint32_t gamepad_held_button = 0;
            static bool gamepad_reset_combo_active = false;
            uint32_t gamepad_pressed = combined_gamepad_state & ~prev_gamepad_state;  // Just pressed this frame
            
            // Check for Start+A+B reset combo
            if ((combined_gamepad_state & (DPAD_START | DPAD_A | DPAD_B)) == (DPAD_START | DPAD_A | DPAD_B)) {
                if (!gamepad_reset_combo_active) {
                    gamepad_reset_combo_active = true;
                    MII_DEBUG_PRINTF("Reset combo detected (Start+A+B)\n");
                    mii_reset(&g_mii, true);
                }
                // Skip all gamepad processing while reset combo is held
                prev_gamepad_state = combined_gamepad_state;
                goto skip_gamepad_emulation;
            } else {
                gamepad_reset_combo_active = false;
            }
            
            // Gamepad repeat settings (same timing as keyboard)
            #define GAMEPAD_REPEAT_INITIAL 30  // ~500ms at 60fps
            #define GAMEPAD_REPEAT_RATE 4      // ~67ms between repeats
            
            // SELECT button toggles disk UI (like F11)
            if (gamepad_pressed & DPAD_SELECT) {
                toggle_disk_ui();
            }
            
            // If disk UI is visible, handle gamepad navigation
            if (ui_visible()) {
                // Track which D-pad direction is held for repeat
                uint32_t dpad_mask = DPAD_UP | DPAD_DOWN | DPAD_LEFT | DPAD_RIGHT;
                uint32_t dpad_held = combined_gamepad_state & dpad_mask;
                
                // Handle initial press
                if (gamepad_pressed & DPAD_UP) {
                    ui_handle_key(0x0B);
                    gamepad_held_button = DPAD_UP;
                    gamepad_hold_frames = 0;
                }
                if (gamepad_pressed & DPAD_DOWN) {
                    ui_handle_key(0x0A);
                    gamepad_held_button = DPAD_DOWN;
                    gamepad_hold_frames = 0;
                }
                if (gamepad_pressed & DPAD_LEFT) {
                    ui_handle_key(0x08);
                    gamepad_held_button = DPAD_LEFT;
                    gamepad_hold_frames = 0;
                }
                if (gamepad_pressed & DPAD_RIGHT) {
                    ui_handle_key(0x15);
                    gamepad_held_button = DPAD_RIGHT;
                    gamepad_hold_frames = 0;
                }
                
                // Handle key repeat for held D-pad
                if (dpad_held && (dpad_held & gamepad_held_button)) {
                    gamepad_hold_frames++;
                    if (gamepad_hold_frames > GAMEPAD_REPEAT_INITIAL) {
                        uint32_t since_delay = gamepad_hold_frames - GAMEPAD_REPEAT_INITIAL;
                        if ((since_delay % GAMEPAD_REPEAT_RATE) == 0) {
                            if (gamepad_held_button == DPAD_UP) ui_handle_key(0x0B);
                            else if (gamepad_held_button == DPAD_DOWN) ui_handle_key(0x0A);
                            else if (gamepad_held_button == DPAD_LEFT) ui_handle_key(0x08);
                            else if (gamepad_held_button == DPAD_RIGHT) ui_handle_key(0x15);
                        }
                    }
                } else {
                    gamepad_held_button = 0;
                    gamepad_hold_frames = 0;
                }
                
                // A button = Enter (select) - no repeat
                if (gamepad_pressed & DPAD_A) {
                    ui_handle_key(0x0D);
                }
                // B button = Escape (cancel/back) - no repeat
                if (gamepad_pressed & DPAD_B) {
                    ui_handle_key(0x1B);
                }
                
                // Don't update joystick/buttons while in UI
                prev_gamepad_state = combined_gamepad_state;
                goto skip_gamepad_emulation;
            }
            
            prev_gamepad_state = combined_gamepad_state;
            
            mii_bank_t *sw = &g_mii.bank[MII_BANK_SW];
            // Map NES buttons + keyboard modifiers to Apple II buttons:
            // NES A/B or Left Alt -> Open Apple (Button 0, $C061)
            // NES A/B or Right Alt -> Closed Apple (Button 1, $C062)
            // NES Start -> Button 2 ($C063)
            uint8_t mods = 0;
#if ENABLE_PS2_KEYBOARD
            mods |= ps2kbd_get_modifiers();
            combined_gamepad_state |= ps2kbd_get_numpad_state();
#endif
            uint8_t btn0 = (combined_gamepad_state & DPAD_A) ? 0x80 : 0x00;
            uint8_t btn1 = (combined_gamepad_state & DPAD_B) ? 0x80 : 0x00;
            uint8_t btn2 = (combined_gamepad_state & DPAD_START) ? 0x80 : 0x00;
            mii_bank_poke(sw, 0xc061, btn0);
            mii_bank_poke(sw, 0xc062, btn1);
            mii_bank_poke(sw, 0xc063, btn2);
            
            // Map NES D-pad to Apple II joystick
            // For paddle/analog games like Arkanoid, we use gradual movement
            // instead of snapping to extremes, as these games rely on analog control.
            // Paddle 0 = X axis (left/right): 0=left, 127=center, 255=right
            // Paddle 1 = Y axis (up/down): 0=up, 255=down
            #define PADDLE_CENTER 127
            static uint8_t joy_x = PADDLE_CENTER;  // Persistent X position
            static uint8_t joy_y = PADDLE_CENTER;  // Persistent Y position
            
            // NES D-pad controls - gradual movement for paddle games
            // Speed: ~4 per frame = full range in ~32 frames (~0.5 sec)
            #define PADDLE_SPEED 4
            
            /* X axis */
            if (combined_gamepad_state & DPAD_LEFT) {
                if (joy_x > PADDLE_SPEED)
                    joy_x -= PADDLE_SPEED;
                else
                    joy_x = 0;
            }
            else if (combined_gamepad_state & DPAD_RIGHT) {
                if (joy_x < 255 - PADDLE_SPEED)
                    joy_x += PADDLE_SPEED;
                else
                    joy_x = 255;
            }
            else {
                joy_x = PADDLE_CENTER;
            }

            /* Y axis */
            if (combined_gamepad_state & DPAD_UP) {
                if (joy_y > PADDLE_SPEED)
                    joy_y -= PADDLE_SPEED;
                else
                    joy_y = 0;
            }
            else if (combined_gamepad_state & DPAD_DOWN) {
                if (joy_y < 255 - PADDLE_SPEED)
                    joy_y += PADDLE_SPEED;
                else
                    joy_y = 255;
            }
            else {
                joy_y = PADDLE_CENTER;
            }            

            g_mii.analog.v[0].value = joy_x;
            g_mii.analog.v[1].value = joy_y;
            
            skip_gamepad_emulation:;  // Label for skipping when UI is visible
        }
        
        // Track disk UI state changes for debugging
        static bool disk_ui_was_visible = false;
        static int debug_frames = 0;
        bool disk_ui_now = ui_visible();
        if (!disk_ui_now && apple_video_ui_active()) {
            apple_video_ui_close();
            mii_video_scale_to_hdmi(&g_mii.video, apple_video_front_buffer());
            apple_video_update_80(&g_mii);
            apple_video_ui_closed();
        }
        if (!disk_ui_now && video_core_paused) {
            __dmb();
            video_core_paused = false;
        }
        
        if (disk_ui_was_visible && !disk_ui_now) {
            // UI just closed - debug first 60 frames (1 second)
            debug_frames = 60;
            MII_DEBUG_PRINTF("=== DISK UI CLOSED - MONITORING ===\n");
        }
        disk_ui_was_visible = disk_ui_now;

        __dmb();
        if (disk_ui_now && !video_core_iteration_in_progress) {
            bool redraw = settings_visible() ? settings_needs_redraw() : disk_ui_needs_redraw();
            int width, height;
            uint8_t *buffer = redraw ? apple_video_ui_buffer(&width, &height) : NULL;
            if (buffer) {
                /* start at the top of a frame: drawing outruns the scan-out */
                uint32_t frame = get_frame_count();
                while (get_frame_count() == frame)
                    tight_loop_contents();
                if (settings_visible())
                    settings_render(buffer, width, height);
                else
                    disk_ui_render(buffer, width, height);
                apple_video_ui_shown();
            }
        } else if (!disk_ui_now && !test80_mode) {
            // Run CPU for one frame worth of cycles.
            // VBL timing is now handled by mii_video_vbl_timer_cb which toggles
            // SWVBL at the proper cycle counts during execution. This allows
            // games that wait for VBL transitions to work correctly.
            //
            // IMPORTANT: Don't run emulator while disk UI is visible!
            // Games time their title screens using VBL counts. If we keep running
            // while user navigates the disk menu, the game's timer advances and
            // it will skip through timed sequences (like title screens).

            // Debug: Check button/key state BEFORE running CPU
            if (debug_frames > 0) {
                mii_bank_t *sw = &g_mii.bank[MII_BANK_SW];
                uint8_t btn0 = mii_bank_peek(sw, 0xc061);
                uint8_t btn1 = mii_bank_peek(sw, 0xc062);
                uint8_t key = mii_bank_peek(sw, SWKBD);
                if (btn0 || btn1 || (key & 0x80)) {
                    MII_DEBUG_PRINTF("F%d: BTN0=%02X BTN1=%02X KEY=%02X\n", 
                           60 - debug_frames, btn0, btn1, key);
                }
                debug_frames--;
            }
            cycles_before = g_mii.cpu.total_cycle;

            mii_run_cycles(&g_mii, cycles_per_frame);

            cycles_after = g_mii.cpu.total_cycle;
            cpu_ran = true;
#if defined(PICO_RP2350) || (defined(RAM_PAGES_PER_POOL) && defined(MAX_PAGES_PER_POOL) && (RAM_PAGES_PER_POOL == MAX_PAGES_PER_POOL))
            /// video_core_iteration(); on core1
#else
            video_core_iteration();
#endif

                // Update audio output - fills I2S buffers
                mii_audio_update(cycles_after, a2_cycles_per_second);
            // Video mode change detection - only print when mode changes
            if ((frame_count % 60) == 0) {
                uint32_t sw = g_mii.sw_state;
                bool store80 = !!(sw & M_SW80STORE);
                bool text_mode = !!(sw & M_SWTEXT);
                bool mixed = !!(sw & M_SWMIXED);
                bool hires = !!(sw & M_SWHIRES);
                bool col80 = !!(sw & M_SW80COL);
                bool dhires = !!(sw & M_SWDHIRES);
                bool page2_raw = !!(sw & M_SWPAGE2);
                bool page2_eff = store80 ? 0 : page2_raw;
                uint8_t an3 = g_mii.video.an3_mode;

                uint32_t mode_key =
                    (text_mode ? 1u : 0u) |
                    (hires ? 2u : 0u) |
                    (mixed ? 4u : 0u) |
                    (page2_eff ? 8u : 0u) |
                    (col80 ? 16u : 0u) |
                    (dhires ? 32u : 0u) |
                    (store80 ? 64u : 0u) |
                    ((uint32_t)(an3 & 3u) << 8);

                // Track mode changes silently (remove debug spam)
                last_mode_key = mode_key;
            }
        }
        // frame_count is now incremented by the VBL timer callback
        uint32_t frame_end = time_us_32();
        total_emu_time += (frame_end - frame_start);

        if (cpu_ran) {
            uint32_t work_us = frame_end - frame_start;
            perf_frames++;
            perf_work_us += work_us;
            if (work_us > perf_max_us) perf_max_us = work_us;
            if (work_us > target_frame_us) perf_slow_frames++;
            // Throttle to real time so the emulator doesn't run too fast.
            next_frame_deadline += target_frame_us;
            int32_t wait = (int32_t)(next_frame_deadline - frame_end);
            if (wait > 0 && !ps2kbd_is_turbo()) {
                sleep_us((uint32_t)wait);
            } else {
                // мы опоздали — не пытаемся догонять прошлое
                // (иначе будет серия "ускоренных" кадров и пляска процента)
                next_frame_deadline = time_us_32();
            }
            // update CPU statistics
            cpu_frame_stat_t *s = &cpu_stat[cpu_stat_pos];
            s->cycles  = (uint32_t)(cycles_after - cycles_before);
            s->time_us = time_us_32() - frame_start;
            cpu_stat_pos = (cpu_stat_pos + 1) % CPU_STAT_WINDOW;
            if (cpu_stat_count < CPU_STAT_WINDOW)
                cpu_stat_count++;

            frame_count++;
        } else {
            next_frame_deadline = frame_end;
            // Slightly slower input (keyboard, etc...)
            sleep_ms(22);
        }
    }
    return 0;
}
