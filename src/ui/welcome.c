/*
 * frank-apple — the welcome screen (see welcome.h)
 *
 * The model, in inches: an Apple //e, its keyboard in the well at the
 * front, the lid with its vents behind it; the monitor on it, what it shows
 * in strokes; two Disk IIs, one on the other, at its right, and a 5.25"
 * floppy going into the upper one, whose catalog the monitor then fills
 * with. A few hundred edges, turned about the vertical and seen from above,
 * in perspective.
 *
 * The page round it is composed in ui_back and put on screen once; the
 * edges are then drawn there too, anti-aliased (Wu's lines through three
 * 16-step ramps from the page: the cases beige, the monitor's picture
 * green, the floppy blue, the far edges dimmer), each frame's first erased
 * by drawing them again in the page's colour. The box that changed is then
 * copied to the screen in the vertical blank: lines drawn straight on the
 * screen's rows flicker.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "welcome.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ui_core.h"

#define FRAMES 450
#define AX0 24          /* the model's area: nothing else is drawn there */
#define AY0 104
#define AX1 616
#define AY1 384
#define CX 320          /* the model's centre on screen */
#define CY 235
#define MID_Y 5.8f      /* the height drawn there */
#define FOCAL 1385.0f
#define DIST 110.0f

#define R_CASE ART_BASE           /* the page -> the cases' beige */
#define R_GLOW (ART_BASE + 16)    /* -> the phosphor's green */
#define R_DISK (ART_BASE + 32)    /* -> the stripe's blue, lighter */
#define C_PAPER R_CASE

/* ---- the model ---- */

#define MAX_V 1100
#define MAX_E 640
/* the model and its projections: the menus' own, in PSRAM (ui_hal.h) */
static float vx[MAX_V] UI_PSRAM_BSS, vy[MAX_V] UI_PSRAM_BSS, vz[MAX_V] UI_PSRAM_BSS;
static uint16_t ea[MAX_E] UI_PSRAM_BSS, eb[MAX_E] UI_PSRAM_BSS;
static uint8_t eramp[MAX_E] UI_PSRAM_BSS, edim[MAX_E] UI_PSRAM_BSS;
static int16_t efrom[MAX_E] UI_PSRAM_BSS;   /* the frame it is seen from */
static int nv, ne;
static int dim, from;                       /* the next edges' */

static int vert(float x, float y, float z) {
    vx[nv] = x, vy[nv] = y, vz[nv] = z;
    return nv++;
}
static void edge(int a, int b, uint8_t ramp) {
    if (ne >= MAX_E) return;
    ea[ne] = (uint16_t)a, eb[ne] = (uint16_t)b, eramp[ne] = ramp;
    edim[ne] = (uint8_t)dim, efrom[ne] = (int16_t)from;
    ne++;
}
/* a box: x0..x1, y0..y1, z0..z1 */
static void box(float x0, float x1, float y0, float y1, float z0, float z1, uint8_t r) {
    const int b = nv;
    for (int i = 0; i < 8; i++) vert(i & 1 ? x1 : x0, i & 2 ? y1 : y0, i & 4 ? z1 : z0);
    static const uint8_t e[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (int i = 0; i < 12; i++) edge(b + e[i][0], b + e[i][1], r);
}
/* a quad from four points */
static void quad(int a, int b, int c, int d, uint8_t r) {
    edge(a, b, r), edge(b, c, r), edge(c, d, r), edge(d, a, r);
}

/* a rectangle facing the front, at z */
static void front(float x0, float x1, float y0, float y1, float z, uint8_t r) {
    const int a = vert(x0, y0, z), b = vert(x1, y0, z), c = vert(x1, y1, z), d = vert(x0, y1, z);
    quad(a, b, c, d, r);
}

/* ---- the //e: 15.3 wide, 17.8 deep, 4.4 high; its middle at EX ---- */
#define EX (-3.6f)
#define EW 7.65f

/* the keyboard's plane: v 0 at its front edge, 1 at its back */
static int slope(float x, float v) { return vert(EX + x, 1.55f + 1.35f * v, 7.6f - 5.0f * v); }

static void key(float x0, float x1, float v0, float v1) {
    const int a = slope(x0, v0), b = slope(x1, v0), c = slope(x1, v1), d = slope(x0, v1);
    quad(a, b, c, d, R_CASE);
}

static void build_computer(void) {
    /* the side's outline, front to back, on either side and joined */
    static const float side[7][2] = {{0, 8.6f}, {1.2f, 8.9f}, {3.2f, 1.6f}, {4.3f, 0.7f}, {4.5f, -7.6f}, {3.9f, -8.9f}, {0, -8.9f}};
    const int first = nv;
    for (int s = 0; s < 2; s++)
        for (int i = 0; i < 7; i++) vert(EX + (s ? EW : -EW), side[i][0], side[i][1]);
    for (int i = 0; i < 7; i++) {
        edge(first + i, first + (i + 1) % 7, R_CASE);
        edge(first + 7 + i, first + 7 + (i + 1) % 7, R_CASE);
        edge(first + i, first + 7 + i, R_CASE);
    }
    /* the lid's seam, the vents at either side of it */
    dim = 3;
    quad(vert(EX - 6.6f, 4.33f, 0.2f), vert(EX + 6.6f, 4.33f, 0.2f), vert(EX + 6.6f, 4.5f, -7.4f), vert(EX - 6.6f, 4.5f, -7.4f), R_CASE);
    for (int s = -1; s <= 1; s += 2)
        for (int k = 0; k < 7; k++) {
            const float z = -0.6f - (float)k * 0.95f;
            edge(vert(EX + (float)s * EW, 3.9f, z), vert(EX + (float)s * EW, 2.4f, z - 0.3f), R_CASE);
        }
    /* the well the keys are in */
    quad(slope(-6.3f, -0.04f), slope(6.3f, -0.04f), slope(6.3f, 1.04f), slope(-6.3f, 1.04f), R_CASE);
    /* the 63 keys: four rows of the main ones, wide ones at their ends, and
     * the space bar's row; RESET by itself */
    dim = 4;
#define PITCH 0.79f
#define GAP 0.12f
    static const struct {
        float left, right;   /* the wide keys' widths, in keys */
        int n;               /* the ones between */
    } rows[4] = {{2.25f, 2.25f, 10}, {1.75f, 1.75f, 11}, {1.5f, 1.0f, 12}, {1.0f, 1.5f, 12}};   /* from the front */
    for (int r = 0; r < 4; r++) {
        const float v0 = 0.2f + (float)r * 0.2f, v1 = v0 + 0.16f;
        float x = -5.75f;
        for (int k = -1; k <= rows[r].n; k++) {
            const float w = PITCH * (k < 0 ? rows[r].left : k == rows[r].n ? rows[r].right : 1.0f);
            key(x, x + w - GAP, v0, v1);
            x += w;
        }
    }
    static const float bottom[10] = {1.0f, 1.0f, 1.0f, 5.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    float x = -5.45f;
    for (int k = 0; k < 10; k++) {
        const float w = PITCH * bottom[k] * 0.98f;
        key(x, x + w - GAP, 0.0f, 0.16f);
        x += w;
    }
    dim = 0;
    /* its badge on the edge behind the keys */
    edge(vert(EX - 5.9f, 3.6f, 1.27f), vert(EX - 4.0f, 3.6f, 1.27f), R_DISK);
    edge(vert(EX - 5.9f, 3.9f, 1.03f), vert(EX - 4.0f, 3.9f, 1.03f), R_DISK);
}

/* ---- the monitor, on the lid ---- */
#define MZ 0.0f        /* its front */
#define MY0 4.9f
#define MY1 13.3f
#define MW 5.9f        /* half its width */
#define SX0 (EX - 4.3f)
#define SX1 (EX + 4.3f)
#define SY0 6.2f
#define SY1 12.4f

/* strokes of a letter in a 2 x 4 grid, its points two digits each (x, y);
 * a space lifts the pen */
static void letter(float x, float y, float w, float h, const char *p, uint8_t r) {
    int last = -1;
    for (; *p; p++) {
        if (*p == ' ') {
            last = -1;
            continue;
        }
        const int k = vert(x + (float)(p[0] - '0') * w / 2, y + (float)(p[1] - '0') * h / 4, MZ - 0.25f);
        if (last >= 0) edge(last, k, r);
        last = k;
        p++;
    }
}
#define SHOWN_FROM 150   /* the frame its picture fills from: the floppy is in */
#define SHOWN_STEP 14

static int cursor0;   /* the cursor's four edges */
static void build_monitor(void) {
    const int first = nv;
    /* the front, and the back smaller */
    static const float at[3][4] = {{MW, MY0, MY1, MZ}, {MW, MY0, MY1, -2.2f}, {4.4f, MY0 + 0.3f, MY1 - 1.7f, -8.6f}};
    for (int k = 0; k < 3; k++)
        for (int i = 0; i < 4; i++) vert(EX + (i == 0 || i == 3 ? -at[k][0] : at[k][0]), i < 2 ? at[k][1] : at[k][2], at[k][3]);
    for (int k = 0; k < 3; k++)
        for (int i = 0; i < 4; i++) {
            edge(first + k * 4 + i, first + k * 4 + (i + 1) % 4, R_CASE);
            if (k < 2) edge(first + k * 4 + i, first + k * 4 + 4 + i, R_CASE);
        }
    /* the foot, the knob and the lamp */
    box(EX - 3.6f, EX + 3.6f, 4.45f, MY0, -6.6f, -0.9f, R_CASE);
    front(EX + 4.65f, EX + 5.35f, 5.35f, 5.95f, MZ, R_CASE);
    /* the tube's edge: its corners cut */
    static const float c[8][2] = {{0.5f, 0}, {-0.5f, 0}, {0, 0.5f}, {0, -0.5f}, {-0.5f, 0}, {0.5f, 0}, {0, -0.5f}, {0, 0.5f}};
    const int t = nv;
    for (int i = 0; i < 8; i++) {
        const bool right = i >= 1 && i <= 4, high = i >= 3 && i <= 6;
        vert((right ? SX1 : SX0) + c[i][0], (high ? SY1 : SY0) + c[i][1], MZ);
    }
    for (int i = 0; i < 8; i++) edge(t + i, t + (i + 1) % 8, R_GLOW);

    /* what it shows: APPLE //e at the top, as the //e does when it starts */
    static const char A[] = "0003142320 0222", P[] = "00041423221202", L[] = "040020", E[] = "24040020 0212", SL[] = "0024",
                      e[] = "0121221303011020";
    static const char *const text[] = {A, P, P, L, E, NULL, SL, SL, e};
    for (int i = 0; i < 9; i++)
        if (text[i]) letter(EX - 2.9f + (float)i * 0.66f, 11.0f, 0.42f, 0.8f, text[i], R_GLOW);
    /* the floppy's catalog, a line at a time */
    static const float words[7][3] = {{0.0f, 2.6f, 0}, {0, 0.4f, 3.4f}, {0, 0.4f, 2.2f}, {0, 0.4f, 4.1f}, {0, 0.4f, 1.7f}, {0, 0.4f, 3.0f}, {0, 0.4f, 2.6f}};
    for (int i = 0; i < 7; i++) {
        const float y = 10.2f - (float)i * 0.5f;
        from = SHOWN_FROM + i * SHOWN_STEP;
        edge(vert(SX0 + 0.8f, y, MZ - 0.25f), vert(SX0 + 0.8f + words[i][1], y, MZ - 0.25f), R_GLOW);
        if (words[i][2] <= 0) continue;
        edge(vert(SX0 + 1.6f, y, MZ - 0.25f), vert(SX0 + 2.1f, y, MZ - 0.25f), R_GLOW);
        edge(vert(SX0 + 2.6f, y, MZ - 0.25f), vert(SX0 + 2.6f + words[i][2], y, MZ - 0.25f), R_GLOW);
    }
    from = 0;
    /* the cursor under it */
    cursor0 = nv;
    front(SX0 + 0.8f, SX0 + 1.15f, 0, 0.42f, MZ - 0.25f, R_GLOW);
}
static void cursor_at(int f) {
    int n = f < SHOWN_FROM ? 0 : (f - SHOWN_FROM) / SHOWN_STEP + 1;
    if (n > 7) n = 7;
    const float y = 10.0f - (float)n * 0.5f;
    const bool on = f / 16 & 1;
    for (int i = 0; i < 4; i++) vy[cursor0 + i] = y + (on && i >= 2 ? 0.42f : 0);
}

/* ---- the drives: 6 wide, 3.6 high, 8.6 deep ---- */
#define DX0 5.3f
#define DX1 11.3f
#define DZ 4.4f        /* their fronts */
#define DH 3.6f
#define SLOT_Y (DH + 0.1f + 2.15f)

static void drive(float y) {
    box(DX0, DX1, y, y + DH, DZ - 8.6f, DZ, R_CASE);
    dim = 2;
    front(DX0 + 0.25f, DX1 - 0.25f, y + 0.25f, y + DH - 0.25f, DZ, R_CASE);
    /* the slot, the door over its middle, the lamp */
    front(DX0 + 0.4f, DX1 - 0.4f, y + 2.05f, y + 2.25f, DZ, R_CASE);
    box(DX0 + 2.2f, DX1 - 2.2f, y + 1.6f, y + 2.7f, DZ, DZ + 0.3f, R_CASE);
    dim = 0;
    front(DX0 + 0.7f, DX0 + 1.0f, y + 0.9f, y + 1.2f, DZ, R_DISK);
}

/* the floppy: its vertices from flop0 on, their z from the drive's front
 * when it is just outside */
static int flop0;
static float flop_z[64] UI_PSRAM_BSS;
static int fv(float x, float z) { return vert(DX0 + 0.375f + x, SLOT_Y, z); }
static void ring(float x, float z, float r) {
    const int a = nv;
    for (int i = 0; i < 12; i++) fv(x + r * cosf((float)i * 0.5236f), z + r * sinf((float)i * 0.5236f));
    for (int i = 0; i < 12; i++) edge(a + i, a + (i + 1) % 12, R_DISK);
}
static void build_floppy(void) {
    flop0 = nv;
    quad(fv(0, 0), fv(5.25f, 0), fv(5.25f, 5.25f), fv(0, 5.25f), R_DISK);
    ring(2.625f, 2.625f, 0.62f);
    ring(2.625f, 2.625f, 0.42f);
    /* the head's window, at the edge that goes in first; the label */
    quad(fv(2.4f, 0.25f), fv(2.85f, 0.25f), fv(2.85f, 1.55f), fv(2.4f, 1.55f), R_DISK);
    quad(fv(0.4f, 3.9f), fv(3.4f, 3.9f), fv(3.4f, 5.0f), fv(0.4f, 5.0f), R_CASE);
    edge(fv(0.7f, 4.3f), fv(3.0f, 4.3f), R_CASE);
    edge(fv(0.7f, 4.65f), fv(2.4f, 4.65f), R_CASE);
    for (int i = flop0; i < nv; i++) flop_z[i - flop0] = vz[i];
}
/* its first edge `out` in front of the drive (negative: in it); what is in
 * the drive is not seen */
static void floppy_at(float out) {
    for (int i = flop0; i < nv; i++) {
        const float z = DZ + out + flop_z[i - flop0];
        vz[i] = z < DZ ? DZ : z;
    }
}

static void build(void) {
    nv = ne = dim = from = 0;
    build_computer();
    build_monitor();
    drive(0);
    drive(DH + 0.1f);
    build_floppy();
}

/* ---- drawing in ui_back ---- */

static float px[MAX_V] UI_PSRAM_BSS, py[MAX_V] UI_PSRAM_BSS, pz[MAX_V] UI_PSRAM_BSS;   /* this frame's projection */
static float ox0[MAX_E] UI_PSRAM_BSS, oy0[MAX_E] UI_PSRAM_BSS, ox1[MAX_E] UI_PSRAM_BSS,
    oy1[MAX_E] UI_PSRAM_BSS;   /* the last frame's edges */
static bool was_on[MAX_E] UI_PSRAM_BSS;
static bool drawn;

static void project(float yaw, float pitch) {
    const float cy = cosf(yaw), sy = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch);
    for (int i = 0; i < nv; i++) {
        const float x = vx[i] * cy + vz[i] * sy, z = -vx[i] * sy + vz[i] * cy;
        const float h = vy[i] - MID_Y, y = h * cp - z * sp, d = h * sp + z * cp;   /* d: towards the viewer */
        const float k = FOCAL / (DIST - d);
        px[i] = CX + x * k;
        py[i] = CY - y * k;
        pz[i] = d;
    }
}

/* coverage a (0..15) of ramp at x, y: a pixel keeps the most it has of
 * either ramp; erasing (a < 0) puts the paper back */
static void plot(int x, int y, uint8_t ramp, int a) {
    if (x < AX0 || x >= AX1 || y < AY0 || y >= AY1) return;
    uint8_t *p = ui_back + y * GFX_W + x;
    if (a < 0) {
        *p = C_PAPER;
        return;
    }
    const int cur = *p >= R_CASE && *p < R_CASE + 48 ? (*p - R_CASE) & 15 : 0;
    if (a > cur) *p = (uint8_t)(ramp + a);
}

/* Wu's line, at most `level` (1..15); level < 0 erases */
static void line(float x0, float y0, float x1, float y1, uint8_t ramp, int level) {
    const bool steep = fabsf(y1 - y0) > fabsf(x1 - x0);
    if (steep) {
        float t = x0; x0 = y0; y0 = t;
        t = x1; x1 = y1; y1 = t;
    }
    if (x0 > x1) {
        float t = x0; x0 = x1; x1 = t;
        t = y0; y0 = y1; y1 = t;
    }
    const float dx = x1 - x0, g = dx > 0.001f ? (y1 - y0) / dx : 0;
    const int xs = (int)floorf(x0 + 0.5f), xe = (int)floorf(x1 + 0.5f);
    float y = y0 + g * ((float)xs - x0);
    for (int x = xs; x <= xe; x++, y += g) {
        const int iy = (int)floorf(y);
        const float f = y - (float)iy;
        const int a1 = level < 0 ? -1 : (int)((1.0f - f) * (float)level + 0.5f), a2 = level < 0 ? -1 : (int)(f * (float)level + 0.5f);
        if (steep) {
            plot(iy, x, ramp, a1);
            plot(iy + 1, x, ramp, a2);
        } else {
            plot(x, iy, ramp, a1);
            plot(x, iy + 1, ramp, a2);
        }
    }
}

/* the box round the model as projected */
typedef struct {
    int x0, y0, x1, y1;
} box_t;

static box_t bounds(void) {
    float x0 = AX1, y0 = AY1, x1 = AX0, y1 = AY0;
    for (int i = 0; i < nv; i++) {
        x0 = fminf(x0, px[i]), x1 = fmaxf(x1, px[i]);
        y0 = fminf(y0, py[i]), y1 = fmaxf(y1, py[i]);
    }
    const box_t b = {(int)fmaxf(x0 - 2, AX0), (int)fmaxf(y0 - 2, AY0), (int)fminf(x1 + 3, AX1), (int)fminf(y1 + 3, AY1)};
    return b;
}

/* the model turned, in ui_back; the box that changed there */
static box_t frame_draw(int f, float yaw, float pitch) {
    static box_t last;
    if (drawn)
        for (int e = 0; e < ne; e++)
            if (was_on[e]) line(ox0[e], oy0[e], ox1[e], oy1[e], 0, -1);
    project(yaw, pitch);
    for (int e = 0; e < ne; e++) {
        const int a = ea[e], b = eb[e];
        was_on[e] = f >= efrom[e];
        if (!was_on[e]) continue;
        /* nearer edges brighter: 15 at the front, 5 at the back */
        const float d = (pz[a] + pz[b]) * 0.5f;
        int lv = 12 + (int)(d * 0.45f) - edim[e];
        lv = lv < 5 ? 5 : lv > 15 ? 15 : lv;
        line(px[a], py[a], px[b], py[b], eramp[e], lv);
        ox0[e] = px[a], oy0[e] = py[a], ox1[e] = px[b], oy1[e] = py[b];
    }
    const box_t now = bounds(), was = drawn ? last : now;
    last = now;
    drawn = true;
    const box_t b = {now.x0 < was.x0 ? now.x0 : was.x0, now.y0 < was.y0 ? now.y0 : was.y0,
                     now.x1 > was.x1 ? now.x1 : was.x1, now.y1 > was.y1 ? now.y1 : was.y1};
    return b;
}

/* ---- the page ---- */

static const char *shown_notice;
static void draw_notice(const char *t) {
    gfx_target(ui_back);
    gfx_fill(0, 412, GFX_W, 18, C_PAPER);
    if (t) pix_draw_center(GFX_W / 2, 413, t, 2, R_DISK + 15, NULL, -1);
    shown_notice = t;
}

static void page(const welcome_ctx_t *c) {
    gfx_target(ui_back);
    gfx_fill(0, 0, GFX_W, GFX_H, C_PAPER);
    /* FRANK APPLE in the //e's letters, the second word in the six colours */
    static const uint8_t rows[PIX_H] = {C_STRIPE, C_STRIPE, C_STRIPE + 1, C_STRIPE + 2, C_STRIPE + 3, C_STRIPE + 4,
                                        C_STRIPE + 5, C_STRIPE + 5};
    const int w = pix_width("FRANK APPLE", 7) - 7, x = GFX_W / 2 - w / 2, y = 26;
    const int x2 = pix_draw(x, y, "FRANK ", 7, R_CASE + 15, NULL, -1);
    pix_draw(x2, y, "APPLE", 7, 0, rows, -1);
    /* under the model: what it is */
    char ln[64];
    snprintf(ln, sizeof ln, "%s ON THE RP2350", c->machine);
    pix_draw_center(GFX_W / 2, 392, ln, 2, R_GLOW + 15, NULL, -1);
    draw_notice(c->notice ? c->notice() : NULL);
    char f[96];
    snprintf(f, sizeof f, "v%s  \xC2\xB7  %s  \xC2\xB7  %s", c->version, c->board, c->clocks);
    text_draw_center(&font_small, GFX_W / 2, 446, f, RAMP_CHROME);
    text_level_max(12);
    text_draw_center(&font_small, GFX_W / 2, 466, "\xC2\xA9 2024-2026 Mikhail Matveev, https://rh1.tech", RAMP_CHROME);
    text_level_max(15);
}

#define DROP_FROM 50    /* the frames the floppy goes in between */
#define DROP_TO 130
#define DROP_OUT 2.6f
#define DROP_IN 5.4f

/* a turn in about seven seconds, from the front right; a slow nod */
static float yaw_at(int f) { return -0.85f + (float)f * 0.0145f; }
static float pitch_at(int f) { return 0.34f + 0.05f * sinf((float)f * 0.02f); }
static void model_at(int f) {
    const int t = f < DROP_FROM ? 0 : f > DROP_TO ? DROP_TO - DROP_FROM : f - DROP_FROM;
    floppy_at(DROP_OUT - (DROP_OUT + DROP_IN) * (float)ui_ease_io(t, DROP_TO - DROP_FROM) / 256.0f);
    cursor_at(f);
}

bool welcome_run(const welcome_ctx_t *c) {
    theme_load_palette();
    pal_ramp(R_CASE, RGB_PAGE, 0xF0E4BEU);
    pal_ramp(R_GLOW, RGB_PAGE, RGB_ACCENT);
    pal_ramp(R_DISK, RGB_PAGE, 0x4CC4F4U);
    pal_ramp(RAMP_CHROME, RGB_PAGE, RGB_TEXT);   /* the foot's text on the page */
    build();
    page(c);
    ui_show(0);
    ui_present();
    ui_input_flush();
    drawn = false;
    bool done = false;
    uint32_t before = ui_hal_ms();
    for (int f = 0; f < FRAMES && !done;) {
        if (ui_input(NULL)) done = true;
        const char *note = c->notice ? c->notice() : NULL;
        const bool noted = note != shown_notice;
        if (noted) draw_notice(note);
        model_at(f);
        ui_show(f < 16 ? ui_ease_io(f + 1, 16) : 256);
        const box_t b = frame_draw(f, yaw_at(f), pitch_at(f));
        ui_hal_wait_vblank();
        ui_copy_rect(b.x0, b.y0, b.x1 - b.x0, b.y1 - b.y0);
        if (noted) ui_copy_rect(0, 412, GFX_W, 18);
        /* f in 60ths of a second: a slow frame does not slow the turn */
        const uint32_t now = ui_hal_ms(), n = (now - before + 8) * 60 / 1000;
        f += n ? (int)n : 1;
        before = now;
    }
    ui_fade_out(16);
    return done;
}
