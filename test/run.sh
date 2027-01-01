#!/usr/bin/env bash
# Testar prislogik, laddstyrning, Modbus-tolkning, svep och knappar på en dator och ritar alla skärmar till build/all.png.
# Kräver gcc/g++, git samt python3 med Pillow.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); src="$here/../firmware/PowerGridDisplay"
mkdir -p "$here/build"; cd "$here/build"; rm -f ./*.ppm
[ -d lvgl ] || git clone -q --depth 1 -b v8.4.0 https://github.com/lvgl/lvgl
F="-I$src -Ilvgl -DLV_CONF_INCLUDE_SIMPLE -O1 -g"
if [ ! -f lvgl.a ]; then
  mkdir -p o
  (cd o && find ../lvgl/src -name '*.c' -print0 | xargs -0 -P4 -n40 gcc -I"$src" -I../lvgl -DLV_CONF_INCLUDE_SIMPLE -O1 -c)
  ar rcs lvgl.a o/*.o
fi
for f in "$src"/font_*.c; do gcc $F -c "$f" -o "$(basename "$f" .c).o"; done
g++ $F -Wall -fsanitize=address,undefined "$here/sim.cpp" "$src/ui.cpp" "$src/prices.cpp" "$src/charge.cpp" font_*.o lvgl.a -lm -o sim
APP_BIN=$(ls "$here"/../release/firmware-v*.bin) USB_BIN="$here/../release/PowerGridDisplay.bin" ./sim
python3 - <<'P'
from PIL import Image; import glob
fs = sorted(glob.glob('[0-9]*.ppm')); im = Image.new('RGB', (6*360, 3*660), '#777')
for i, f in enumerate(fs): im.paste(Image.open(f).resize((344, 640), 0), (i % 6*360+8, i//6*660+10))
im.save('all.png')
P
