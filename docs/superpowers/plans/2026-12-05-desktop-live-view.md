# Desktop Live View Implementation Plan

**Goal:** the OpenOWON Link page (live reading, plot, statistics, histogram,
every control and setting) from the installer app, over the meter's USB
cable, with no ESP32: a **Live view** button starts a local server and opens
the page in the user's web browser.

**Architecture:** `scripts/link-bridge.py` already serves the page and speaks
the ESP32's WebSocket protocol against the meter over serial. It gains a
`LiveServer` (start on a free localhost port on its own thread, stop and
release the port), a configurable page folder, and a `caps` field in
`/api/status`. The page hides what only the ESP32 can do (Wi-Fi, page
password, Link firmware, installs) when `caps` says so. The installer app
runs `LiveServer` in-process and opens the browser with `webbrowser`.

**Tech stack:** Python 3 standard library + pyserial; the existing page (plain
JS); tkinter; PyInstaller in `.github/workflows/installer.yml`.

**Owner's decisions (2026-12-05):** open the system web browser, don't embed.
Phase 1 only: no installs from the page in desktop mode.

## Global constraints

- The bridge binds 127.0.0.1 only.
- The meter must run OpenOWON with link mode (the `link` build, to be released
  as 0.2.0): the app checks with `SYST:LINK:MARK? 1` and explains otherwise.
  Nothing new is sent to stock or older firmware beyond `*IDN?` and that query.
- Only one thing owns the serial port at a time: Check/Back up/Install/Restore
  stop the live view first; quitting the app stops it.
- Leaving the live view releases the link (`SYST:LINK OFF`) and closes the port.
- No ESP32-only control shows in desktop mode; with no `caps` (the ESP32)
  everything shows, as today.

## Tasks

### 1. Bridge: page folder, caps, LiveServer

Files: `scripts/link-bridge.py`, `scripts/test_link_bridge.py`.

- `Bridge(meter, web=WEB)`; files served from `self.web`.
- `/api/status` adds `"caps": {"wifi": false, "install": false}`.
- `class LiveServer(meter, web=WEB, host="127.0.0.1", http=0)`:
  `start() -> url` (own thread and event loop; port 0 = free port, the bound
  port read back), `stop(timeout=3)` (link off, meter closed, server closed,
  thread joined), `running`.
- Tests: start on port 0 with `SimMeter`, GET `/api/status` (caps, idn),
  GET `/` from a temporary page folder, `stop()` writes `SYST:LINK OFF`,
  closes the meter and frees the port (a second `start` binds again).

### 2. Page: hide ESP32-only controls

Files: `esp32/web/index.html`, `esp32/web/js/core.js`, `esp32/web/js/app.js`,
`esp32/web/test/run.js`.

- Mark ESP32-only parts `data-needs="wifi"` (Wi-Fi group, page password, Link
  firmware row and update) or `data-needs="install"` (way back, image,
  install buttons, warning) plus a desktop note `data-needs="!install"`.
- `OO.needsMet(need, caps)`: true when `caps` is missing; `!x` negates.
- `app.js`: on `/api/status`, set `hidden` on every `[data-needs]` element.
- Tests (run.js): needsMet with and without caps, and negation.

### 3. Installer core: does this meter have link mode?

Files: `scripts/openowon-installer.py`, `scripts/test_openowon_installer.py`.

- `Installer.link_ready() -> (bool, why)`: identify; OpenOWON answering
  `MARK 1` to `SYST:LINK:MARK? 1` → True; OpenOWON without it → False, "needs
  OpenOWON 0.2.0 or later"; stock → False, "needs OpenOWON"; no answer → False.
- Tests with the fake meters (one that answers MARK, one that doesn't, stock,
  silent).

### 4. Installer GUI: Live view

File: `scripts/openowon-installer.py`.

- A **Live view** button: on a worker, `link_ready()`; then
  `LiveServer(SerialMeter(device))` and `webbrowser.open(url)`; the button
  becomes **Stop live view**; the log says the address.
- Other buttons stop the live view first; closing the window stops it.
- Frozen: page from `_MEIPASS/web`, bridge from `_MEIPASS/scripts`.
- Check by driving the window (as the earlier probes did): press Live view
  against the simulated meter path, confirm a browser call with a localhost
  URL and that Stop frees the port.

### 5. Packaging

File: `.github/workflows/installer.yml`.

- `--add-data` the page (`esp32/web` → `web`, without `test/`) and
  `scripts/link-bridge.py`.
- `--smoke` also reports that the page and bridge were found.
- Check: build the macOS app locally as the workflow does; `--smoke` passes.

### 6. Docs

`docs/install.md` (the app's Live view), `docs/features.md` (Live view: what
it shows, that it needs OpenOWON 0.2.0), `README.md` (one line), `docs/link.md`
(the same page without an ESP32), `CLAUDE.md` tools row.

## Review focus

- The port is free again after Stop (the installer must be able to open it).
- A meter without link mode: a clear message, nothing streamed or claimed.
- The page with caps hides the Wi-Fi and install controls; without caps
  (the ESP32) nothing changes.
- Quitting the app with the live view running releases the meter.
