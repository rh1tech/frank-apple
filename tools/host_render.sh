#!/bin/bash
# frank-apple — the menu screens rendered on this machine (no board needed),
# through the firmware's own drawing code, as PNGs.
#
#   (the ROMs with the menus' letters come from the card too)
#   SD=/path/to/card tools/host_render.sh [OUT_DIR]   (default build-host-ui/)
#
# SPDX-License-Identifier: GPL-2.0-or-later
set -e
cd "$(dirname "$0")/.."
OUT=${1:-build-host-ui}
mkdir -p "$OUT"
U=src/ui
cc -O1 -g -Wall -Wno-unused-function -Itools/host -Isrc -I$U -I$U/fonts \
    tools/host_render.c $U/gfx.c $U/palette.c $U/fonts.c $U/pixfont.c $U/theme.c $U/ui_core.c \
    $U/appleinfo.c $U/browser_view.c $U/browser.c $U/settings_ui.c $U/ingame.c $U/welcome.c $U/need_roms.c -lm -o "$OUT/host_render"
"$OUT/host_render" "$OUT"
python3 - "$OUT" <<'PY'
import glob, os, sys
from PIL import Image
for p in glob.glob(os.path.join(sys.argv[1], "*.ppm")):
    Image.open(p).save(p[:-4] + ".png")
    os.remove(p)
PY
echo "PNGs in $OUT/"
