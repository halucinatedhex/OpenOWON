# OpenOWON Link: the meter on your Wi-Fi

An ESP32-C3 board fitted inside the meter in place of its USB board. It
puts the meter on your Wi-Fi with a page you open in any browser, from a
phone or a computer:

- the reading, large and live, with every control and setting;
- a plot with lin/log axes and selectable traces, statistics and a
  histogram over any stretch of time you pick;
- installing OpenOWON updates (and stock) without a computer.

The meter's USB port keeps working, now through the C3: the installer app,
its Live view and SCPI tools see the meter as before.

It is optional, and a hardware modification: you open the meter and solder
a small board. If you only want the page on your computer, the installer
app's **Live view** shows the same page over the USB cable with nothing to
build ([install guide](install.md#live-view)).

## Where it stands

| Part | State |
| --- | --- |
| The page over Wi-Fi, Wi-Fi setup from a phone | **working** in the developer's meter (since 2026-12-04) |
| USB through the C3 (installer app, `*IDN?`, `MEAS?`) | **working**; opening the port doesn't reset anything |
| Installing meter firmware through the C3's USB | **working** with `serial-update.py --reset` (2026-12-06: rc1 and rc4, 18/18 packs, no power button; the Link reclaims the meter afterwards). Not yet from the installer app's button, nor from stock (meter off, then on). Earlier that day nothing came through: a battery-board-to-digital-board cable was partly unplugged |
| Updating the C3 over its own USB in the meter (`link-flash.sh`) | **working** (2026-12-06; Wi-Fi settings kept; `/api/status` shows the new build ID) |
| Installing from the page over Wi-Fi | **working** (2026-12-06): OpenOWON rc7 over rc6 with no power button, and stock V4.9.1 put back; from stock it waits for a power cycle |
| Updating the Link from the page | **working** (2026-12-06: link-0.2.0-rc6 over Wi-Fi; Wi-Fi settings kept; it reclaims the meter). Slow: about a minute to upload and restart, with no progress shown yet |
| Flash Link in the installer app | **working** (2026-12-06: the C3 read back identical to the image; Wi-Fi erased as designed, setup from a phone then joined the home network. 2026-12-07: link-0.2.0-rc9 from a packaged app, Wi-Fi set up from the meter). Close any other program using the Link's port first: an old installer window left open had it too |
| Live view in the installer app, on the Link's port | points to the Link's own page (its address from the C3's MAC) and offers to open it: through the Link's USB the readings go to that page, not to the computer (2026-12-07) |
| Recovering by itself | **working** (2026-12-07, rc9): link mode switched off over USB, the page's readings came back in ~3 s. An unanswered query can no longer freeze the C3 (rc7 and older: the meter's status line kept it waiting; USB got nothing, the C3 stuck "probing" until reset) |
| SCPI over TCP, port 5025 | **working** (2026-12-06): `*IDN?`, `FUNC?`, `MEAS1?`, `SAVE:COUN?` answer in 25-160 ms; `DOWNLOAD` refused; advertised as `_scpi-raw._tcp`. sigrok and RustyMeter not yet run against it |
| Readings with Wi-Fi on | **good** (owner's bench, 2026-12-06: the noise check with the Link on Wi-Fi) |
| Wi-Fi staying up in the meter | **open**: 2026-12-06 the C3 dropped off Wi-Fi (no ping, no page) for 10+ minutes while USB kept working, and came back only after a restart (then −46 dBm, so not the signal). The restart lost the event log; cause unknown. Watched for 3 hours after (534 checks every 20 s): no drop; one failed first join after a restart (reason 34, missed ACKs at −76 dBm), rejoined by itself 12 s after boot |

## What you need

| Part | What |
| --- | --- |
| ESP32-C3 Super Mini | the Link itself |
| D1 | 1N5819 or SS14 Schottky diode: the meter's 5 V into the C3, never the computer's 5 V back onto the meter |
| J1 | JST XH 5-pin (2.5 mm): a header for the meter's original cable on perfboard, or a plug on the C3's own wires into CO2 with the holder |
| holder | 3D-printed, [`hardware/openowon-esp32-holder.stl`](../hardware/openowon-esp32-holder.stl) (46 × 27.5 × 20 mm; CAD source [on Onshape](https://cad.onshape.com/documents/91628394608e5586f246cb80/w/e9e487b2ec21095feabc7493/e/c9943abd643cd7a11c415283)): holds the C3 on the old USB board's two screw posts, with its USB-C at the case's USB hole. Or perfboard (0.1"), cut to the old board's outline |
| optional: one wire | from the C3's GPIO10 to the debug header CO5's RST pin: lets the Link restart the meter itself (see below) |

You also need OpenOWON 0.2.0 or later on the meter: install it first,
with the meter's own USB board still fitted ([install guide](install.md)).

## Build it

The meter's USB board (`xdm1041_port_usb_v1.3`, a CH340) only carries
data: the battery charges through its own 5 V barrel jack. So the C3 takes
its place. The 5-wire cable from the main board's **CO2** plugs into J1
next to the C3, and the C3's USB-C goes out through the case's USB hole.
Keep the old board: refitting it is just moving the plug back.

![Wiring: the meter's 5-pin cable to the ESP32-C3 Super Mini, top view. Meter TX to GPIO6, meter RX to GPIO7, GND to G, 5V through a Schottky diode to 5V; VDC not connected.](link-wiring-simple.svg)

Four wires and one diode. The diode (band toward the C3) lets the meter
power the C3 but stops the computer's USB 5 V flowing back into the meter
while it is off. The full schematic, with J1 and the optional reset wire,
is [link-wiring.svg](link-wiring.svg).

| C3 pin | Goes to |
| --- | --- |
| 5V | CO2 5V, through D1 (anode to CO2) |
| GND | CO2 GND |
| GPIO7 (TX) | CO2 RX (the meter's PA10) |
| GPIO6 (RX) | CO2 TX (the meter's PA9) |
| GPIO10 (optional) | CO5 RST |
| USB-C | out through the case hole |

No resistors: the serial lines connect directly. CO2 is labelled
`VDC · GND · RX · TX · 5V`; VDC is not connected (it powered the old board).
The meter switches CO2's 5 V off with the meter, so the C3 draws nothing
from the meter while it is off.

1. **Flash the C3 first**, on the bench: plug it into the computer, open
   the installer app, choose its port (listed as "(meter, OpenOWON Link)"),
   press **Flash Link**. The app writes only to an ESP32-C3's own USB port.
2. **Fit it** with the meter **unplugged and switched off**: remove the
   USB board, screw the holder (or the perfboard) onto its two posts with
   the same screws. On perfboard, plug the CO2 cable into J1; with the
   holder, the C3's four wires end in a 5-pin JST XH plug that goes
   straight into CO2.
3. **Before closing the case,** check every cable you moved is fully
   seated, above all the one between the battery board and the digital
   board: partly unplugged, the meter still drew its boot screen but its
   serial traffic failed (2026-12-06).
4. **Switch on.** The meter starts as usual; a few seconds later the Link
   has claimed the meter, and Utility shows **WI-FI** and **WI-FI SETUP**
   (they appear only with a Link fitted). `http://<name>.local/` shows the
   reading; on a phone the page is one scrolling column.

| The C3 in the holder | The holder in the meter, where the USB board was |
| --- | --- |
| ![The ESP32-C3 Super Mini in the 3D-printed holder, its four wires coming out of the back](photos/link_holder.jpg) | ![The holder screwed onto the old USB board's two posts inside the case, its wires running to the 5-pin plug](photos/link_holder_fitted.jpg) |

**The reset wire** matters only when OpenOWON isn't running on the meter
(installing over stock, or after an install that stopped): a running
OpenOWON restarts itself into the bootloader for every update. Without the
wire those cases need you at the power button (the installer asks you to
switch the meter on); with it the Link restarts the meter itself, and the
page's **Recover** works.

## First start: Wi-Fi setup

The first time, or whenever no saved network is in range:

1. The meter's **Utility → WI-FI SETUP** page shows the setup network
   (`OpenOWON-Setup-<name>`), its password, and two QR codes: point a phone
   camera at the left one to join; the right one opens the setup page.
2. The setup page lists the networks it can see (strongest first). Pick
   one, type its password, choose a name for the meter (lower-case letters,
   digits, hyphens), Connect. It tries while the setup network stays up and
   tells you the result in place: the new address, or why it failed.
3. Open `http://<name>.local/` from any device on that network.

It remembers up to five networks and joins the strongest in range. If
none connects within 20 s at power-on, or a connection stays down for
2 minutes, setup mode starts by itself, and it keeps trying the saved
networks in the background. **F1 SETUP** on the meter's Wi-Fi page, or
"Change network…" in the page's settings, forces it. Utility → WI-FI turns
the radio off (USB keeps working; it saves the battery).

**Range:** the Link transmits at 5 dBm. Inside the case the Super Mini
only joins reliably at low power (at 8.5 dBm and above, joins time out),
which is enough for a meter in the same room as its router.

## Updating the meter with the Link fitted

Over USB, as without the Link: plug the Link's USB-C into the computer and
use the installer app (or `scripts/serial-update.py`) with the Link's port
(`/dev/cu.usbmodem…` on a Mac, listed as "(meter, OpenOWON Link)"). With
OpenOWON running, the meter restarts itself into its bootloader: no power
button. The Link passes the bootloader's traffic straight through while
the installer talks, then finds the new firmware by itself (rc1, rc4 and
rc5 went on this way on 2026-12-06).

If an install stops part-way the meter has no firmware until the next
complete install (it shows the bootloader's full progress bar, then
nothing). Install again: meter off, start the installer, switch the meter
on when asked. Without the reset wire that needs you at the power button;
the meter's original USB board works for this too.

## Installing and updating from the page

⚙ → Firmware → **Choose a firmware file…**, then pick any of these; the page
says what it is and offers the one thing to do with it:

| You choose | The page offers |
| --- | --- |
| an OpenOWON release for the meter (`OpenOWON-…-xdm1241.bin`) | **Install on the meter**, after a confirmation that says what is erased |
| a Link update (`OpenOWON-Link-…-c3-update.bin`) | **Update the Link** (keeps its Wi-Fi settings) |
| OWON's stock firmware (`XDM1041_OS_V4.9.1_20260111.bin`) | **Keep it as the way back**; once kept, **Put stock back…** restores it on the meter |
| the Link's full image (`…-c3-full.bin`) | nothing: that one is for Flash Link, over USB |

- **The way back, once:** before its first install the Link asks for stock
  V4.9.1 (it checks the SHA-256) and keeps it, so it can always put stock
  back. The OpenOWON download has it in `firmware/`.
- **With OpenOWON running,** the meter restarts into its bootloader by
  itself. Otherwise (stock, or after an install that stopped) the page asks
  you to switch the meter off and on; with the reset wire fitted, tick the
  box and the Link does it.
- The Link checks every file again as the installer does: linked at
  0x08002800, ends before 0x08030000 (stock: 0x0803D800), not V2.1.2.
- **Save the calibration list** (the link below) if you like.

Every install erases OpenOWON's settings, recordings and saved readings
(the bootloader erases the whole application area). Calibration is never
touched: the Link can only send the application area.

## Updating the Link

Either:

- **From the page:** ⚙ → Firmware → **Choose a firmware file…**, with
  `OpenOWON-Link-<version>-c3-update.bin` from the
  [release](https://github.com/halucinatedhex/OpenOWON/releases). The Link
  restarts with it; Wi-Fi settings stay.
- **Over USB:** the installer app's **Flash Link**, with the Link's USB-C
  plugged into the computer (the app carries that release's full image).
  This writes the whole C3, so its Wi-Fi settings are erased and it starts
  its setup network: set up Wi-Fi again.

## SCPI over the network (port 5025)

The Link also takes SCPI over Wi-Fi on **TCP port 5025**, the raw-socket
convention instrument software uses, so programs that talk to the meter
over USB can reach it over the network. It advertises itself on mDNS as
`_scpi-raw._tcp`. Send a line ending in a newline; a query's answer comes
back as a line; a command without `?` gets nothing back, as on USB.

```sh
nc openowon-86e0.local 5025          # then type *IDN? and Enter
```

- **One client at a time.** A second waits until the first disconnects;
  a client silent for 10 minutes is dropped.
- **The same allowlist as the page:** measuring, ranges, settings,
  recording, saved readings (`SAVE:DATA?`). Nothing that enters the
  bootloader or writes calibration (`DOWNLOAD`, `INT:START`, `CAL:USER`...)
  is ever sent; refused lines get no answer. Installs stay on USB and the
  page.
- **OpenOWON only**, and not during an install: a stock meter gets nothing
  over the network.
- A reply is at most 4 KB: fetch a long recording in pieces
  (`LOG:DATA? 0,200`, `LOG:DATA? 200,200`, ...).

**sigrok** (`sigrok-cli`, PulseView) has an OWON driver, `scpi-dmm`, and
connects over TCP with `conn=tcp-raw/<host>/<port>`:

```sh
sigrok-cli --driver=scpi-dmm:conn=tcp-raw/openowon-86e0.local/5025 --continuous
```

Its model list has the **XDM1041** (and XDM2041), matched exactly against
`*IDN?`, so an XDM1041 running OpenOWON is recognised; an **XDM1241**
isn't yet (it needs one line in libsigrok's `scpi-dmm` table). The
commands it sends (`SYST:REM`, `CONF:...`, `FUNC?`, `MEAS1?`) all work over
the port (tested 2026-12-06 with those commands; sigrok itself not yet
run against it).

**RustyMeter** opens serial ports only. Give it one that leads to the
port: on macOS or Linux,

```sh
socat pty,link=/tmp/owon,raw,echo=0 tcp:openowon-86e0.local:5025
```

then choose `/tmp/owon` in RustyMeter. On Windows a virtual COM port
bridged to TCP does the same (com0com with a TCP bridge, for example).
Not yet tried with RustyMeter.

## What the Link never does

- send the bootloader's calibration area, `DOWNLOAD`, `VERSION <arg>`,
  `INT:START`, `MODEL`, `PROduce` or the hidden menus' keys. The page's
  commands pass an allowlist (`esp32/lib/linkutil`); the installer has no
  way to build another area (`esp32/lib/mupd`, and a test fails if it ever
  sends area 2);
- hold the meter in reset: GPIO10 is open drain and released at power-up,
  before anything else runs;
- change what USB tools see while it isn't talking to the meter.

## Troubleshooting

- **The page answers slowly or not at all, the C3 still on the network:** fixed 2026-12-06 (a page that stopped reading, a phone's tab whose setup network had closed, held up the C3's web server). Update the Link.
- **The page shows no readings, or the installer says the meter didn't answer, through a Link older than 0.2.0:** reset the Link (unplug it, or switch the meter off with USB unplugged), then update it. Fixed in 0.2.0.
- **After the case has been open,** check the cable between the battery board and the digital board is fully seated. Found partly unplugged on 2026-12-06, in a session where the meter drew its boot screen but serial traffic failed (the cable is the suspect, not proven).

- **No WI-FI rows in Utility:** the meter hasn't heard from a Link since it
  was switched on. Check the CO2 cable in J1, and that the C3 was flashed.
- **It won't join your network:** `http://<name>.local/api/wifilog` (or the
  setup network's page) lists the last 16 events: each attempt with the
  network's signal, each failure with its reason code, each connect.

---

## For developers

Design: [`superpowers/specs/2026-12-04-openowon-link-design.md`](superpowers/specs/2026-12-04-openowon-link-design.md).
Backlog B42 (and B43's reset wire).

### The page without an ESP32

The installer app's **Live view** runs `scripts/link-bridge.py` as a
`LiveServer` over the meter's USB cable and hides what only the ESP32 does
(Wi-Fi, installs). From a clone:

```sh
make -C tools pipe
scripts/link-bridge.py --pipe build/meter-pipe          # the real firmware, simulated input
~/.platformio/penv/bin/python scripts/link-bridge.py --port /dev/cu.usbserial-XXXX   # the meter itself
open http://localhost:8080/
```

`--port` needs OpenOWON 0.2.0 or later on the meter. The bridge claims the
link, so the meter streams; it releases it on exit (Ctrl-C). It refuses
installs. `scripts/link-bridge.py --sim` needs nothing.

### Firmware notes

- The computer-side bridge runs on the C3's built-in USB serial port; its
  log goes to UART0 (GPIO21, unconnected in the meter). Opening the port
  with pyserial's defaults does not reset the C3 (checked by its uptime in
  `/api/status`).
- The GD32's TX idles at 2.85 V, which the C3 reads as high (it needs
  ~2.5 V); the C3's 3.3 V is fine on the GD32's RX (PA10 tolerates 5 V).
  The GD32's internal pull-up holds its RX idle while the C3 boots
  (`GPIO_MODE_IPU` in `lib/hal/hal.c`).
- **Transmit power:** with the router at -40 dBm: full power, nothing
  connects; 8.5 dBm, the setup network works but every join fails
  (authentication and association time out); 7 dBm joins at the second
  attempt; 5 dBm at the first (`LINK_WIFI_MAX_TX_QDBM` in
  `esp32/src/board.h`).
- **Measured on the developer's meter (2026-12-04):** meter on, no USB:
  VDC and 5V 4.5 V, TX 2.85 V. Meter off: VDC and 5V fall to 0.
- The schematic is drawn by `scripts/link-wiring.py`: edit it, then
  `python3 scripts/link-wiring.py /tmp/w.svg docs/link-wiring.svg`.

### Building

`make link-fw` builds the C3 firmware; `scripts/link-flash.sh
/dev/cu.usbmodemXXXX` flashes it (an Espressif port only, `--chip
esp32c3`; PlatformIO's own upload target is blocked by the project's flash
guard). `make link-release` writes the release images to `build/link/`:
`OpenOWON-Link-<ver>-c3-full.bin` (merged at 0x0, for a first flash) and
`-c3-update.bin` (the app, for the page's update), each with a `.sha256`.
The release workflow (`.github/workflows/installer.yml`, job `link`) builds
and attaches them and bundles the full image into the installer apps.

`make link-fw` installs ESP-IDF through PlatformIO on first use (about
5 GB). ESP-IDF 6.1's Python tools need Python 3.10 or newer, but
PlatformIO creates their environment with its own Python, which on macOS
may be Apple's 3.9: the install then fails quietly and the build stops at
`No module named 'idf_component_manager'`. Fix, once (Homebrew Python):

```sh
V=~/.platformio/penv/.espidf-6.1.0
/opt/homebrew/bin/python3.13 -m venv --clear $V
$V/bin/python -m pip install "urllib3<2" "cryptography~=46.0.0" "pyparsing>=3.1.0,<4" \
    "idf-component-manager~=3.1" "esp-idf-kconfig~=3.13.0" "pydantic~=2.12.0" "chardet>=3.0.2,<4"
PV=$($V/bin/python -c "import sys;print('{0}.{1}.{2}-{3}.{4}'.format(*sys.version_info))")
printf '{"version": "1.0.0", "python_version": "%s"}' "$PV" > $V/pio-idf-venv.json
```

The package list is what PlatformIO's `espidf.py` installs; the JSON file
stops it recreating the environment on 3.9. A Homebrew upgrade of Python
3.13 undoes this: run it again.

### Bring-up checks for a new build

1. Flash the C3 on the bench and watch its console (`pio device monitor -d
   esp32`): with no saved network it starts setup mode at once and prints
   the setup network's password.
2. If fitting the reset wire, scope GPIO10 through a C3 power-up and a
   reset: it must never go high or pulse low by itself (open drain, released).
3. Fitted and switched on: Utility shows WI-FI; `*IDN?` over the C3's USB.
4. An install with the installer app through the C3's USB.
5. **Noise:** shorted leads on DC V 50 mV and 5 V, and on ohms, with Wi-Fi
   on and off (Utility → WI-FI). Readings must not change.
6. **Range:** the signal from inside the case where the meter lives.

### Where the code is

| What | Where | Tested by |
| --- | --- | --- |
| The meter's side | `lib/app/link.c`, `setreg.c`, `wifipage.c` | `test/test_app` (link, settings, Wi-Fi page) |
| Stream parser | `esp32/lib/linkproto` | `test/test_link_proto` |
| UART sharing | `esp32/lib/mux` | `test/test_link_mux` |
| Backlog and frames | `esp32/lib/ring` | `test/test_link_ring` (+ the page's frame test) |
| Installer | `esp32/lib/mupd` | `test/test_link_mupd` (a simulated bootloader) |
| Wi-Fi setup, QR codes | `esp32/lib/wsetup` (+ `lib/qr`, Nayuki, MIT) | `test/test_link_wsetup` |
| Allowlist, JSON | `esp32/lib/linkutil` | `test/test_link_util`, and the bridge's parity test |
| ESP-IDF glue | `esp32/src` | the bench |
| The page | `esp32/web` | `scripts/test-web.sh` (core and a stub-DOM smoke run) |
| The bridge | `scripts/link-bridge.py` | `scripts/test_link_bridge.py` |
| Release images | `scripts/link-release.sh` | its own checks, `esptool image-info` |
| Flash Link | `scripts/openowon-installer.py` | `scripts/test_openowon_installer.py` |

`make check` runs all of the above except the ESP-IDF build (`make link-fw`).
