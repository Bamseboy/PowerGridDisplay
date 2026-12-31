#!/usr/bin/env bash
# Bygger och lägger en ny version i release/. Höj FW_VERSION i version.h först.
# Displayerna hittar den när release/ är pushad till main.
set -euo pipefail
cd "$(dirname "$0")/.."
src=firmware/PowerGridDisplay
v=$(sed -n 's/.*FW_VERSION = \([0-9]*\).*/\1/p' $src/version.h)
out=$(mktemp -d)
# LVGL_DIR pekar ut en egen kopia av lvgl 8.4.0, annars används profilen i sketch.yaml.
if [ -n "${LVGL_DIR:-}" ]; then
  arduino-cli compile -b 'esp32:esp32:esp32c6:CDCOnBoot=cdc,FlashSize=8M,PartitionScheme=default_8MB' \
    --library "$LVGL_DIR" --build-path "${BUILD_DIR:-$out/b}" --output-dir "$out" $src
else
  arduino-cli compile -m c6 --output-dir "$out" $src
fi
mkdir -p release; 
# Förra versionen ligger kvar, eftersom GitHub kan visa gamla version.json i några minuter.
for f in release/firmware-v*.bin; do
  case "$f" in "release/firmware-v$((v - 1)).bin"|'release/firmware-v*.bin') ;; *) rm -f "$f" ;; esac
done
cp "$out/PowerGridDisplay.ino.bin" "release/firmware-v$v.bin"
python3 - "$out/PowerGridDisplay.ino.merged.bin" "release/firmware-v$v.bin" "$v" <<'P'
import hashlib, json, sys
merged, app = open(sys.argv[1], 'rb').read(), open(sys.argv[2], 'rb').read()
assert merged[0x10000:0x10000 + len(app)] == app
open('release/PowerGridDisplay.bin', 'wb').write(merged[:0x10000 + len(app)])   # för USB, utan tom utfyllnad
json.dump({'version': int(sys.argv[3]), 'size': len(app), 'sha256': hashlib.sha256(app).hexdigest()}, open('release/version.json', 'w'))
P
rm -rf "$out" $src/build
cat release/version.json; echo
