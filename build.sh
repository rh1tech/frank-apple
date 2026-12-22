#!/bin/bash
# Build FRANK Apple for one frank-sdk board and video output.
#
# Usage: ./build.sh [--board ID] [--video hdmi|dvi|vga|composite|cvbs] [--console none|uart|usb]
#                   [--host native|pio|both|none] [--cpu MHz]
#   --board    M1 M2 PB NA NB FZ FN Z0 OP AF OL (default M2)
#   --video    hdmi (every board), dvi (the HDMI driver in plain DVI, for older
#              monitors; no HDMI sound), vga (M1, M2, PB, OP), composite (M2,
#              504 MHz), cvbs (PB's one-pin composite, 501 MHz)
#   --console  the board's default unless given (see CMakeLists.txt)
#   --host     native, pio, both or none; the board's default unless given
#   --cpu      clk_sys in MHz: 252 (default) or 504; composite always 504
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
board=M2
video=hdmi
console=
host=
cpu=252

usage() { sed -n '2,13p' "$0" | sed 's/^# \{0,1\}//'; }

while (($#)); do
    case "$1" in
        -h|--help) usage; exit 0 ;;
        -b|--board|-v|--video|--console|--host|-c|--cpu)
            if (($# < 2)); then usage >&2; exit 1; fi
            case "$1" in
                -b|--board) board="$(printf '%s' "$2" | tr '[:lower:]' '[:upper:]')" ;;
                -v|--video) video="$2" ;;
                --console) console="$2" ;;
                --host) host="$2" ;;
                -c|--cpu) cpu="$2" ;;
            esac
            shift 2 ;;
        *) echo "Unknown option: $1" >&2; usage >&2; exit 1 ;;
    esac
done

[[ "$board" == PC ]] && board=OP   # Olimex PICO-PC: frank-sdk's OP
[[ "$board" =~ ^(M1|M2|PB|NA|NB|FZ|FN|Z0|OP|AF|OL)$ ]] || { echo "Unsupported board: $board" >&2; exit 1; }
case "$video" in
    hdmi|dvi) ;;
    vga) [[ "$board" =~ ^(M1|M2|PB|OP)$ ]] || { echo "VGA is on M1, M2, PB and OP only" >&2; exit 1; } ;;
    cvbs) [[ "$board" == PB ]] || { echo "The one-pin composite is on PB only" >&2; exit 1; }
          cpu=501 ;;
    composite) [[ "$board" == M2 ]] || { echo "Composite is on M2 only" >&2; exit 1; }
               cpu=504 ;;   # frank-sdk runs composite at 504 MHz only
    *) echo "Invalid video output: $video" >&2; exit 1 ;;
esac
[[ -z "$console" || "$console" =~ ^(none|uart|usb)$ ]] || { echo "Invalid console" >&2; exit 1; }
[[ -z "$host" || "$host" =~ ^(native|pio|both|none)$ ]] || { echo "Invalid USB host" >&2; exit 1; }
[[ "$cpu" =~ ^[0-9]+$ ]] || { echo "Invalid CPU clock" >&2; exit 1; }

board_lc="$(printf '%s' "$board" | tr '[:upper:]' '[:lower:]')"
build="$root/build/${board_lc}-${video}-${console:-default}-${host:-default}-${cpu}"
out="$video"
[[ "$video" == dvi ]] && out=hdmi
args=(-DFRANK_BOARD="$board" -DFRANK_VIDEO_OUT="$out" -DAPPLE_CPU_MHZ="$cpu" -DCMAKE_BUILD_TYPE=Release)
[[ "$video" == dvi ]] && args+=(-DFRANK_HDMI_DVI=ON)
[[ -n "$console" ]] && args+=(-DFRANK_CONSOLE="$console")
[[ -n "$host" ]] && args+=(-DFRANK_USB_HOST="$host")
cmake -S "$root" -B "$build" "${args[@]}"
cmake --build "$build" --parallel "${JOBS:-8}"
echo "Firmware: $build/${board_lc}_frank-apple.uf2"
