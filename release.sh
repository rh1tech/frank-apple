#!/bin/bash
# Build every release firmware of FRANK Apple into release/.
#
# Usage: ./release.sh
# The version comes from src/version.h. Output:
#   release/frank_apple_<board>_<video>_<A_BB>.uf2
# HDMI on every board, VGA on M1, M2 and PC, composite on M2.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
version="$(sed -n 's/^#define APPLE_VERSION "\([^"]*\)"/\1/p' "$root/src/version.h")"
[[ "$version" =~ ^[0-9]+\.[0-9]+$ ]] || { echo "Invalid firmware version" >&2; exit 1; }
tag="${version/./_}"

configs=()
for board in M1 M2 NA NB FZ FN Z0 PC AF OL; do configs+=("$board hdmi"); done
configs+=("M1 vga" "M2 vga" "PC vga" "M2 composite")

mkdir -p "$root/release"
for config in "${configs[@]}"; do
    read -r board video <<< "$config"
    board_lc="$(printf '%s' "$board" | tr '[:upper:]' '[:lower:]')"
    output="$root/release/frank_apple_${board_lc}_${video}_${tag}.uf2"
    [[ -e "$output" ]] && { echo "Refusing to overwrite $output" >&2; exit 1; }
done
failed=()
for config in "${configs[@]}"; do
    read -r board video <<< "$config"
    board_lc="$(printf '%s' "$board" | tr '[:upper:]' '[:lower:]')"
    echo "=== $board $video"
    if log="$("$root/build.sh" --board "$board" --video "$video" 2>&1)"; then
        uf2="$(printf '%s\n' "$log" | sed -n 's/^Firmware: //p' | tail -1)"
        cp "$uf2" "$root/release/frank_apple_${board_lc}_${video}_${tag}.uf2"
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
