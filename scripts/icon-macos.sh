#!/bin/bash
set -euo pipefail
source_png="$1"
output="$2"
iconset="${output%.icns}.iconset"
mkdir -p "$iconset"
for side in 16 32 128 256 512; do
    for scale in 1 2; do
        suffix=""
        if [[ $scale == 2 ]]; then suffix="@2x"; fi
        pixels=$((side * scale))
        sips -z "$pixels" "$pixels" "$source_png" --out "$iconset/icon_${side}x${side}${suffix}.png" >/dev/null
    done
done
iconutil -c icns "$iconset" -o "$output"
