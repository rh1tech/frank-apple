/*
 * frank-apple — the settings screen: categories on the left, their items
 * on the right (scrolled when they do not fit), each changed with left and
 * right, keys bound by pressing them; under the items the chosen one's
 * help. The items are the firmware's (src/apple_menu.c): this draws them.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once
#include <stdbool.h>

typedef enum { SI_INT, SI_BOOL, SI_RADIO, SI_ACTION, SI_KEY, SI_INFO } si_kind_t;

typedef struct si_item {
    const char *label;
    si_kind_t kind;
    int lo, hi;                    /* SI_INT, SI_RADIO: the values */
    const char *const *opts;       /* SI_RADIO: a name for each value lo..hi */
    bool (*visible)(void);         /* NULL: always */
    bool (*opt_ok)(int v);         /* SI_RADIO: the values this board has; NULL: all */
    int *var;                      /* the setting, or get and set */
    int (*get)(void);
    void (*set)(int v);
    void (*run)(void);             /* SI_ACTION */
    const char *(*text)(void);     /* SI_INFO: the value shown */
    const char *help;
} si_item_t;

typedef struct {
    const char *name;
    const si_item_t *items;
    int n;
    bool (*visible)(void);
} si_cat_t;

typedef struct {
    const char *board, *version;
    const si_cat_t *cats;
    int ncats;
    /* SI_KEY: a key's name; a keyboard's key (HID usage) as the item's
     * value, 0: none; the key given to an item (another item that had it
     * takes the old one) */
    const char *(*key_name)(int key);
    int (*key_from_hid)(int hid);
    void (*bind)(const si_item_t *it, int key);
} settings_ui_ctx_t;

/* Faded in, until B on the categories; faded out */
void settings_ui_run(const settings_ui_ctx_t *c);
