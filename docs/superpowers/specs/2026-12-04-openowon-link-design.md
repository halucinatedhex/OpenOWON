# OpenOWON Link: an internal ESP32-C3 front end (design)

Status: design, 2026-12-04. Backlog B42 (and the update half of B43's idea).
Reference look: `2026-12-04-openowon-link-mockup.html` next to this file
(open it in a browser; it runs on simulated readings).

## Intent

The owner wants a **bigger, more ergonomic interface to the meter** that
looks good on video and in screen sharing: a large live reading,
scientific-quality plots, flexible statistics, a histogram, and **full
control of the meter** (every function and every setting). It must look
**slick, modern and high-end**. It lives **inside the meter**, with no box
hanging off it: "much more useful not having an extra box hanging off it".

What success looks like: open a browser on the meter's address, and the
page is good enough to put on screen in a video or a call. node1's
photoresistor run (EEVblog #312: a resistance logged for a long time) should
look great on it, log axis included.

## Goals

1. A web page served by an ESP32-C3 inside the meter, over Wi-Fi:
   - **Live reading**, large, with function, range, unit, flags (AUTO, HOLD,
     REL, math), bar graph, and the second display when it is on.
   - **Control of everything the front panel can do**: all functions,
     ranges and auto, speed S/M/F, Hold, REL, math (dB, dBm, statistics),
     second display, recording on the meter, and **every Utility setting**.
   - **Scientific plot** of the reading over time (details below).
   - **Statistics over a chosen range** and a **histogram** (details below).
   - **Themes**: Bench (dark, default), Studio (light), Synthwave, Paper
     (journal figure), Phosphor (green scope). The choice is remembered by
     the browser.
2. **The meter's USB port keeps working** exactly as today: scripts,
   PyVISA, OWON's software, `serial-update.py`.
3. **The ESP32 can install meter firmware** (OpenOWON or stock) uploaded
   through the page, with the same safety rules as `serial-update.py`.
4. **Reversible mod**: no cutting; the ESP32 plugs in between existing
   connectors (and onto the debug header for reset) and can be removed.
5. **A failed install is always recoverable from the page**, without
   opening the case (the reset wire, below).

## Non-goals

- Long-term storage on the ESP32 (no SD card, no logging to flash).
  **History lives in the page** (owner's decision); the ESP32 keeps only a
  short backlog in RAM so a refresh or a second viewer starts with recent
  data.
- Cloud, MQTT, Home Assistant, Bluetooth. Possible later; not now.
- Phones as the main screen. Laptop/desktop browsers are the target; the
  page should not break on a tablet, but is not designed for a phone.
- Any change to how the meter measures.

## Anti-goals (failure even if it "works")

- **Anything that can reach calibration.** The ESP32 must never send
  bootloader area 2, and never `DOWNLOAD`, `VERSION <arg>`, `INT:START`,
  or the hidden UTILITY-MATH / DUAL-UP-RANGE-DOWN menus (CLAUDE.md). Its
  own commands come from an allowlist.
- **Wi-Fi degrading readings.** Measure the noise floor with Wi-Fi on and
  off on DC V (shorted leads, 50 mV and 5 V ranges) and ohms; a visible
  increase is a bug to fix (layout, shielding, Wi-Fi power) before calling
  it done.
- **Draining the battery when the meter is off.** Settled: the meter's 5 V
  turns off with the meter (owner measured), so the ESP32 is unpowered
  when the meter is off.
- **Breaking the USB path** for people's existing tools.
- A page that looks like a hobby dashboard. The mockup sets the bar.

## Hardware (decided)

- **Board: ESP32-C3**, the owner's boards from AliExpress (listing not
  readable by tools; assumed "Super Mini": ESP32-C3, 4 MB flash, no PSRAM,
  native USB-C, ~22×18 mm). There is room in the case (owner).
- **Position: in the middle of the serial cable** between the meter's
  USB board (CH340) and the main board, on two UARTs:

  ```
  PC ─USB─ [OWON USB board, CH340] ─UART A─ [ESP32-C3] ─UART B─ [GD32 main board]
  ```

  The C3 has two UARTs; its console moves to its native USB (USB Serial/
  JTAG), which is also how it is flashed the first time.
- **Power**: the meter's 5 V on the same cable (switched off with the
  meter, measured by the owner).
- **Levels**: the GD32 side is 3.3 V. The CH340 side's level is **not yet
  measured** (owner will measure). If it is 5 V, its TX gets a resistor
  divider into the C3; the C3's 3.3 V TX into the CH340 is expected to be
  fine either way (confirm against the CH340's input threshold at its
  supply).
- **Reset wire** (owner's decision, 2026-12-04): one C3 GPIO to **RST on the
  5-pin debug header CO5** (`RST · 3V · PA14 · PA13 · GND`, RST wired to the
  GD32's NRST, pin 7; `docs/bench.md`). It plugs onto the header, so the
  mod stays removable. The C3 drives it **open-drain only** (pulls low,
  never drives high), and the pin must stay high-impedance while the C3
  itself boots or resets: pick a GPIO with no boot-time glitch and no
  strapping role, and check it on a scope. PA13/PA14 (SWD) are left
  unconnected for now; they are the later recovery-probe idea (B43).
  ("RST pin dead" in CLAUDE.md is about the ST-Link clone's RST output,
  not this header.)
- **Connector**: an adapter cable (plug on one end, socket on the other)
  matching the existing USB-board cable, so nothing is cut. The connector
  type and pinout on this meter are **not yet identified** (the forum's
  connector notes don't match our photos; `docs/community-research.md`
  "Connector CO2"). First bench step.

Rejected hardware options, for the record:
- *ESP32 on the outside over USB* (needs USB host: S2/S3; an extra box):
  owner rejected the box.
- *ESP32-S3 replacing the USB board* and acting as the USB port itself:
  needs the S3 and rewiring the connector; the middle position keeps
  OWON's USB board untouched and works with the boards the owner has.
- *ESP32 sharing the line* with the CH340 (both driving the GD32's RX):
  collisions, no arbitration.

## Approaches considered (software)

| | What | Trade-off | |
| --- | --- | --- | --- |
| **A** | **ESP-IDF in C** (PlatformIO, `framework = espidf`); page as static files in a flash partition | Most work up front; full control of UART timing and RAM (max backlog); link and updater logic host-testable with Unity like the meter's code | **chosen by the owner** |
| B | Arduino-ESP32 with an async web server | Quickest first page; the common async servers have a stability record on the C3, and the code is harder to test offline; risky for the updater | rejected |
| C | MicroPython (like `owon-xdm-remote`, EEVblog #256) | Easy to hack; the interpreter takes much of the C3's 400 KB (backlog shrinks), passthrough timing less predictable, a Python updater on the meter's link is the riskiest | rejected |

## How it works (decided parts)

### The C3 is the only master on the meter's UART

It multiplexes two clients onto UART B: the **USB side** (bytes from the
CH340) and **itself** (the page's commands).

- **Transparent passthrough.** Everything the USB side sends reaches the
  meter unchanged; everything the meter sends that is not a stream record
  (below) reaches the USB side unchanged, byte for byte. Binary (bootloader)
  traffic included.
- **Transactions are serialised per command line.** The C3 sends its own
  command only when no USB command is waiting for its reply, and holds USB
  bytes while one of its own replies is pending. Replies to the C3's
  commands are never forwarded to USB.
- **Raw mode.** When the USB side sends `start` (a host installer), or
  binary data, the C3 stops all its own traffic and becomes a pure wire
  until the USB side has been idle for a few seconds after the bootloader
  exits. The page shows "Meter busy: update over USB".
- The meter's power-on bytes (`00 01 00`) and any unsolicited lines are
  tolerated, never treated as replies.

### Readings: a streaming mode in the meter's firmware (new)

The C3 does not poll. Our firmware gets an **opt-in stream** (off by
default, off at every power-on, turned on by the C3 at connect):

- One record per conversion, at the meter's real rate (S/M/F, and the
  15 ms fast recording rate: up to ~65 records/s), carrying a **sequence
  number**, function, range, value(s) (primary and secondary), and flags
  (overload, hold, rel, auto, math).
- **State records** whenever anything changes, from the front panel too
  (function, range, settings), so the page mirrors key presses on the meter.
- Records are **framed so the C3 can strip them** without touching other
  traffic: each starts with a byte that never occurs in SCPI text or our
  replies (e.g. ASCII RS, 0x1E) and ends with a newline. Text inside, for
  debugging. Exact format: builder's call, documented in `docs/scpi.md`.
- 115200 baud is enough (65 records/s × ~40 bytes ≈ 2.6 KB/s of 11.5 KB/s);
  the bootloader needs 115200 anyway.
- **Utility → BAUD** (9600–115200, applied to the meter's UART today,
  `lib/app/app.c`) **moves to the USB side** (Claude's call): the C3↔meter
  link always runs at 115200, and the C3 runs UART A (to the CH340) at the
  BAUD setting, buffering between the two, so PC tools keep working "as
  today". The meter keeps its UART at 115200 once the C3 has claimed the
  link; at power-on, before the claim, it uses the saved BAUD as today, so
  the C3 probes 115200 first and then the menu's other rates. Without a C3
  fitted nothing changes.

### When the meter runs stock (Claude's call)

The page shows "Stock firmware: install OpenOWON" with the install and
restore screens, and passthrough keeps working. No live view on stock (no
stream there, and stock is silent to many commands); not worth a second
reading path.

### Recording (Claude's call)

The page records continuously from the moment it connects (its history).
The top-bar **Record** button marks a named capture span in that history,
for export (CSV, PNG) and as a reference trace. The meter's **own**
recording (`LOG:*`) stays in the settings panel, with **Download** pulling
a stored log into the page (`LOG:DATA?`, read-only) to plot like a capture.

### Battery (Claude's call)

The C3 with Wi-Fi on draws roughly 80–120 mA on average, a large share of
the meter's own 78–202 mA. A new Utility setting **WI-FI ON/OFF** (meter
firmware, passed to the C3 over the link; also settable from the page)
turns the radio off (it lives on the Utility → WI-FI page); passthrough
keeps working with it off. No hardware
load switch.

### Settings: one command family in the meter's firmware (new)

About ten Utility settings have no SCPI command today (backlight, dim
timer, theme, bar graph, diode threshold, battery gauge, CJ offset, baud,
and others). Add **one generic, listable settings interface**: list every
setting with its name, type, allowed values or range, and current value;
read one; set one. The page builds its settings panel from that list, so
new firmware settings appear without a C3 update. Names are stable
identifiers, not menu labels. Existing specific commands stay. A
**state snapshot query** (function, range, auto, rate, math, hold, rel,
second display, recording state) lets the page sync at connect.
Tested like the rest of `lib/app` (host tests, a simulator scenario).

### Meter firmware updates from the page

The page uploads an image to the C3, which stores it in a flash partition
and runs the same protocol and checks as `scripts/serial-update.py`
(`docs/bootloader.md`):

- vector table check (SP in SRAM, Thumb reset handler inside the image),
  image must end before 0x08030000 (ours) or 0x0803D800 (stock, restore),
  the known-wrong-image list (V2.1.2's hash), **area 0x05 only, area 2
  impossible by construction** (no code path builds it);
- entry with OpenOWON running: `*IDN?` must say OpenOWON, then
  `DIAG:RESET`, then `start` until the bootloader acks. The C3 stays
  powered because only the GD32 resets;
- entry in every other case (stock running, an unknown state, or
  **recovery after a failed or interrupted install**, when the app area is
  erased): the C3 starts sending `start`, pulses the GD32's reset through
  the reset wire, and keeps sending until the bootloader acks. The C3 stays
  powered throughout, so its own boot time doesn't matter. The page
  offers "Recover meter" whenever the meter doesn't answer `*IDN?`.
  `DIAG:RESET` stays the first choice when OpenOWON answers (no wire
  activity needed).
- a power-on race (the C3 booting with the meter and catching the
  bootloader's window) is not relied on; its timing is measured once for
  the record.
- **USB installs** through the passthrough: a host installer's `start`
  puts the C3 in raw mode; the owner's power cycle then works only if the
  C3 is up within the window. The page's install and recovery replace that
  need; `serial-update.py --reset` (OpenOWON running) works through the
  passthrough as today.
- the page asks for a typed confirmation (like `INSTALL`), shows progress
  per pack, and the result. USB passthrough is suspended during it.
- **The way back is built in** (Claude's call). `serial-update.py` refuses
  to install over stock without the stock image in hand; the C3 cannot see
  the Mac's files, so it **carries stock V4.9.1 in its own flash partition**
  (public, catalogued in `firmware/README.md`, ~200 KB of the 4 MB). That
  satisfies the "way back in hand" rule on every install and gives a
  one-click restore. Before the first install over stock, the page also
  offers the meter's factory record as a file download, read with the same
  read-only dump `serial-dump.py` uses (`INT:TXT`), never a writing command.
- `DOWNLOAD` is never used, even though stock's bootloader honours its
  flag (it writes the preferences page; CLAUDE.md).

### Network

- Joins the home Wi-Fi (station). Reachable as `http://<node name>.local`
  (mDNS) and by IP.

### Wi-Fi setup (owner's requirements, 2026-12-04; details Claude's call)

The owner wants a **slick setup**: choose the network from a list, enter
its password, **set the node name**, and **drop back to setup mode by
itself when it can't find the network**.

- **Setup mode** is the C3's own access point, `OpenOWON-Setup-<name>`,
  with a **captive portal**: joining it pops the setup page up on a phone
  or laptop by itself (DNS answers every name with the C3).
- **The meter's screen helps** (meter firmware): in setup mode, Utility →
  WI-FI shows the setup network's name and a **QR code to join it**
  (standard `WIFI:` format, so a phone camera joins in one tap) and a
  second QR code for the page's address once connected. The access point
  has a random password, shown only on the meter's screen, so nobody else
  in range can take over the setup.
- **The setup page**, styled like the main page (same themes):
  1. **Networks list**: a live scan, strongest first, signal bars, lock
     icon, rescan; plus "other network" for a hidden SSID.
  2. **Password**, with show/hide.
  3. **Node name**: default `openowon-<last 4 hex of the MAC>`; letters,
     digits and hyphens, validated as you type; becomes the mDNS name, the
     setup network's suffix, and the name in the page's top bar.
  4. **Connect**: the C3 tries the network while keeping the setup network
     up, and the page shows progress, then either the result
     ("Connected: http://bench-meter.local, 192.168.1.42", with a button
     to go there) or the reason it failed (wrong password, network not
     found, no address from DHCP), and lets you fix it in place.
- **Saved networks**: up to five (workshop, home...). It joins whichever
  is in range, strongest first. Manage them later from the main page's
  settings (forget, reorder, add).
- **Falling back to setup mode**:
  - at power-on, if none of the saved networks connects within about
    20 s, setup mode starts;
  - if a working connection drops, it keeps retrying, and after about
    2 minutes without one it also starts setup mode;
  - in setup mode it **keeps retrying the saved networks in the
    background**; when one comes back, it reconnects and closes setup mode
    (unless someone is using the setup page at that moment).
- **Entering setup mode by hand**: Utility → WI-FI → SETUP on the meter,
  or "Change network" in the page's settings.
- The meter's Utility → WI-FI page also shows the status at any time:
  off / setup mode / connecting / connected, network, node name, address,
  signal. The C3 reports it over the link (a state record).
- No login by default on the home network; an optional password in the
  C3's settings, which then covers control, meter installs and the C3's
  own updates. Meter installs always need the typed confirmation.
  Threat model (Claude's call): accidents, not attackers on the home
  network; no image signing or secure boot.
- The C3's own firmware updates over the web page too (OTA, two app
  slots), and over its USB-C as a fallback.

### Page ↔ C3

- One WebSocket per browser: binary frames for readings (sequence,
  value(s)), JSON for state, settings and commands. Several browsers may
  connect; all see the same stream; any can control.
- **Backlog**: the C3 keeps a RAM ring of recent readings and sends it on
  connect. Target: at least 10 minutes at 16 readings/s; whatever fits
  after Wi-Fi and the web server (no PSRAM).
- The page holds the full session history in the browser (memory, and
  optionally IndexedDB so a refresh doesn't lose it: builder's call).
- Page assets: **plain HTML, CSS and ES modules, no JS build toolchain**
  (none is installed on the workshop Mac; Node is absent). Gzipped by a
  script at build time and served from a flash partition.

### The page (from the mockup, approved in conversation)

Layout (desktop, one screen, no scrolling): top bar (name, model and
firmware, connection and rate, theme, record, settings); reading and
control card; statistics card with histogram; plot across the bottom
with the session strip under it; settings in a slide-out panel.

- **Plot**: framed, inward ticks on all four sides, major and minor
  grids, 1-2-5 ticks, axis titles with quantity and unit (e.g.
  "Resistance R / kΩ"). **Y lin/log** (log disabled for non-positive
  data); Y fits the window or the A–B selection; X clock or elapsed.
  **Traces**, each switchable, with an in-plot legend: reading; moving
  average (1/5/30 s); ±1σ band; min/max per pixel; linear fit (A–B or
  window); reference (snapshot of the current trace); limit lines with a
  count outside. Drag to set A–B cursors (readout: A, B, Δt, Δ value,
  fitted slope); scroll to zoom; session strip to pan; double-click
  clears; "paused / jump to live" when not following. Dense data drawn
  per pixel (min/avg/max), so hours of data stay smooth.
- **Statistics** over the A–B selection, else the visible window: mean,
  median, σ, RMS, peak-peak, min, max, slope, samples, duration.
- **Histogram** of the same range: 20/50/100 bins, lin/log counts, bins
  follow the plot's lin/log scale, Gaussian fit overlay, mean and ±1σ.
- **Second display**: when the meter's second display is on, its value
  shows in the reading card and as an optional trace on a right-hand
  axis (Claude's call; owner hasn't asked for it explicitly).
- **Export**: PNG of the plot, CSV of the selection or window.

## Constraints

- The project's hard rules apply in full (CLAUDE.md): no area 2, no
  calibration-writing commands, installs need the owner's explicit OK
  each time **on the bench during development**.
- **Every area-5 install wipes OpenOWON's settings and recordings**
  (`docs/bootloader.md`); the page says so before an install.
- `make check` must stay green; the C3's portable logic joins it.
- GPL-3.0, exported to the public repo with the rest; per the owner's
  rule, a public sync gets a release, which will carry the C3 binary too.
- C3 GPIO choice avoids strapping pins (2, 8, 9) and the USB pins (18, 19).

## Code layout (Claude's call)

- `esp32/`: PlatformIO project for the C3 (`framework = espidf`).
- `esp32/lib/`: portable C, no ESP-IDF headers, host-tested with Unity:
  the UART multiplexer, stream-record parser, backlog ring, updater state
  machine. The updater and multiplexer are tested against a fake meter and
  a fake bootloader, and ideally against the real `lib/app` running in the
  host simulator (`lib/sim`), so the stream and settings commands are
  exercised end to end without hardware.
- `esp32/web/`: the page. A small Python dev server can serve it from the
  Mac and bridge its WebSocket to the meter over USB, so the page can be
  built and shown before the C3 is fitted.
- Meter side: changes in `lib/app` (stream, settings interface, state
  query), documented in `docs/scpi.md`, users' view in `docs/features.md`.

## Open, to settle on the bench (in this order)

1. Identify the USB-board cable on this meter: connector type, pinout
   (TX, RX, 5 V, GND), and the CH340 side's logic level.
2. 5 V rail headroom with the C3 transmitting (peaks of a few hundred mA).
3. The reset wire: CO5's RST reaches NRST, a low pulse from the C3 reboots
   the GD32 into the bootloader, and the C3's pin stays high-impedance
   through its own power-up and resets (scope). Also, for the record, the
   C3's boot time against the bootloader's window.
4. Noise floor with Wi-Fi on and off (anti-goal above).
5. Wi-Fi range from inside the case.

## Left to the builder

Exact stream and settings command syntax; the page's module structure;
flash partition sizes; backlog size; mDNS name details; whether the page
persists history to IndexedDB; how the C3 detects raw mode beyond `start`;
the exact setup timeouts; the QR encoder (a small one in `lib/ui`).
