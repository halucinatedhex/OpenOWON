#!/usr/bin/env bash
# Flash OpenOWON Link onto an ESP32-C3 over its own USB port (docs/link.md).
#
#     scripts/link-flash.sh /dev/cu.usbmodemXXXX     (build first: make link-fw)
#
# Only ever an ESP32-C3, never the meter:
#   - the port must be an Espressif USB device (VID 0x303A, the C3's own
#     USB-Serial/JTAG), so nothing is sent to the meter's CH340 port;
#   - esptool runs with --chip esp32c3 and refuses any other chip. It has no
#     way to reach the GD32.
# The same four images, at the same offsets, as `pio run -e c3 -t upload`.
set -euo pipefail

PORT="${1:-}"
[[ -n "$PORT" ]] || { echo "usage: $0 PORT   (the C3's USB port, e.g. /dev/cu.usbmodem3101)" >&2; exit 2; }

HERE="$(cd "$(dirname "$0")/.." && pwd)"
B="$HERE/esp32/.pio/build/c3"
for f in bootloader.bin partitions.bin ota_data_initial.bin firmware.bin; do
    [[ -f "$B/$f" ]] || { echo "missing $B/$f: run make link-fw first" >&2; exit 2; }
done

PY="$HOME/.platformio/penv/bin/python"
ESPTOOL="$HOME/.platformio/packages/tool-esptool/esptool"
[[ -x "$ESPTOOL" ]] || { echo "esptool not found ($ESPTOOL): run make link-fw once" >&2; exit 2; }

# The port must belong to an Espressif USB device.
if ! "$PY" - "$PORT" <<'EOF'
import sys
from serial.tools import list_ports
want = sys.argv[1]
for p in list_ports.comports():
    if p.device == want:
        sys.exit(0 if p.vid == 0x303A else 1)
sys.exit(1)
EOF
then
    echo "refusing $PORT: not an ESP32-C3's own USB port (Espressif VID 0x303A)." >&2
    echo "The meter's port (CH340, usbserial) is never flashed by this script." >&2
    exit 2
fi

exec "$ESPTOOL" --chip esp32c3 --port "$PORT" --baud 460800 write-flash \
    0x0     "$B/bootloader.bin" \
    0x8000  "$B/partitions.bin" \
    0xf000  "$B/ota_data_initial.bin" \
    0x20000 "$B/firmware.bin"
