#include "apple_io.h"
#include "frank/input.h"

#include <string.h>

static uint8_t modifiers;
static bool delete_down, turbo, speed_overlay;
static bool keypad[10];
static uint8_t translated[256];

/* While a menu is shown the keys go to its queue as they come (HID usages,
 * ui_hal_pico.c), not to the Apple. */
static bool ui_mode;
static struct { uint8_t hid; bool down; } ui_q[32];
static uint8_t ui_w, ui_r;
static uint8_t tap_hid, tap_polls;   /* the console's apple-key, let go after a few polls */

static void ui_push(uint8_t hid, bool down)
{
    if ((uint8_t)(ui_w - ui_r) >= 32) return;
    ui_q[ui_w % 32].hid = hid;
    ui_q[ui_w++ % 32].down = down;
}

/* On either side nothing is held: a key's release may go to the other */
void apple_input_set_ui_mode(bool on)
{
    ui_mode = on;
    ui_r = ui_w = 0;
    tap_polls = 0;
    modifiers = 0;
    delete_down = false;
    memset(keypad, 0, sizeof(keypad));
    memset(translated, 0, sizeof(translated));
}

void apple_input_ui_poll(void)
{
    if (tap_polls && !--tap_polls) ui_push(tap_hid, false);
    frank_input_poll();
    frank_key_t ev;
    while (frank_input_key(&ev)) ui_push(ev.key, ev.down);
    int dx, dy, wheel;
    uint8_t buttons;
    (void)frank_input_mouse(&dx, &dy, &wheel, &buttons);   /* moved over a menu */
}

bool apple_input_ui_key(uint8_t *hid, bool *down)
{
    if (ui_r == ui_w) return false;
    *hid = ui_q[ui_r % 32].hid;
    *down = ui_q[ui_r++ % 32].down;
    return true;
}

void apple_input_ui_tap(uint8_t hid)
{
    if (!ui_mode) return;
    if (tap_polls) ui_push(tap_hid, false);
    ui_push(hid, true);
    tap_hid = hid;
    tap_polls = 3;
}

void ps2kbd_init(void) { frank_input_init(); }
void ps2kbd_tick(void) { frank_input_poll(); }
uint8_t ps2kbd_get_modifiers(void) { return modifiers; }
bool ps2kbd_is_turbo(void) { return turbo; }
bool ps2kbd_is_show_speed(void) { return speed_overlay; }
bool ps2kbd_is_reset_combo(void)
{
    return delete_down && (modifiers & 0x11) && (modifiers & 0x44);
}

uint32_t ps2kbd_get_numpad_state(void)
{
    uint32_t result = 0;
    if (keypad[7] || keypad[8] || keypad[9]) result |= DPAD_UP;
    if (keypad[1] || keypad[2] || keypad[3] || keypad[5]) result |= DPAD_DOWN;
    if (keypad[1] || keypad[4] || keypad[7]) result |= DPAD_LEFT;
    if (keypad[3] || keypad[6] || keypad[9]) result |= DPAD_RIGHT;
    if (keypad[0]) result |= DPAD_START;
    if (modifiers & 0x11) result |= DPAD_A;
    if (modifiers & 0x44) result |= DPAD_B;
    return result;
}

uint32_t apple_input_pad(void)
{
    uint32_t pad = frank_input_pad(0), result = 0;
    if (pad & FRANK_PAD_UP) result |= DPAD_UP;
    if (pad & FRANK_PAD_DOWN) result |= DPAD_DOWN;
    if (pad & FRANK_PAD_LEFT) result |= DPAD_LEFT;
    if (pad & FRANK_PAD_RIGHT) result |= DPAD_RIGHT;
    if (pad & FRANK_PAD_SOUTH) result |= DPAD_A;
    if (pad & FRANK_PAD_EAST) result |= DPAD_B;
    if (pad & FRANK_PAD_START) result |= DPAD_START;
    if (pad & FRANK_PAD_SELECT) result |= DPAD_SELECT;
    if (pad & FRANK_PAD_HOME) result |= DPAD_HOME;
    return result;
}

static uint8_t apple_key(uint8_t code, uint8_t mods)
{
    bool shift = (mods & 0x22) != 0;
    if (code >= 0x04 && code <= 0x1d)
        return (mods & 0x11) ? code - 3 : 'A' + code - 4;
    if (code >= 0x1e && code <= 0x27)
        return (shift ? "!@#$%^&*()" : "1234567890")[code - 0x1e];
    if (code >= 0x3a && code <= 0x45)
        return 0xf1 + code - 0x3a;
    switch (code) {
    case 0x28: case 0x58: return 0x0d;
    case 0x29: return 0x1b;
    case 0x2a: case 0x50: return 0x08;
    case 0x2b: return 0x09;
    case 0x2c: return ' ';
    case 0x2d: return shift ? '_' : '-';
    case 0x2e: return shift ? '+' : '=';
    case 0x2f: return shift ? '{' : '[';
    case 0x30: return shift ? '}' : ']';
    case 0x31: return shift ? '|' : '\\';
    case 0x33: return shift ? ':' : ';';
    case 0x34: return shift ? '"' : '\'';
    case 0x35: return shift ? '~' : '`';
    case 0x36: return shift ? '<' : ',';
    case 0x37: return shift ? '>' : '.';
    case 0x38: return shift ? '?' : '/';
    case 0x4b: return 0xfd;
    case 0x4e: return 0xfe;
    case 0x4f: return 0x15;
    case 0x51: return 0x0a;
    case 0x52: return 0x0b;
    default: return 0;
    }
}

int ps2kbd_get_key(int *pressed, unsigned char *key)
{
    frank_key_t ev;
    while (frank_input_key(&ev)) {
        modifiers = ev.modifiers;
        if (ev.key == 0x4c) { delete_down = ev.down; continue; }
        if (ev.key == 0x42) { if (ev.down) speed_overlay = !speed_overlay; continue; }
        if (ev.key == 0x47) { if (ev.down) turbo = !turbo; continue; }
        if (ev.key >= 0x59 && ev.key <= 0x62) {
            unsigned n = ev.key == 0x62 ? 0 : ev.key - 0x58;
            keypad[n] = ev.down;
            continue;
        }
        if (ev.down)
            translated[ev.key] = apple_key(ev.key, ev.modifiers);
        uint8_t value = translated[ev.key];
        if (!ev.down)
            translated[ev.key] = 0;
        if (value) {
            *pressed = ev.down;
            *key = value;
            return 1;
        }
    }
    return 0;
}
