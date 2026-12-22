/*
 * frank-apple — the menus' colours and palette layout: a green phosphor
 * monitor's, the Monitor ///'s that stood on most Apples: pale green text
 * and brighter green on near black, what is chosen in inverse as the Apple
 * shows it, the case's beige for folders, and the six colours for a stripe.
 *
 *   0..15    flat colours
 *   16..127  seven 16-step ramps for anti-aliased text and shapes, each from
 *            the colour it is drawn on to its own
 *   128..143 the header and footer ramp (bar -> pen): never faded
 *   144..175 two more ramps for the bars: pen -> page, bar -> page
 *   176..234 a picture (the paused Apple, the welcome's inks): 59 colours
 *   235..240 the stripe
 *   241..255 spare
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once
#include <stdint.h>

#define C_BG        0
#define C_BAR       1
#define C_CARD      2
#define C_DIVIDER   3
#define C_ACCENT    4
#define C_ACCENT_DARK 5
#define C_WHITE     6
#define C_BLACK     7
#define C_GREY      8
#define C_GREY_MID  9
#define C_GREY_DARK 10
#define C_SEL       11  /* a chosen row */
#define C_GOLD      12  /* folders: the case's beige */
#define C_SEL_DIM   13
#define C_GOLD_DARK 14
#define C_SCREEN    15  /* an Apple screen inside a page (a disk's catalog) */
#define C_GREEN     C_ACCENT

#define RAMP_TEXT   16  /* page -> text */
#define RAMP_MUTED  32  /* page -> secondary text: a dimmer green */
#define RAMP_ACCENT 48  /* page -> the phosphor's green */
#define RAMP_SHADOW 64  /* page -> black */
#define RAMP_CARD   80  /* page -> card */
#define RAMP_ONCARD 96  /* card -> text */
#define RAMP_ONSEL  112 /* chosen row -> its black text (inverse) */
#define RAMP_CHROME 128 /* bar -> pen */
#define RAMP_ONWHITE 144 /* pen -> the page: a label on a pen-coloured button */
#define RAMP_BARDARK 160 /* bar -> a dark pill on it */

#define ART_BASE    176
#define ART_COLORS  59
#define C_STRIPE    235 /* THEME_STRIPES: green, yellow, orange, red, purple, blue */
#define THEME_STRIPES 6

#define RGB_PAGE      0x101A13U
#define RGB_BAR       0x060A07U
#define RGB_CARD      0x1B2C20U
#define RGB_DIVIDER   0x2C4633U
#define RGB_TEXT      0xE2F6E4U
#define RGB_MUTED     0x7CC48AU
#define RGB_ACCENT    0x4AE070U   /* P31 phosphor */
#define RGB_ACCENT_DARK 0x1F8A42U /* a meter's empty part on a chosen row */
#define RGB_ONSEL     0x041008U   /* text on the accent */
#define RGB_GREY      0xC4CCC0U
#define RGB_GREY_MID  0x5DA86CU
#define RGB_GREY_DARK 0x2E3A30U
#define RGB_SEL       RGB_ACCENT
#define RGB_SEL_DIM   0x1B2C20U
#define RGB_GOLD      0xDCCFA8U   /* Apple's beige */
#define RGB_GOLD_DARK 0x8C8262U
#define RGB_SCREEN    0x030604U
#define RGB_SHADOW    0x000000U
#define RGB_CHROME    0xE2F6E4U   /* the bars' text */

/* green, yellow, orange, red, purple, blue: top to bottom */
extern const uint32_t theme_stripe[THEME_STRIPES];

/* The menus' palette into pal_master (the art entries left alone) */
void theme_load_palette(void);
/* The six colours across w pixels at y, a sixth each, h high */
void theme_stripe_bar(int x, int y, int w, int h);
