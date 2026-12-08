# OpenOWON Link: the meter on your Wi-Fi

An ESP32-C3 Super Mini inside the meter, in place of its USB board. It
gives you:

- a live page in any browser, phone or computer: the reading, every
  setting, statistics, a histogram and a trend plot (**Clear** starts
  those afresh in your browser; reloading the page brings the history
  back);
- SCPI over the network on TCP port 5025;
- installing OpenOWON, or putting stock back, from the page.

USB keeps working through it, so the installer app and SCPI tools work as
before.

It's a hardware mod: you open the meter and solder four wires. If you only
want the page on your computer, the installer app's **Live view** shows it
over the USB cable with nothing to build ([install guide](install.md#live-view)).

## What you need

| Part | Notes |
| --- | --- |
| ESP32-C3 Super Mini | |
| Schottky diode, 1N5819 or SS14 | lets the meter power the C3, and stops the computer's USB 5 V reaching the meter |
| 5-pin JST XH plug (2.5 mm) and four wires | into the meter's CO2 socket |
| Holder | 3D-printed: [STL](../hardware/openowon-esp32-holder.stl), [CAD source on Onshape](https://cad.onshape.com/documents/91628394608e5586f246cb80/w/e9e487b2ec21095feabc7493/e/c9943abd643cd7a11c415283). It screws onto the old USB board's two posts, with the C3's USB-C at the case's USB hole. Perfboard cut to the old board's shape works too |
| Optional: one more wire | C3 GPIO10 to the debug header CO5's RST pin ([the reset wire](#the-reset-wire)) |

Install OpenOWON 0.2.0 or later first, with the meter's own USB board
still fitted ([install guide](install.md)).

## Build it

![Wiring: the meter's 5-pin cable to the ESP32-C3 Super Mini, top view. Meter TX to GPIO6, meter RX to GPIO7, GND to G, 5V through a Schottky diode to 5V; VDC not connected.](link-wiring-simple.svg)

| C3 pin | Meter |
| --- | --- |
| 5V | CO2 5V, through the diode (band toward the C3) |
| GND | CO2 GND |
| GPIO7 | CO2 RX |
| GPIO6 | CO2 TX |
| GPIO10 (optional) | CO5 RST |

CO2 is labelled `VDC · GND · RX · TX · 5V`. Leave VDC unconnected. No
resistors are needed. Full schematic: [link-wiring.svg](link-wiring.svg).

1. **Flash the C3** before fitting it: plug it into the computer, open the
   installer app, choose its port and press **Flash Link**.
2. **Fit it** with the meter switched off and unplugged: unscrew the USB
   board, screw the holder onto the same two posts, and plug the C3's lead
   into CO2. Keep the old board; putting it back is just moving the plug.
3. **Check the cables** before closing the case, above all the one between
   the battery board and the digital board. Partly unplugged, the meter
   still starts but its serial port doesn't work.
4. **Switch on.** After a few seconds Utility shows **WI-FI** and
   **WI-FI SETUP**: the meter has found the Link.

| The C3 in the holder | The holder in the meter |
| --- | --- |
| ![The ESP32-C3 Super Mini in the 3D-printed holder, its four wires coming out of the back](photos/link_holder.jpg) | ![The holder screwed onto the old USB board's two posts inside the case, its wires running to the 5-pin plug](photos/link_holder_fitted.jpg) |

### The reset wire

Only needed when OpenOWON isn't running on the meter: installing over
stock, or after an install that stopped. Without it you switch the meter
on when asked; with it the Link restarts the meter itself.

## Wi-Fi setup

1. On the meter, **Utility → WI-FI SETUP** shows a setup network
   (password `openowon`) and two QR codes. Scan the left one with your
   phone to join it, then the right one to open the setup page.
2. Pick your network, type its password, choose a name for the meter
   (lower-case letters, digits, hyphens) and press **Connect**. The page
   shows the new address, or why it failed.
3. Open `http://<name>.local/` on any device on that network.

When the page opens it also sets the meter's clock from that device if
the clock isn't set or has drifted (it asks first if it's more than 5
minutes out).

The Link remembers five networks and joins the strongest. If none
connects, setup mode starts by itself. **F1 SETUP** on the meter's Wi-Fi
page, or "Change network…" in the page's settings, starts it any time.
Utility → **WI-FI** turns the radio off; USB keeps working.

The Link transmits at low power (higher power fails to connect from inside
the case). That's enough for a meter in the same room as the router.

## Updating

**The meter:**

- **Over USB:** plug the Link's USB-C into the computer and use the
  installer app as usual, choosing the port listed as "OpenOWON Link".
- **From the page:** ⚙ → Firmware → **Choose a firmware file…**, then
  `OpenOWON-<version>-xdm1241.bin`.

**The Link:**

- **From the page:** the same, with `OpenOWON-Link-<version>-c3-update.bin`.
  It keeps the Wi-Fi settings. It takes about a minute with nothing shown;
  then reload the page.
- **Over USB:** the installer app's **Flash Link**. This erases the Wi-Fi
  settings, so set Wi-Fi up again afterwards.

**Putting stock back from the page:** before its first install the Link
asks for OWON's stock file, `XDM1041_OS_V4.9.1_20260111.bin` (in the
repo's [`firmware/`](../firmware/)), and keeps it. **Put stock back…** then
restores it.

With OpenOWON running, no power button is needed. Every install clears
OpenOWON's settings, recordings and saved readings; calibration is never
touched. If an install stops part-way, the meter shows a full progress bar
and then nothing: install again, switching the meter on when asked.

## SCPI over the network (port 5025)

Programs that talk to the meter over USB can use TCP port 5025 instead
(advertised as `_scpi-raw._tcp`). Send one command per line; a query gets
one line back.

```sh
nc <name>.local 5025        # then type *IDN? and Enter
```

- One client at a time. A client silent for 10 minutes is disconnected.
- Commands that could enter the bootloader or touch calibration are
  refused, with no reply. Installs go through USB or the page.
- Replies are at most 4 KB: fetch long recordings in pieces
  (`LOG:DATA? 0,200`, `LOG:DATA? 200,200`, …).
- It answers only when OpenOWON is on the meter.

**sigrok:** `sigrok-cli --driver=scpi-dmm:conn=tcp-raw/<name>.local/5025 --continuous`.
sigrok knows the XDM1041; the XDM1241 isn't in its model list yet.

**RustyMeter** opens only serial ports, so give it one that leads to the
network port. On macOS or Linux:
`socat pty,link=/tmp/owon,raw,echo=0 tcp:<name>.local:5025`, then choose
`/tmp/owon`. On Windows, use a virtual COM port bridged to TCP (com0com,
for example).

The commands both programs send work over the port. Neither program has
been run against it yet, so reports are welcome.

## Troubleshooting

- **No WI-FI rows in Utility:** the meter hasn't found the Link. Check the
  plug in CO2, and that the C3 was flashed.
- **It won't join your network:** `http://<name>.local/api/wifilog`, or
  the setup page, lists the last 48 Wi-Fi events with their reasons. A
  weak signal (rssi below about −75) with timeouts suggests trying more
  transmit power (Hardware notes below); at the router, joins that fail
  only at higher power point the other way.
- **The page stops answering but USB still works:** switch the meter off
  and on.
- **Strange serial errors after the case was open:** check the cable
  between the battery board and the digital board.

---

## For developers

Design: [`superpowers/specs/2026-12-04-openowon-link-design.md`](superpowers/specs/2026-12-04-openowon-link-design.md)
(backlog B42; the reset wire is B43).

**What the Link never does:**

- send the bootloader's calibration area. The installer can't build
  another area (`esp32/lib/mupd`; a test fails if it ever sends area 2);
- send `DOWNLOAD`, `VERSION <arg>`, `INT:START`, `MODEL`, `PROduce` or the
  hidden menus' keys. Page and network commands pass an allowlist
  (`esp32/lib/linkutil`);
- hold the meter in reset. GPIO10 is open drain and released at power-up.

### The page without an ESP32

The installer app's Live view runs `scripts/link-bridge.py` over the
meter's USB cable and hides what only the ESP32 does (Wi-Fi, installs).
From a clone:

```sh
make -C tools pipe
scripts/link-bridge.py --pipe build/meter-pipe          # the real firmware, simulated input
~/.platformio/penv/bin/python scripts/link-bridge.py --port /dev/cu.usbserial-XXXX   # the meter
open http://localhost:8080/
```

`scripts/link-bridge.py --sim` needs nothing. With `--port`, the bridge
claims link mode and releases it on exit.

### Building

`make link-fw` builds the C3 firmware. `scripts/link-flash.sh
/dev/cu.usbmodemXXXX` flashes it; it accepts only an Espressif port, and
PlatformIO's own upload is blocked by the project's flash guard.
`make link-release` writes `OpenOWON-Link-<ver>-c3-full.bin` (merged at
0x0) and `-c3-update.bin` (the app alone) to `build/link/`, each with a
`.sha256`. The release workflow (`.github/workflows/installer.yml`, job
`link`) attaches them and bundles the full image into the installer apps.

The first `make link-fw` installs ESP-IDF through PlatformIO (about 5 GB).
ESP-IDF 6.1's tools need Python 3.10 or newer. On macOS PlatformIO may use
Apple's 3.9: the install then fails quietly and the build stops at
`No module named 'idf_component_manager'`. Fix it once with Homebrew
Python (again after a Homebrew upgrade of 3.13):

```sh
V=~/.platformio/penv/.espidf-6.1.0
/opt/homebrew/bin/python3.13 -m venv --clear $V
$V/bin/python -m pip install "urllib3<2" "cryptography~=46.0.0" "pyparsing>=3.1.0,<4" \
    "idf-component-manager~=3.1" "esp-idf-kconfig~=3.13.0" "pydantic~=2.12.0" "chardet>=3.0.2,<4"
PV=$($V/bin/python -c "import sys;print('{0}.{1}.{2}-{3}.{4}'.format(*sys.version_info))")
printf '{"version": "1.0.0", "python_version": "%s"}' "$PV" > $V/pio-idf-venv.json
```

### Hardware notes

- The computer-side port is the C3's built-in USB serial; opening it
  doesn't reset the C3. Its log goes to UART0 (GPIO21, unconnected).
- The GD32's TX idles at 2.85 V, which the C3 reads as high. The C3's
  3.3 V is fine on the GD32's RX (PA10 tolerates 5 V).
- The meter switches CO2's 5 V off with the meter, so the C3 draws nothing
  from it while the meter is off.
- Transmit power is 5 dBm by default (`LINK_WIFI_MAX_TX_QDBM` in
  `esp32/src/board.h`): on 2026-12-04, at 8.5 dBm and above, joins timed
  out from inside the case. It's a setting saved on the C3:
  `curl -X POST -d '{"qdbm":34}' http://<name>.local/api/txpower` (0.25 dBm
  steps, 8-80) tries the level with two joins and saves it only if both
  work; if the Link ever falls back to setup mode, the saved level goes
  back to 5 dBm. `scripts/link-txsweep.py http://<name>.local` measures
  levels: for each, the C3 joins its network 10 times at that level
  (`/api/txtrial`), logs every attempt, then goes back to the saved level
  by itself, so a bad level can't leave it unreachable.
- `/api/wifilog` keeps the last 48 events, each with the power then in
  use, and the reason for the last restart (`B`; 9 is a brown-out).
- `scripts/link-wiring.py` draws the schematic:
  `python3 scripts/link-wiring.py /tmp/w.svg docs/link-wiring.svg`.

### Where the code is

| What | Where | Tested by |
| --- | --- | --- |
| The meter's side | `lib/app/link.c`, `setreg.c`, `wifipage.c` | `test/test_app` |
| Stream parser | `esp32/lib/linkproto` | `test/test_link_proto` |
| UART sharing | `esp32/lib/mux` | `test/test_link_mux` |
| Backlog and frames | `esp32/lib/ring` | `test/test_link_ring` |
| Installer | `esp32/lib/mupd` | `test/test_link_mupd` (a simulated bootloader) |
| Wi-Fi setup, QR codes | `esp32/lib/wsetup` (+ `lib/qr`, Nayuki, MIT) | `test/test_link_wsetup` |
| Allowlist, JSON | `esp32/lib/linkutil` | `test/test_link_util` |
| ESP-IDF glue | `esp32/src` | the bench |
| The page | `esp32/web` | `scripts/test-web.sh` |
| The bridge | `scripts/link-bridge.py` | `scripts/test_link_bridge.py` |
| Release images | `scripts/link-release.sh` | its own checks |
| Flash Link | `scripts/openowon-installer.py` | `scripts/test_openowon_installer.py` |

`make check` runs all of these except the ESP-IDF build.
