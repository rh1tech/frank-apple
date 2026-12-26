/*
 * frank-apple — the screen shown when the machine's ROMs are not on the SD card
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#pragma once

/* machine: "Commodore 64"; dir: where the files go; files: "name - what it
 * is", NULL at the end. Drawn at once on the menus' screen, in Inter only:
 * the machine's own letters are in the ROMs that are missing. */
void need_roms_draw(const char *machine, const char *dir, const char *const *files);
