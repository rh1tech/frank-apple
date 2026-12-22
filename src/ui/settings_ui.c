/*
 * frank-apple — the settings screen (see settings_ui.h)
 *
 *   header    0..51    the logo
 *   title     52..91   SETTINGS
 *   left      14..204  the categories
 *   right     230..615 the category's items, scrolled; under them the help
 *   footer    428..479 the buttons
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "settings_ui.h"

#include <stdio.h>
#include <string.h>

#include "browser_view.h"
#include "ui_core.h"

#define CAT_X 24
#define CAT_W 180
#define TOP_Y 100
#define CAT_H 30
#define ITEM_X 230
#define ITEM_W (640 - 24 - ITEM_X)
#define ITEM_H 30
#define ROWS 9
#define HELP_Y 392
#define BODY_RECT 0, BV_HEADER_H, 640, UI_FOOTER_Y - BV_HEADER_H
#define MAX_ROWS 48

static const settings_ui_ctx_t *ctx;
static int cat, item, item_top;
static bool focus_items;
static const si_item_t *capturing;

/* ---- the model ---- */

static int ncats_shown(const si_cat_t **out) {
    int c = 0;
    for (int i = 0; i < ctx->ncats; i++)
        if (!ctx->cats[i].visible || ctx->cats[i].visible()) out[c++] = &ctx->cats[i];
    return c;
}

static int rows_of(const si_cat_t *c, const si_item_t **out) {
    int n = 0;
    for (int i = 0; i < c->n && n < MAX_ROWS; i++)
        if (!c->items[i].visible || c->items[i].visible()) out[n++] = &c->items[i];
    return n;
}

static int get(const si_item_t *it) { return it->get ? it->get() : it->var ? *it->var : 0; }

static void put(const si_item_t *it, int v) {
    if (it->set) it->set(v);
    else if (it->var) *it->var = v;
}

static void step(const si_item_t *it, int d) {
    const int v = get(it);
    if (it->kind == SI_INT) {
        int nv = v + d;
        if (nv < it->lo) nv = it->lo;
        if (nv > it->hi) nv = it->hi;
        if (nv != v) put(it, nv);
    } else if (it->kind == SI_BOOL) {
        put(it, !v);
    } else if (it->kind == SI_RADIO) {
        const int span = it->hi - it->lo + 1;
        int nv = v;
        for (int k = 0; k < span; k++) {   /* the next value the board has */
            nv = it->lo + ((nv - it->lo + d) % span + span) % span;
            if (!it->opt_ok || it->opt_ok(nv)) break;
        }
        put(it, nv);
    }
}

/* ---- drawing ---- */

static void draw_value(const si_item_t *it, int y, bool chosen) {
    const int rx = ITEM_X + ITEM_W;
    const uint8_t ramp = chosen ? RAMP_ONSEL : RAMP_TEXT;
    char buf[48];
    const char *v = NULL;
    switch (it->kind) {
    case SI_BOOL: v = get(it) ? "On" : "Off"; break;
    case SI_RADIO: {
        const int k = get(it) - it->lo;
        v = k >= 0 && k <= it->hi - it->lo ? it->opts[k] : "?";
        break;
    }
    case SI_INT:
        if (it->hi - it->lo <= 16 && it->lo >= 0) {   /* a bar of segments: a volume meter */
            const int n = it->hi, seg = n > 10 ? 8 : 12, gap = 3;
            int x = rx - n * (seg + gap) + gap;
            for (int i = 0; i < n; i++) {
                const bool on = i < get(it);
                const uint8_t c = on ? (chosen ? C_BAR : C_ACCENT) : (chosen ? C_ACCENT_DARK : C_DIVIDER);
                gfx_fill(x + i * (seg + gap), y + 10, seg, 12, c);
            }
            snprintf(buf, sizeof buf, "%d", get(it));
            text_draw(&font_bold, x - 12 - text_width(&font_bold, buf, -1), y + 21, buf, ramp);
            return;
        }
        snprintf(buf, sizeof buf, "%d", get(it));
        v = buf;
        break;
    case SI_KEY:
        if (capturing == it) {
            v = "Press a key";
        } else {
            ui_keycap(rx, y + 2, ctx->key_name(get(it)), true, chosen ? RAMP_CHROME : RAMP_CARD,
                      chosen ? RAMP_ONSEL : RAMP_ONCARD);
            return;
        }
        break;
    case SI_ACTION: v = "\xE2\x96\xB6"; break;
    case SI_INFO:
        v = it->text ? it->text() : "";
        text_draw(&font_bold, rx - text_width(&font_bold, v, -1), y + 21, v, chosen ? ramp : RAMP_MUTED);
        return;
    }
    if (chosen && (it->kind == SI_RADIO || it->kind == SI_BOOL || it->kind == SI_INT)) {   /* ◀ value ▶ */
        const int aw = text_width(&font_bold, "\xE2\x96\xB6", -1);
        text_draw(&font_bold, rx - aw, y + 21, "\xE2\x96\xB6", ramp);
        const int x = rx - aw - 10 - text_width(&font_bold, v, -1);
        text_draw(&font_bold, x, y + 21, v, ramp);
        text_draw(&font_bold, x - 10 - aw, y + 21, "\xE2\x97\x80", ramp);
    } else {
        text_draw(&font_bold, rx - text_width(&font_bold, v, -1), y + 21, v, ramp);
    }
}

static void draw_body(void) {
    gfx_target(ui_back);
    ui_back_restore(BODY_RECT);
    static const uint8_t accent_rows[PIX_H] = {RAMP_ACCENT + 15, RAMP_ACCENT + 15, RAMP_ACCENT + 15,
                                               RAMP_ACCENT + 14, RAMP_ACCENT + 13, RAMP_ACCENT + 12,
                                               RAMP_ACCENT + 11};
    pix_draw(BV_LOGO_X, 66, "SETTINGS", 2, 0, accent_rows, C_BLACK);

    const si_cat_t *cats[32];
    const int nc = ncats_shown(cats);
    if (cat >= nc) cat = 0;
    for (int i = 0; i < nc; i++) {
        const int y = TOP_Y + i * CAT_H;
        uint8_t ramp = RAMP_TEXT;
        if (i == cat) {
            gfx_round_rect(CAT_X - 10, y, CAT_W, CAT_H - 4, 8, focus_items ? RAMP_CARD : RAMP_ACCENT);
            ramp = focus_items ? RAMP_ONCARD : RAMP_ONSEL;
        }
        text_draw(&font_bold, CAT_X, y + 18, cats[i]->name, ramp);
    }
    gfx_fill(ITEM_X - 24, TOP_Y, 1, HELP_Y - TOP_Y + 20, C_DIVIDER);

    const si_item_t *rows[MAX_ROWS];
    const int n = rows_of(cats[cat], rows);
    if (item >= n) item = n ? n - 1 : 0;
    if (item < item_top) item_top = item;
    if (item >= item_top + ROWS) item_top = item - ROWS + 1;
    for (int r = 0; r < ROWS && item_top + r < n; r++) {
        const int i = item_top + r;
        const si_item_t *it = rows[i];
        const int y = TOP_Y + r * ITEM_H;
        const bool chosen = focus_items && i == item;
        if (chosen) gfx_round_rect(ITEM_X - 10, y, ITEM_W + 20, ITEM_H - 4, 8, RAMP_ACCENT);
        text_draw_fit(&font_body, ITEM_X, y + 18, ITEM_W - 150, it->label, chosen ? RAMP_ONSEL : RAMP_TEXT);
        draw_value(it, y - 2, chosen);
    }
    if (n > ROWS) {   /* the scroll bar, in the gap right of the items */
        const int ty = TOP_Y, th = ROWS * ITEM_H - 4, tx = 640 - 8;
        gfx_fill(tx, ty, 2, th, C_DIVIDER);
        int h = th * ROWS / n;
        if (h < 16) h = 16;
        gfx_fill(tx, ty + (th - h) * item_top / (n - ROWS), 2, h, C_GREY_MID);
    }

    if (focus_items && n && rows[item]->help)
        text_draw_wrap(&font_small, ITEM_X, HELP_Y + 4, ITEM_W, 16, 2, rows[item]->help, RAMP_MUTED, true);

    ui_back_restore(BV_FOOTER_RECT);
    int x = 24;
    const int fy = UI_FOOTER_Y + 13;
    if (capturing) {
        x = ui_hint(x, fy, UI_BTN_B, "Cancel");
        text_level_max(10);
        text_draw(&font_small, x, fy + 18, "the next key pressed is the new one", RAMP_CHROME);
        text_level_max(15);
    } else if (focus_items) {
        x = ui_hint(x, fy, UI_BTN_LEFT | UI_BTN_RIGHT, "Change");
        x = ui_hint(x, fy, UI_BTN_B, "Categories");
    } else {
        x = ui_hint(x, fy, UI_BTN_A, "Open");
        x = ui_hint(x, fy, UI_BTN_B, "Done");
    }
    gfx_target(NULL);
}

static void show(void) {
    draw_body();
    ui_hal_wait_vblank();
    ui_copy_rect(BODY_RECT);
    ui_copy_rect(BV_FOOTER_RECT);
}

/* ---- the loop ---- */

static void capture_key(void) {
    while (ui_hal_key_pressed()) {}   /* the press that started it */
    ui_input_flush();
    show();
    for (;;) {
        ui_hal_wait_vblank();
        const int hid = ui_hal_key_pressed();
        const uint32_t in = ui_input(NULL);
        if (hid == 0x29 /* Esc */ || (!hid && (in & UI_BTN_B))) break;   /* cancelled */
        if (hid) {
            const int k = ctx->key_from_hid(hid);
            if (k) {
                ctx->bind(capturing, k);
                break;
            }
        }
    }
    capturing = NULL;
    ui_input_flush();
}

void settings_ui_run(const settings_ui_ctx_t *c) {
    ctx = c;
    focus_items = false;
    capturing = NULL;
    item = item_top = 0;

    theme_load_palette();
    gfx_target(ui_bg);
    bv_draw_page(c->board, c->version);
    gfx_fill(0, BV_HEADER_H, GFX_W, UI_FOOTER_Y - BV_HEADER_H, C_BG);
    gfx_target(NULL);
    memcpy(ui_back, ui_bg, GFX_W * GFX_H);
    draw_body();
    ui_show(0);
    ui_present();
    ui_fade_in(12);
    ui_input_flush();

    for (;;) {
        const uint32_t in = ui_input(NULL);
        if (!in) {
            if (ui_hints_stale()) show();
            else ui_hal_wait_vblank();
            continue;
        }
        const si_cat_t *cats[32];
        const int nc = ncats_shown(cats);
        const si_item_t *rows[MAX_ROWS];
        const int n = rows_of(cats[cat], rows);
        if (!focus_items) {
            if (in & UI_BTN_UP) cat = (cat + nc - 1) % nc;
            if (in & UI_BTN_DOWN) cat = (cat + 1) % nc;
            if ((in & (UI_BTN_A | UI_BTN_RIGHT)) && n) focus_items = true, item = item_top = 0;
            if (in & (UI_BTN_B | UI_BTN_START | UI_BTN_MENU)) break;
        } else {
            const si_item_t *it = rows[item];
            if (in & UI_BTN_UP) item = (item + n - 1) % n;
            if (in & UI_BTN_DOWN) item = (item + 1) % n;
            if (in & UI_BTN_L) item = item > ROWS ? item - ROWS : 0;
            if (in & UI_BTN_R) item = item + ROWS < n ? item + ROWS : n - 1;
            if (in & UI_BTN_LEFT) step(it, -1);
            if (in & UI_BTN_RIGHT) step(it, +1);
            if (in & UI_BTN_A) {
                if (it->kind == SI_BOOL || it->kind == SI_RADIO) step(it, +1);
                if (it->kind == SI_ACTION && it->run) {
                    it->run();
                    show();
                    ui_input_flush();
                    continue;
                }
                if (it->kind == SI_KEY) {
                    capturing = it;
                    capture_key();
                }
            }
            if (in & (UI_BTN_B | UI_BTN_START | UI_BTN_MENU)) focus_items = false;
        }
        show();
    }
    ui_fade_out(10);
}
