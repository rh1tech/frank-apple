#!/bin/bash
set -euo pipefail

if (($# != 1)) || [[ ! -f "$1" ]]; then
    echo "Usage: $0 path/to/firmware.uf2" >&2
    exit 1
fi
picotool load -f "$1"
picotool reboot -f
