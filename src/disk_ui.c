/*
 * disk_ui.c
 * 
 * Macintosh-style disk selector UI for FRANK Apple
 * Features inverted title bar, compact 6x8 font, proper selection highlighting
 */

#include <pico.h>
#include <pico/stdlib.h>
#include <hardware/sync.h>
#include <stdio.h>
#include <string.h>
#include "disk_ui.h"
#include "apple_io.h"
#include "disk_loader.h"
#include "mii.h"
#include "mii_sw.h"
#include "mii_bank.h"
#include "debug_log.h"
#include "ui_canvas.h"

// External function to clear held key state (from main.c)
extern void clear_held_key(void);
bool disk_bdsk_exists2(const char *filename);

// Emulator reference (for mounting disks)
static mii_t *g_mii = NULL;
int g_disk2_slot = 6;  // Default slot for Disk II

// UI state - volatile to prevent race conditions between cores
static volatile disk_ui_state_t ui_state = DISK_UI_HIDDEN;
static volatile int selected_drive = 0;      // 0 or 1
static volatile int selected_file = 0;       // Currently highlighted file
static volatile int selected_action = 0;     // 0=Boot, 1=Insert, 2=Cancel
static volatile int scroll_offset = 0;       // For scrolling long lists
static volatile bool ui_dirty = false;       // True when UI needs redraw
static volatile bool ui_rendered = false;    // True when UI has been rendered at least once
static int list_rows = 20;                   // File rows the current layout shows
#define MAX_VISIBLE list_rows

void disk_ui_init(void) {
    ui_state = DISK_UI_HIDDEN;
    selected_drive = 0;
    selected_file = 0;
    selected_action = 0;
    scroll_offset = 0;
}

void disk_ui_init_with_emulator(mii_t *mii, int disk2_slot) {
    disk_ui_init();
    g_mii = mii;
    g_disk2_slot = disk2_slot;
    MII_DEBUG_PRINTF("Disk UI initialized with mii=%p, slot=%d\n", mii, disk2_slot);
}

extern char selected_dir[128];
static char ui_message[48];

void disk_ui_show(void) {
    if (ui_state == DISK_UI_HIDDEN) {
        ui_message[0] = '\0';
        apple_led(true);
        // Scan for disk images
        int count = disk_scan_directory(selected_dir);
        if (count < 0) {
            snprintf(ui_message, sizeof(ui_message), "Cannot read directory");
            count = 0;
        }
        printf("Found %d disk images\n", count);
        apple_led(false);

        ui_state = DISK_UI_SELECT_FILE;
        selected_drive = 0;
        selected_file = 0;
        scroll_offset = 0;
        ui_dirty = true;
        ui_rendered = false;
        MII_DEBUG_PRINTF("Disk UI: showing drive selection\n");
    }
}

void disk_ui_hide(void) {
    ui_state = DISK_UI_HIDDEN;
    ui_rendered = false;
    ui_dirty = false;
    MII_DEBUG_PRINTF("Disk UI: hidden\n");
}

void disk_ui_toggle(void) {
    if (ui_state == DISK_UI_HIDDEN) {
        disk_ui_show();
    } else {
        disk_ui_hide();
    }
}

bool __not_in_flash_func(disk_ui_is_visible)(void) {
    __dmb();
    return ui_state != DISK_UI_HIDDEN;
}

bool disk_ui_needs_redraw(void) {
    return ui_dirty || !ui_rendered;
}

int disk_ui_get_selected_drive(void) {
    return selected_drive;
}

// Show the loading screen
extern uint8_t *apple_video_ui_buffer(int *width, int *height);

void disk_ui_show_loading(void) {
    ui_state = DISK_UI_LOADING;
    ui_dirty = true;
    ui_rendered = false;
    int width, height;
    uint8_t *fb = apple_video_ui_buffer(&width, &height);
    if (fb)
        disk_ui_render(fb, width, height);
}

static bool read_only = true;
static bool bdsk_exists = false;
static bool bdsk_recreate = false;
#define has_parent_dir  (strcmp(selected_dir, "/") != 0)

static bool disk_ui_delete_selected_file(void)
{
    if (ui_state != DISK_UI_CONFIRM_DELETE)
        return false;
    int base = has_parent_dir ? 1 : 0;
    if (base && selected_file == 0)
        return false; // ".."
    int idx = selected_file - base;
    if (idx < 0 || idx >= g_disk_count)
        return false;
    disk_entry_t *e = &g_disk_list[idx];
    if (e->type == DIR_TYPE)
        return false; // директории не удаляем
    /* --- сохранить текущую позицию --- */
    int old_selected = selected_file;
    int old_scroll   = scroll_offset;
    char path[256];
    snprintf(path, sizeof(path), "%s/%s", selected_dir, e->filename);
    FRESULT fr = f_unlink(path);
    if (fr != FR_OK) {
        printf("Delete failed: %s (%d)\n", path, fr);
        snprintf(ui_message, sizeof(ui_message), "Delete failed: %s", ui_fs_error(fr));
        return false;
    }
    snprintf(ui_message, sizeof(ui_message), "File deleted");
    /* --- пересканировать --- */
    int count = disk_scan_directory(selected_dir);
    if (count < 0) {
        snprintf(ui_message, sizeof(ui_message), "Cannot refresh directory");
        count = 0;
    }

    int total = count + (has_parent_dir ? 1 : 0);

    /* --- восстановить selected_file --- */
    if (total == 0) {
        selected_file = 0;
        scroll_offset = 0;
    } else {
        if (old_selected >= total)
            selected_file = total - 1;
        else
            selected_file = old_selected;

        /* --- восстановить scroll_offset так, чтобы выделение было видно --- */
        scroll_offset = old_scroll;

        if (selected_file < scroll_offset)
            scroll_offset = selected_file;
        else if (selected_file >= scroll_offset + MAX_VISIBLE)
            scroll_offset = selected_file - MAX_VISIBLE + 1;

        if (scroll_offset < 0)
            scroll_offset = 0;
    }

    ui_dirty = true;
    return true;
}

// Handle loading complete - mount disk and perform action
static void handle_disk_loaded(void) {
    if (g_mii) {
        int preserve_state = (selected_action == 1) ? 1 : 0;  // INSERT preserves state
        if (0 == disk_mount_to_emulator(
                selected_drive,
                g_mii,
                g_disk2_slot,
                preserve_state,
                read_only,
                bdsk_recreate
            )
        ) {
            printf("Disk UI: disk mounted successfully\n");
            disk_ui_hide();
            
            if (selected_action == 0) {  // BOOT
                printf("Disk UI: resetting CPU for disk boot\n");
                mii_reset(g_mii, true);
                
                mii_bank_t *sw_bank = &g_mii->bank[MII_BANK_SW];
                mii_bank_poke(sw_bank, SWKBD, 0);
                mii_bank_poke(sw_bank, SWAKD, 0);
                clear_held_key();
                
                uint8_t sw_byte = 0;
                mii_mem_access(g_mii, SWINTCXROMOFF, &sw_byte, true, true);
                printf("Disk UI: CPU reset complete\n");
            } else {  // INSERT
                printf("Disk UI: disk inserted (no reset)\n");
                
                mii_bank_t *sw_bank = &g_mii->bank[MII_BANK_SW];
                mii_bank_poke(sw_bank, SWKBD, 0);
                mii_bank_poke(sw_bank, SWAKD, 0);
                mii_bank_poke(sw_bank, 0xc061, 0);
                mii_bank_poke(sw_bank, 0xc062, 0);
                mii_bank_poke(sw_bank, 0xc063, 0);
                clear_held_key();
            }
        } else {
            snprintf(ui_message, sizeof(ui_message), "Disk mount failed");
            ui_state = DISK_UI_SELECT_FILE;
            ui_dirty = true;
        }
    } else {
        MII_DEBUG_PRINTF("Disk UI: warning - no emulator reference, disk not mounted\n");
    }
}

static bool disk_ui_select_loaded_file(int drive)
{
    if (!g_loaded_disks[drive].loaded)
        return false;

    const char *name = g_loaded_disks[drive].filename;
    int base = has_parent_dir ? 1 : 0;

    if (strcmp(g_loaded_disks[drive].directory, selected_dir) != 0)
        return false;
    for (int i = 0; i < g_disk_count; i++) {
        if (strcmp(g_disk_list[i].filename, name) == 0) {
            selected_file = i + base;

            /* сделать элемент видимым */
            if (selected_file < scroll_offset)
                scroll_offset = selected_file;
            else if (selected_file >= scroll_offset + MAX_VISIBLE)
                scroll_offset = selected_file - MAX_VISIBLE + 1;

            if (scroll_offset < 0)
                scroll_offset = 0;

            return true;
        }
    }

    return false; // файл не найден
}

bool disk_ui_handle_key(uint8_t key) {
    if (ui_state == DISK_UI_HIDDEN || ui_state == DISK_UI_LOADING) {
        return false;
    }
    
    MII_DEBUG_PRINTF("Disk UI key: 0x%02X in state %d\n", key, ui_state);
    
    ui_message[0] = '\0';
    ui_dirty = true;
    bool handled = false;
    int total_items = g_disk_count + (has_parent_dir ? 1 : 0);

    if (ui_state == DISK_UI_CONFIRM_DELETE) {
        if (key == 'Y' || key == 'y')
            disk_ui_delete_selected_file();
        if (key == 'Y' || key == 'y' || key == 'N' || key == 'n' || key == 0x1b) {
            ui_state = DISK_UI_SELECT_FILE;
            ui_dirty = true;
        }
        return true;
    }
    
    switch (key) {
        case 0x1B:  // Escape
            if (ui_state == DISK_UI_SELECT_FILE) {
                disk_ui_hide();
            } else if (ui_state == DISK_UI_SELECT_ACTION) {
                ui_state = DISK_UI_SELECT_FILE;
                ui_dirty = true;
            } else {
                disk_ui_hide();
            }
            handled = true;
            break;
            
        case 0x0D:  // Enter
            if (ui_state == DISK_UI_SELECT_DRIVE) {
                // Proceed to file selection
                ui_state = DISK_UI_SELECT_FILE;
                /* попытаться перейти к уже загруженному диску */
                if (!disk_ui_select_loaded_file(selected_drive)) {
                    selected_file = 0;
                    scroll_offset = 0;
                }
                ui_dirty = true;
                MII_DEBUG_PRINTF("Disk UI: selecting file for drive %d\n", selected_drive + 1);
                handled = true;
                break;
            }
            if (ui_state == DISK_UI_SELECT_FILE) {

                // --- virtual ".." ---
                if (has_parent_dir && selected_file == 0) {
                    // go to parent directory
                    char parent[sizeof(selected_dir)];
                    snprintf(parent, sizeof(parent), "%s", selected_dir);
                    char *slash = strrchr(parent, '/');
                    if (slash && slash != parent) {
                        *slash = '\0';
                    } else {
                        strcpy(parent, "/");
                    }
                    int count = disk_scan_directory(parent);
                    if (count < 0) {
                        snprintf(ui_message, sizeof(ui_message), "Cannot read directory");
                        disk_scan_directory(selected_dir);
                    } else {
                        snprintf(selected_dir, sizeof(selected_dir), "%s", parent);
                    }
                    selected_file = 0;
                    scroll_offset = 0;
                    ui_dirty = true;
                    handled = true;
                    break;
                }
                // --- real entry ---
                int base = has_parent_dir ? 1 : 0;
                int idx = selected_file - base;
                if (idx >= 0 && idx < g_disk_count) {
                    if (g_disk_list[idx].type == DIR_TYPE) {
                        // enter directory
                        size_t needed = strlen(selected_dir) + strlen(g_disk_list[idx].filename) + 2;
                        if (needed > sizeof(selected_dir)) {
                            snprintf(ui_message, sizeof(ui_message), "Directory path too long");
                            ui_dirty = true;
                            handled = true;
                            break;
                        }
                        char child[sizeof(selected_dir)];
                        if (strcmp(selected_dir, "/") == 0) {
                            snprintf(child, sizeof(child),
                                    "/%s", g_disk_list[idx].filename);
                        } else {
                            snprintf(child, sizeof(child), "%s/%s",
                                     selected_dir, g_disk_list[idx].filename);
                        }
                        int count = disk_scan_directory(child);
                        if (count < 0) {
                            snprintf(ui_message, sizeof(ui_message), "Cannot read directory");
                            disk_scan_directory(selected_dir);
                        } else {
                            snprintf(selected_dir, sizeof(selected_dir), "%s", child);
                        }

                        selected_file = 0;
                        scroll_offset = 0;
                        ui_dirty = true;
                    } else if (g_disk_list[idx].type != DISK_TYPE_UNKNOWN) {
                        // file -> action menu
                        ui_state = DISK_UI_SELECT_ACTION;
                        /// read current prefereces for this drive, may be overriden later
                        read_only = !g_loaded_disks[selected_drive].write_back;
                        selected_action = 0;
                        ui_dirty = true;
                        MII_DEBUG_PRINTF("Disk UI: selecting action for file %d\n", selected_file);
                        int base = has_parent_dir ? 1 : 0;
                        disk_entry_t *entry = &g_disk_list[selected_file - base];
                        bdsk_exists = disk_bdsk_exists2( entry->filename );
                        bdsk_recreate = false;  /* never carried over from another disk */
                    } else {
                        snprintf(ui_message, sizeof(ui_message), "Not a disk image");
                        ui_dirty = true;
                    }
                }
                handled = true;
                break;
                // Proceed to action selection
            }
            if (ui_state == DISK_UI_SELECT_ACTION) {
                if (selected_action == 2) {  // Cancel
                    ui_state = DISK_UI_SELECT_FILE;
                    ui_dirty = true;
                } else {
                    // Boot or Insert - show loading screen and load disk
                    MII_DEBUG_PRINTF("Disk UI: loading disk %d to drive %d (%s)\n", 
                           selected_file, selected_drive + 1,
                           selected_action == 0 ? "BOOT" : "INSERT");
                    
                    disk_ui_show_loading();
                    int base = has_parent_dir ? 1 : 0;
                    if (disk_load_image(selected_drive, selected_file - base, !read_only) == 0) {
                        handle_disk_loaded();
                    } else {
                        // Failed to load - go back to file selection
                        ui_state = DISK_UI_SELECT_FILE;
                        snprintf(ui_message, sizeof(ui_message), "Disk load failed");
                        ui_dirty = true;
                    }
                }
            }
            handled = true;
            break;
            
        case 0xFD:  // Page Up
            if (ui_state == DISK_UI_SELECT_FILE && total_items > 0) {
                int step = MAX_VISIBLE / 2;
                if (selected_file > 0) {
                    selected_file = (selected_file > step) ? (selected_file - step) : 0;

                    if (selected_file < scroll_offset) {
                        scroll_offset = selected_file;
                    }
                    ui_dirty = true;
                }
                handled = true;
            }
            break;
        case 0xFE:  // Page Down
            if (ui_state == DISK_UI_SELECT_FILE && total_items > 0) {
                int step = MAX_VISIBLE / 2;
                if (selected_file < total_items - 1) {
                    int max_idx = total_items - 1;
                    selected_file = (selected_file + step < max_idx) ? (selected_file + step) : max_idx;

                    if (selected_file >= scroll_offset + MAX_VISIBLE) {
                        scroll_offset = selected_file - MAX_VISIBLE + 1;
                    }
                    ui_dirty = true;
                }
                handled = true;
            }
            break;

        case 0x08:  // Left arrow / backspace
        case 0x0B:  // Up arrow
            if (ui_state == DISK_UI_SELECT_DRIVE) {
                // Wrap around: 0 -> 1, 1 -> 0
                selected_drive = 1 - selected_drive;
                ui_dirty = true;
            } else if (ui_state == DISK_UI_SELECT_FILE) {
                if (total_items > 0) {
                    if (selected_file > 0) {
                        selected_file--;
                    } else {
                        // Wrap to last item
                        selected_file = total_items - 1;
                        scroll_offset = (total_items > MAX_VISIBLE) ? total_items - MAX_VISIBLE : 0;
                    }
                    if (selected_file < scroll_offset) {
                        scroll_offset = selected_file;
                    }
                    ui_dirty = true;
                }
            } else if (ui_state == DISK_UI_SELECT_ACTION) {
                if (selected_action > 0) {
                    selected_action--;
                } else {
                    selected_action = 2;  // Wrap to Cancel
                }
                ui_dirty = true;
            }
            handled = true;
            break;
            
        case 0x15:  // Right arrow
        case 0x0A:  // Down arrow
            if (ui_state == DISK_UI_SELECT_DRIVE) {
                // Wrap around: 0 -> 1, 1 -> 0
                selected_drive = 1 - selected_drive;
                ui_dirty = true;
            } else if (ui_state == DISK_UI_SELECT_FILE) {
                if (total_items > 0) {
                    if (selected_file < total_items - 1) {
                        selected_file++;
                    } else {
                        // Wrap to first item
                        selected_file = 0;
                        scroll_offset = 0;
                    }
                    if (selected_file >= scroll_offset + MAX_VISIBLE) {
                        scroll_offset = selected_file - MAX_VISIBLE + 1;
                    }
                    ui_dirty = true;
                }
            } else if (ui_state == DISK_UI_SELECT_ACTION) {
                if (selected_action < 2) {
                    selected_action++;
                } else {
                    selected_action = 0;  // Wrap to Boot
                }
                ui_dirty = true;
            }
            handled = true;
            break;

        case ' ':  // Space = toggle Read-Only
            if (ui_state == DISK_UI_SELECT_ACTION) {
                read_only = !read_only;
                ui_dirty = true;
                handled = true;
            }
            break;

        case 'E':
        case 'e':
            if (ui_state == DISK_UI_SELECT_FILE) {
                int drive = selected_drive;
                if (!g_loaded_disks[drive].loaded)
                    snprintf(ui_message, sizeof(ui_message), "Drive %d is empty", drive + 1);
                else if (disk_eject_from_emulator(drive, g_mii, g_disk2_slot) == 0) {
                    disk_unload_image(drive);
                    snprintf(ui_message, sizeof(ui_message), "Drive %d ejected", drive + 1);
                } else
                    snprintf(ui_message, sizeof(ui_message), "Eject failed: write error");
                ui_dirty = true;
                handled = true;
            }
            break;

        case 'D':  // D = toggle bdsk_recreate
            if (ui_state == DISK_UI_SELECT_DRIVE) {
                int drive = selected_drive;
                if (g_loaded_disks[drive].loaded) {
                    // eject from emulator (flush + clear floppy)
                    if (disk_eject_from_emulator(drive, g_mii, g_disk2_slot) == 0)
                        disk_unload_image(drive);
                    else
                        snprintf(ui_message, sizeof(ui_message), "Eject failed: write error");
                    ui_dirty = true;
                }
                handled = true;
                break;
            }
            if (ui_state == DISK_UI_SELECT_ACTION) {
                bdsk_recreate = !bdsk_recreate;
                ui_dirty = true;
                handled = true;
                break;
            }
            if (ui_state == DISK_UI_SELECT_FILE) {
                int idx = selected_file - (has_parent_dir ? 1 : 0);
                if (idx >= 0 && idx < g_disk_count && g_disk_list[idx].type != DIR_TYPE) {
                    if (disk_image_in_use(selected_dir, g_disk_list[idx].filename, -1))
                        snprintf(ui_message, sizeof(ui_message), "Eject disk before deleting");
                    else
                        ui_state = DISK_UI_CONFIRM_DELETE;
                    ui_dirty = true;
                }
                handled = true;
                break;
            }
        case '1':
            if (ui_state == DISK_UI_SELECT_FILE) {
                selected_drive = 0;
                ui_dirty = true;
                return true;
            }
            if (ui_state == DISK_UI_SELECT_DRIVE) {
                selected_drive = 0;
                ui_state = DISK_UI_SELECT_FILE;
                selected_file = 0;
                scroll_offset = 0;
                ui_dirty = true;
            }
            handled = true;
            break;
            
        case '2':
            if (ui_state == DISK_UI_SELECT_FILE) {
                selected_drive = 1;
                ui_dirty = true;
                return true;
            }
            if (ui_state == DISK_UI_SELECT_DRIVE) {
                selected_drive = 1;
                ui_state = DISK_UI_SELECT_FILE;
                selected_file = 0;
                scroll_offset = 0;
                ui_dirty = true;
            }
            handled = true;
            break;
    }
    
    return handled;
}


static const char *type_label(disk_type_t type)
{
    switch (type) {
    case DISK_TYPE_DSK: return "DSK";
    case DISK_TYPE_NIB: return "NIB";
    case DISK_TYPE_WOZ: return "WOZ";
    case DISK_TYPE_BDSK: return "BDSK";
    case DIR_TYPE: return "Folder";
    default: return "";
    }
}

static int mounted_drive(const char *name)
{
    for (int d = 0; d < 2; d++)
        if (g_loaded_disks[d].loaded && !strcmp(g_loaded_disks[d].directory, selected_dir) &&
            !strcmp(g_loaded_disks[d].filename, name))
            return d;
    return -1;
}

static bool message_is_error(void)
{
    return strstr(ui_message, "fail") || strstr(ui_message, "Cannot") ||
           strstr(ui_message, "Not ") || strstr(ui_message, "too long") ||
           strstr(ui_message, "before");
}

static void draw_file_list(int x, int y, int w, int h)
{
    int base = has_parent_dir ? 1 : 0;
    int total = g_disk_count + base;
    int top = ui_window(x, y, w, h, "Disk Images", ui_state == DISK_UI_SELECT_FILE);
    /* path field */
    ui_fill(x + 8, top + 6, w - 16, 16, UI_WHITE);
    ui_frame(x + 8, top + 6, w - 16, 16, UI_BLACK);
    ui_icon(x + 12, top + 8, UI_ICON_FOLDER, UI_BLACK);
    ui_text_fit(x + 30, top + 10, selected_dir, w - 46, UI_BLACK);

    int list_y = top + 28, list_h = y + h - 8 - list_y;
    int row_h = 18;
    list_rows = (list_h - 2) / row_h;
    if (list_rows < 1) list_rows = 1;
    if (selected_file >= total) selected_file = total > 0 ? total - 1 : 0;
    if (selected_file < scroll_offset) scroll_offset = selected_file;
    if (selected_file >= scroll_offset + list_rows) scroll_offset = selected_file - list_rows + 1;
    if (scroll_offset > 0 && scroll_offset > total - list_rows)
        scroll_offset = total > list_rows ? total - list_rows : 0;

    ui_fill(x + 8, list_y, w - 16, list_h, UI_WHITE);
    ui_frame(x + 8, list_y, w - 16, list_h, UI_BLACK);
    bool scrolling = total > list_rows;
    int row_w = w - 18 - (scrolling ? 15 : 0);
    bool wide = w >= 300;
    if (total == 0)
        ui_text(x + 16, list_y + 8, "No disk images in this folder", UI_GREY5);
    for (int i = 0; i < list_rows; i++) {
        int item = scroll_offset + i;
        if (item >= total) break;
        int ry = list_y + 1 + i * row_h;
        bool sel = item == selected_file;
        if (sel)
            ui_fill(x + 9, ry, row_w, row_h, ui_state == DISK_UI_SELECT_FILE ? UI_ACCENT : UI_ACCENT_LT);
        uint8_t fg = sel && ui_state == DISK_UI_SELECT_FILE ? UI_WHITE : UI_BLACK;
        uint8_t dim = sel && ui_state == DISK_UI_SELECT_FILE ? UI_ACCENT_LT : UI_GREY5;
        if (base && item == 0) {
            ui_icon(x + 14, ry + 3, UI_ICON_PARENT, fg);
            ui_text(x + 32, ry + 5, "..", fg);
            if (wide) ui_text_right(x + 9 + row_w - 6, ry + 5, "Up", dim);
            continue;
        }
        const disk_entry_t *e = &g_disk_list[item - base];
        ui_icon(x + 14, ry + 3, e->type == DIR_TYPE ? UI_ICON_FOLDER : UI_ICON_DISK, fg);
        int right = x + 9 + row_w - 6;
        char info[24] = "";
        if (wide && e->type != DIR_TYPE)
            snprintf(info, sizeof(info), "%s %4luK", type_label(e->type), (unsigned long)((e->size + 1023) / 1024));
        else if (wide)
            snprintf(info, sizeof(info), "%s", type_label(e->type));
        int info_w = info[0] ? ui_text_width(info) + 10 : 0;
        int drive = e->type == DIR_TYPE ? -1 : mounted_drive(e->filename);
        if (drive >= 0) {
            char badge[4] = {'D', (char)('1' + drive), 0};
            int bx = right - info_w - 18;
            ui_fill(bx, ry + 3, 16, 12, sel ? UI_WHITE : UI_OK);
            ui_text(bx + 2, ry + 5, badge, sel ? UI_ACCENT : UI_WHITE);
            info_w += 22;
        }
        ui_text_fit(x + 32, ry + 5, e->filename, right - info_w - x - 32, fg);
        if (info[0]) ui_text_right(right, ry + 5, info, dim);
    }
    if (scrolling)
        ui_scrollbar(x + w - 23, list_y, 15, list_h, total, list_rows, scroll_offset);
}

static void draw_drives(int x, int y, int w, int h)
{
    int top = ui_window(x, y, w, h, "Drives", false);
    for (int d = 0; d < 2; d++) {
        int dy = top + 6 + d * 50;
        bool target = d == selected_drive;
        if (target) {
            ui_fill(x + 6, dy, w - 12, 46, UI_ACCENT_LT);
            ui_frame(x + 6, dy, w - 12, 46, UI_ACCENT);
        }
        ui_icon(x + 12, dy + 6, UI_ICON_DRIVE, UI_BLACK);
        char label[16];
        snprintf(label, sizeof(label), "Drive %d", d + 1);
        ui_text_bold(x + 30, dy + 8, label, UI_BLACK);
        if (target) ui_text_right(x + w - 12, dy + 8, "TARGET", UI_ACCENT);
        const loaded_disk_t *disk = &g_loaded_disks[d];
        if (disk->loaded) {
            ui_text_fit(x + 30, dy + 21, disk->filename, w - 42, UI_BLACK);
            ui_text(x + 30, dy + 33, disk->write_back ? "Writable" : "Write-protected",
                    disk->write_back ? UI_OK : UI_WARN);
        } else {
            ui_text(x + 30, dy + 21, "Empty", UI_GREY5);
        }
    }
}

static void draw_keys(int x, int y, int w, int h)
{
    static const char *const keys[][2] = {
        {"Enter", "Open / mount"}, {"1  2", "Target drive"}, {"E", "Eject target"},
        {"D", "Delete file"}, {"PgUp PgDn", "Scroll"}, {"Esc  F11", "Close"},
    };
    int top = ui_window(x, y, w, h, "Keys", false);
    for (unsigned i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        int ky = top + 8 + (int)i * 16;
        ui_text(x + 10, ky, keys[i][0], UI_ACCENT);
        ui_text(x + 76, ky, keys[i][1], UI_BLACK);
    }
    int sy = y + h - 30;
    ui_fill(x + 6, sy - 6, w - 12, 1, UI_GREY3);
    if (ui_message[0]) {
        bool err = message_is_error();
        ui_icon(x + 10, sy, err ? UI_ICON_WARNING : UI_ICON_INFO, UI_BLACK);
        ui_text_fit(x + 28, sy + 2, ui_message, w - 38, err ? UI_FAIL : UI_OK);
    } else {
        char line[32];
        snprintf(line, sizeof(line), "%d item%s", g_disk_count, g_disk_count == 1 ? "" : "s");
        ui_text(x + 10, sy + 2, line, UI_GREY5);
    }
}

static void draw_dialog_frame(int w, int h, const char *title, int *x, int *y, int *top)
{
    *x = (ui_width() - w) / 2;
    *y = (ui_height() - h) / 2;
    *top = ui_window(*x, *y, w, h, title, true);
}

static void draw_action_dialog(void)
{
    int base = has_parent_dir ? 1 : 0;
    int idx = selected_file - base;
    if (idx < 0 || idx >= g_disk_count) return;
    const disk_entry_t *e = &g_disk_list[idx];
    int w = ui_width() >= 480 ? 380 : 300, h = bdsk_exists ? 172 : 154;
    int x, y, top;
    char title[24];
    snprintf(title, sizeof(title), "Mount in Drive %d", selected_drive + 1);
    draw_dialog_frame(w, h, title, &x, &y, &top);
    ui_icon(x + 14, top + 12, UI_ICON_DISK, UI_BLACK);
    ui_text_fit(x + 34, top + 10, e->filename, w - 48, UI_BLACK);
    ui_text_fit(x + 35, top + 10, e->filename, w - 49, UI_BLACK);
    char info[40];
    snprintf(info, sizeof(info), "%s image, %lu KB", type_label(e->type), (unsigned long)((e->size + 1023) / 1024));
    ui_text(x + 34, top + 22, info, UI_GREY5);
    int cy = top + 42;
    ui_checkbox(x + 16, cy, read_only, "Write-protect disk   (Space)");
    if (bdsk_exists) {
        cy += 18;
        ui_checkbox(x + 16, cy, bdsk_recreate, "Rebuild disk cache   (D)");
    }
    static const char *const labels[] = {"Boot", "Insert", "Cancel"};
    int bw = (w - 32 - 2 * 12) / 3, by = y + h - 36;
    for (int i = 0; i < 3; i++)
        ui_button(x + 16 + i * (bw + 12), by, bw, 22, labels[i], selected_action == i, true);
    ui_text(x + 16, by - 18, selected_action == 0 ? "Insert the disk and restart the Apple II" :
            selected_action == 1 ? "Swap the disk, keep the program running" : "Back to the file list",
            UI_GREY5);
}

static void draw_delete_dialog(void)
{
    int idx = selected_file - (has_parent_dir ? 1 : 0);
    if (idx < 0 || idx >= g_disk_count) return;
    int w = ui_width() >= 480 ? 360 : 300, h = 124, x, y, top;
    draw_dialog_frame(w, h, "Delete File", &x, &y, &top);
    ui_icon(x + 16, top + 12, UI_ICON_WARNING, UI_BLACK);
    ui_text_bold(x + 38, top + 10, "Delete this file from the SD card?", UI_BLACK);
    ui_text_fit(x + 38, top + 26, g_disk_list[idx].filename, w - 52, UI_GREY5);
    ui_text(x + 38, top + 40, "This cannot be undone.", UI_FAIL);
    int bw = 110, by = y + h - 34;
    ui_button(x + w - 16 - 2 * bw - 12, by, bw, 22, "Delete  (Y)", false, true);
    ui_button(x + w - 16 - bw, by, bw, 22, "Cancel  (N)", true, true);
}

static void draw_loading_dialog(void)
{
    int w = 300, h = 96, x, y, top;
    draw_dialog_frame(w, h, "Loading", &x, &y, &top);
    ui_icon(x + 16, top + 12, UI_ICON_DISK, UI_BLACK);
    ui_text_bold(x + 38, top + 10, "Reading disk image...", UI_BLACK);
    int idx = selected_file - (has_parent_dir ? 1 : 0);
    if (idx >= 0 && idx < g_disk_count)
        ui_text_fit(x + 38, top + 24, g_disk_list[idx].filename, w - 52, UI_GREY5);
    int bx = x + 16, by = y + h - 24, bw = w - 32;
    ui_fill(bx, by, bw, 12, UI_WHITE);
    ui_frame(bx, by, bw, 12, UI_BLACK);
    for (int i = 0; i < bw - 4; i += 12)
        ui_fill(bx + 2 + i, by + 2, i + 6 < bw - 4 ? 6 : bw - 4 - i, 8, UI_ACCENT);
}

void disk_ui_render(uint8_t *framebuffer, int width, int height)
{
    disk_ui_state_t state = ui_state;
    if (state == DISK_UI_HIDDEN || !framebuffer)
        return;
    ui_bind(framebuffer, width, height);
    bool wide = width >= 480;
    ui_desktop(0, wide ? "FRANK Apple //e  -  github.com/rh1tech/frank-apple" : NULL);
    if (wide) {
        draw_file_list(12, 30, 412, 424);
        draw_drives(436, 30, 192, 132);
        draw_keys(436, 174, 192, 280);
    } else {
        draw_file_list(4, 22, width - 10, height - 38);
        char line[48];
        if (ui_message[0])
            snprintf(line, sizeof(line), "%s", ui_message);
        else
            snprintf(line, sizeof(line), "Drive %d  1/2:drive E:eject D:del", selected_drive + 1);
        ui_text_fit(6, height - 11, line, width - 12, ui_message[0] && message_is_error() ? UI_FAIL_LT : UI_WHITE);
    }
    if (state == DISK_UI_SELECT_ACTION)
        draw_action_dialog();
    else if (state == DISK_UI_CONFIRM_DELETE)
        draw_delete_dialog();
    else if (state == DISK_UI_LOADING)
        draw_loading_dialog();
    ui_dirty = false;
    ui_rendered = true;
}
