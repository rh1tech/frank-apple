/*
 * apple_menu.h - the 640x480 menus (src/ui) in the emulator's flow: the
 * welcome screen at power-on, F12's menu and F11's disks over the paused
 * Apple
 *
 * SPDX-License-Identifier: MIT
 */
#pragma once
#include <stdbool.h>

struct mii_t;

/* After the picture, the keyboard and mii_init() */
void apple_menu_init(struct mii_t *mii);
/* Instead of mii_init() when the ROMs are not on the card: says which, and
 * restarts once they are */
void apple_menu_need_roms(void) __attribute__((noreturn));
/* The welcome screen, before the Apple starts; any button cuts it short */
void apple_menu_welcome(void);
/* Every frame: DEL held at power-on gives DVI with the welcome screen off too */
void apple_menu_dvi_check(void);
/* The menu, or the disks at once. The Apple is stopped and core 1 draws
 * nothing of it meanwhile (main.c); what was chosen is done before it
 * returns. */
void apple_menu_run(bool files);
bool apple_menu_is_open(void);
