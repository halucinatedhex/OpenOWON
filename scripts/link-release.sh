#!/usr/bin/env bash
# OpenOWON Link release images, for an ESP32-C3 (docs/link.md):
#
#   build/link/OpenOWON-Link-<ver>-c3-full.bin     a first flash: bootloader,
#       partition table, OTA data and the app merged at 0x0 (what
#       scripts/link-flash.sh writes, in one file). The installer app's
#       Flash Link writes this at 0x0.
#   build/link/OpenOWON-Link-<ver>-c3-update.bin   the app alone: what the
#       page's "Link firmware update" takes (esp_ota into the next slot).
#
# plus a .sha256 for each. <ver> is VERSION, or APP_VERSION's number from
# lib/app/app.h. Builds first unless --no-build (make link-fw).
#
#   scripts/link-release.sh [--no-build]
set -euo pipefail

HERE="$(cd "$(dirname "$0")/.." && pwd)"
B="$HERE/esp32/.pio/build/c3"
OUT="$HERE/build/link"

if [[ "${1:-}" != "--no-build" ]]; then
    make -C "$HERE" link-fw
fi
for f in bootloader.bin partitions.bin ota_data_initial.bin firmware.bin; do
    [[ -f "$B/$f" ]] || { echo "missing $B/$f: run make link-fw first" >&2; exit 2; }
done

V="${VERSION:-$(sed -n 's/^#define APP_VERSION "OpenOWON-\([^"]*\)".*/\1/p' "$HERE/lib/app/app.h")}"
[[ -n "$V" ]] || { echo "no version: set VERSION" >&2; exit 2; }

# esptool: $ESPTOOL, PlatformIO's, one on PATH (pip install esptool), or the module.
if [[ -n "${ESPTOOL:-}" ]]; then ET=("$ESPTOOL")
elif [[ -x "$HOME/.platformio/packages/tool-esptool/esptool" ]]; then ET=("$HOME/.platformio/packages/tool-esptool/esptool")
elif command -v esptool >/dev/null; then ET=(esptool)
else ET=(python3 -m esptool); fi

mkdir -p "$OUT"
FULL="$OUT/OpenOWON-Link-$V-c3-full.bin"
UPD="$OUT/OpenOWON-Link-$V-c3-update.bin"
"${ET[@]}" --chip esp32c3 merge-bin -o "$FULL" \
    0x0     "$B/bootloader.bin" \
    0x8000  "$B/partitions.bin" \
    0xf000  "$B/ota_data_initial.bin" \
    0x20000 "$B/firmware.bin" >/dev/null
cp "$B/firmware.bin" "$UPD"

# Checks: both start with the ESP image magic; the app fits an OTA slot
# (0x180000, esp32/partitions.csv); the full image stays below the meter-image
# partitions (0x320000), which a first flash must never overwrite.
python3 - "$FULL" "$UPD" <<'EOF'
import sys
full, upd = (open(p, "rb").read() for p in sys.argv[1:3])
assert full[0] == 0xE9, "full image: no ESP image magic at 0x0"
assert upd[0] == 0xE9, "update image: no ESP image magic"
assert len(upd) <= 0x180000, f"update image {len(upd)} bytes: larger than an OTA slot"
assert len(full) <= 0x320000, f"full image {len(full)} bytes: would reach the meterimg partition"
assert full[0x20000:0x20000 + len(upd)] == upd, "full image: the app isn't at 0x20000"
print(f"full {len(full):,} bytes, update {len(upd):,} bytes: checked")
EOF

for f in "$FULL" "$UPD"; do
    (cd "$OUT" && shasum -a 256 "$(basename "$f")" > "$(basename "$f").sha256")
done
ls -1 "$OUT"
