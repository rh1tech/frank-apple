#!/bin/bash
# Build every release firmware of FRANK Apple into release/.
#
# Usage: ./release.sh
# The version comes from src/version.h. Output:
#   release/frank_apple_<board>_<video>_<MHz>_<A_BB>.uf2
# HDMI on every board, VGA on M1, M2, PB and OP, each at 252 and 504 MHz;
# composite on M2 at 504 MHz, the one-pin composite on PB at 501 MHz. 378 MHz is a setting (F12), not an image. No DVI
# images: the HDMI image is plain DVI by default (and with DEL held at power-on);
# ./build.sh --video dvi still makes one.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
version="$(sed -n 's/^#define APPLE_VERSION "\([^"]*\)"/\1/p' "$root/src/version.h")"
[[ "$version" =~ ^[0-9]+\.[0-9]+$ ]] || { echo "Invalid firmware version" >&2; exit 1; }
tag="${version/./_}"

configs=()
for mhz in 252 504; do
    for board in M1 M2 PB NA NB FZ FN Z0 OP AF OL; do configs+=("$board hdmi $mhz"); done
    configs+=("M1 vga $mhz" "M2 vga $mhz" "PB vga $mhz" "OP vga $mhz")
done
configs+=("M2 composite 504" "PB cvbs 501")

mkdir -p "$root/release"
for config in "${configs[@]}"; do
    read -r board video mhz <<< "$config"
    board_lc="$(printf '%s' "$board" | tr '[:upper:]' '[:lower:]')"
    output="$root/release/frank_apple_${board_lc}_${video}_${mhz}_${tag}.uf2"
    [[ -e "$output" ]] && { echo "Refusing to overwrite $output" >&2; exit 1; }
done
failed=()
for config in "${configs[@]}"; do
    read -r board video mhz <<< "$config"
    board_lc="$(printf '%s' "$board" | tr '[:upper:]' '[:lower:]')"
    echo "=== $board $video $mhz"
    if log="$("$root/build.sh" --board "$board" --video "$video" --cpu "$mhz" 2>&1)"; then
        uf2="$(printf '%s\n' "$log" | sed -n 's/^Firmware: //p' | tail -1)"
        cp "$uf2" "$root/release/frank_apple_${board_lc}_${video}_${mhz}_${tag}.uf2"
    else
        printf '%s\n' "$log" | tail -20
        failed+=("$config")
    fi
done
ls -l "$root"/release/*_"${tag}".uf2
if ((${#failed[@]})); then
    echo "Failed: ${failed[*]}" >&2
    exit 1
fi
