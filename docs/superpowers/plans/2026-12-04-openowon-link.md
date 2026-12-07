# OpenOWON Link Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** An ESP32-C3 inside the meter, between its USB board and the GD32, serving a high-end web front end over Wi-Fi with full control, while USB keeps working; plus the meter-firmware additions it needs.

**Architecture:** The meter's firmware gains a claimable "link" mode (streamed, framed records; a listable settings interface; key injection; Wi-Fi page with QR codes). The C3 runs ESP-IDF: portable, host-tested C libraries (stream parser, UART multiplexer, backlog ring, meter updater, Wi-Fi setup logic) under thin ESP-IDF glue (UARTs, reset GPIO, Wi-Fi, captive DNS, mDNS, HTTP + WebSocket). The page is plain HTML/CSS/ES modules grown from the approved mockup; a Python bridge serves it on the Mac against the meter over USB (or the simulator) before the C3 is fitted.

**Tech Stack:** C11 (GD32 SPL meter build, ESP-IDF via PlatformIO `framework = espidf`), Unity host tests (`pio test -e native`), vanilla JS (tested under JavaScriptCore via `osascript -l JavaScript`; Node is not installed), Python 3 stdlib + pyserial.

**Spec:** `docs/superpowers/specs/2026-12-04-openowon-link-design.md` (mockup: `2026-12-04-openowon-link-mockup.html`).

## Global Constraints

- Never send bootloader area 2; area byte 0x05 is the only one any code can build. Never send `DOWNLOAD`, `VERSION <arg>`, `INT:START`, `MODEL`, `PROduce`, the hidden-menu keys, or `DIAG:` commands other than `DIAG:RESET` (updater only).
- Image checks identical to `scripts/serial-update.py`: SP in SRAM 0x20000000–0x2000C000, Thumb reset handler inside the image, other vectors 0 or inside, packs of 10,240 bytes padded with 0xFF, end before 0x08030000 (ours) or 0x0803D800 (stock restore), at most 127 packs, V2.1.2 hash `16e2706a0f3160d5efd742969f1defe2131c2886c779f17a996111568da67224` refused.
- Bootloader protocol 115200 8N1: `start` repeated → `7`; area 0x05 → `7` (≈2.55 s erase); pack count byte → `7`; each pack → `7`; `0x14` exits. Text replies other than `7` are not acks (`is_text`).
- Link UART meter↔C3 always 115200; the meter's BAUD setting applies to the C3↔CH340 side while the link is claimed.
- Stream record framing: starts with 0x1E (RS), ends with `\n`, text inside; never emitted unless the link is claimed; link is never claimed at power-on.
- Settings record bytes are append-only; Wi-Fi on/off is byte 46 (len 47).
- Meter app image must stay below 0x08030000 (≤ 186,368 bytes from 0x08002800).
- No JS build toolchain; page assets are gzipped by a Python script.
- No hardware actions, no pushes (overnight run). Everything must pass `make check` before each commit (CLAUDE.md).
- Commits as `halucinatedhex`, with the session's Co-Authored-By/Claude-Session trailer.

## Review Focus

1. **USB traffic during C3 activity**: a USB client's SCPI line arriving while a C3 command's reply is pending must get its own reply, never the C3's, and never lose bytes (mux test `test_usb_line_waits_for_c3_reply`).
2. **Stream records split across reads / interleaved with replies**: a record split at any byte, or a reply line between two records, must parse and pass through exactly (`test_record_split_everywhere`, `test_reply_between_records_passes_through`).
3. **Install interrupted midway** (power loss after the erase): the next "Recover meter" must reset via the wire and reinstall; never retry area 2 or a different area (`test_recover_after_interrupted_install`).
4. **Wi-Fi setup with a wrong password / network gone**: the setup network stays up, the page gets the reason, the saved list is unchanged until success (`test_failed_join_keeps_setup_and_list`).
5. **Node names and SSIDs with special characters** (`;`, `,`, `:`, `\`, `"`, UTF-8): QR `WIFI:` string escaped, node name rejected unless `[a-z0-9-]{1,24}` not starting/ending with `-` (`test_wifi_qr_escapes`, `test_node_name_rules`).

---

## Phase A: meter firmware (repo root, `lib/app`, `lib/hal`)

### Task 1: Buffered serial transmit (HAL)

**Files:** Create `lib/console/txq.c`, `lib/console/txq.h`; Modify `lib/hal/hal.c` (serial_write, USART0_IRQHandler); Test `test/test_console/test_console.c` (add cases).

**Interfaces:** Produces `typedef struct { uint8_t buf[TXQ_SIZE]; volatile uint16_t head, tail; } txq_t;` `#define TXQ_SIZE 1024`; `size_t txq_put(txq_t *q, const uint8_t *s, size_t n)` (bytes accepted), `int txq_get(txq_t *q)` (-1 empty), `size_t txq_free(const txq_t *q)`.

- [ ] Tests: `test_txq_fifo_order`, `test_txq_wraps`, `test_txq_full_accepts_partial` (put 1100 bytes into empty → 1023 accepted).
- [ ] Implement txq (one slot kept free).
- [ ] HAL: `serial_write` puts into the queue; if the queue is full it waits (busy) until there is room (no bytes dropped); enables TBE interrupt; `USART0_IRQHandler` sends from the queue on TBE and disables TBE when empty. The baud change and `DIAG:RESET` reply path first drain the queue (wait until empty and TC set).
- [ ] `make check` passes; commit "hal: interrupt-driven serial transmit (stream needs it); not yet on the meter".

### Task 2: Link mode and stream records

**Files:** Create `lib/app/link.c`, `lib/app/link.h`; Modify `lib/app/app.h` (fields), `lib/app/app.c` (sample hook, display hook, step hook, baud), `lib/app/app_scpi.c` (commands); Test `test/test_app/test_app.c`.

**Interfaces:**
- `app_t` gains `bool link; uint32_t link_seq; uint32_t link_state_hash; uint8_t wifi_on; uint8_t wifi_setup_req; link_wifi_t wifi;` where `typedef struct { char state[12], ssid[33], node[25], ip[16], ap_ssid[33], ap_pass[17]; int8_t rssi; } link_wifi_t;`
- `void link_sample(app_t *a, const acq_sample_t *s)`: called from `sample()` for every non-settling primary sample (after hunting logic; flag hunting).
- `void link_display(app_t *a)`: called after each display update.
- `void link_step(app_t *a)`: called every `app_step`; emits a state record when `link_state_hash` changes.
- `size_t link_state_text(const app_t *a, char *out, size_t cap)`: shared by the S record and `SYST:STAT?`.
- Records (exact):
  - `\x1E` `R,<seq>,<fn>,<range>,<flags hex>,<value %.7E>[,<sec %.7E>]\n` — fn as `fn_name[]` short (`VOLT`, `VOLT AC`…), range 0-based, flags bit0 overrange, bit1 hunting, bit2 hold, bit3 rel, bit4 auto.
  - `\x1E` `D,<reading>,<unit>,<range text>,<status>\n` — `app_view_t` strings, commas in them replaced by `;`.
  - `\x1E` `S,<state text>\n`, state text = `fn=VOLT;range=2;auto=1;rate=F;hold=0;rel=0;math=OFF;dual=NONE;power=0;rec=0;baud=115200;wifi=1;setup=0;cfg=<8 hex>` (`cfg` = FNV-1a of the packed settings; `setup` = wifi_setup_req counter).
- SCPI: `SYSTem:LINK ON|OFF`, `SYSTem:LINK?` (0/1), `SYSTem:STATe?` (state text), `SYSTem:KEY <name>` (names: F1..F6 V I OHM CAP FREQ TEMP UP DOWN LEFT RIGHT RUNSTOP RECORD UTILITY MATH DUAL; calls `app_key`; refused `-221` if remote-locked? no: allowed, it is remote), `SYSTem:LINK:WIFI "<state>","<ssid>","<node>","<ip>",<rssi>,"<ap_ssid>","<ap_pass>"` (stores into `a->wifi`, marks dirty).
- Baud: while `a->link`, `app_apply_prefs` gives the board 115200 regardless of `baud_idx`; `SYST:LINK OFF` reapplies `menu_baud[baud_idx]`.

- [ ] Tests (sim board, `sim_board_serial_send/take` extended to return raw bytes incl. 0x1E records — add `size_t sim_board_serial_raw(char *buf, size_t cap)` if `take` strips): `test_link_off_by_default_no_records`, `test_link_on_streams_R_with_increasing_seq` (run 2 s at SPEED F: ≥ 25 R records, seq strictly +1), `test_link_D_record_matches_view`, `test_link_S_record_on_function_change_and_on_menu_change`, `test_state_query_matches_S`, `test_key_injection_hold`, `test_link_wifi_stored`, `test_link_forces_115200_and_restores`.
- [ ] Implement; `make check`; commit "app: link mode (stream, state, key injection, Wi-Fi status)".

### Task 3: Listable settings interface

**Files:** Create `lib/app/setreg.c`, `lib/app/setreg.h`; Modify `lib/app/app_scpi.c`, `lib/app/menu.c/.h` (MI_WIFI, MI_WIFI_SETUP), `lib/app/settings.c/.h` (byte 46); Test `test/test_app/test_app.c`.

**Interfaces:**
- `typedef enum { SR_BOOL, SR_ENUM, SR_INT, SR_TEXT, SR_ACTION } sr_type_t;`
- `typedef struct { const char *name; menu_item_t item; sr_type_t type; int min, max, step; const char *unit; } sr_def_t;` ENUM options come from stepping `menu_value` across the range (store `max` = count−1).
- `int setreg_count(void); const sr_def_t *setreg_def(int i); const sr_def_t *setreg_find(const char *name);`
- `int setreg_get(const app_t *a, const sr_def_t *d)` (index/int value), `void setreg_text(const app_t *a, const sr_def_t *d, char *out, size_t cap)` (= menu_value), `int setreg_set(app_t *a, const sr_def_t *d, int v)` (0 ok, -222 out of range, -221 read-only; applies via the same field writes as `menu_adjust` then `app_apply_prefs`), `size_t setreg_options(const app_t *a, const sr_def_t *d, char *out, size_t cap)` (`|`-separated texts for ENUM).
- Names (stable): `backlight dim theme bargraph batt_gauge speed cont_threshold diode_threshold temp_unit cj_offset rtd_leads dbm_ref beeper beep_pitch beep_volume beep_style beep_attack beep_release beep_glide beep_pattern click_len baud terminal wifi wifi_setup defaults version model clock serial cal battery`.
- SCPI: `SYSTem:SETting:LIST?` → one line, entries `name:type:value:text:options` joined by `;` (text/options with `;`→`,`), `SYSTem:SETting? <name>` → `value,text`, `SYSTem:SETting <name>,<value>`.
- Menu: `MI_WIFI` ("WI-FI", ON/OFF, persisted byte 46, default ON), `MI_WIFI_SETUP` ("WI-FI SETUP >", action: RIGHT opens the Wi-Fi page and increments `wifi_setup_req`), both in the system group before MI_BAUD.

- [ ] Tests: `test_setreg_names_unique_and_cover_menu` (every writable MI has a def), `test_setreg_set_backlight_persists` (set 40 → settings record has 40 after the save delay), `test_setreg_enum_cycle_theme`, `test_setreg_out_of_range_rejected`, `test_setreg_readonly_rejected`, `test_scpi_setting_list_parses` (split by `;`, every entry 5 fields, names match defs), `test_settings_len_47_and_old_46_record_defaults_wifi_on`.
- [ ] Implement; `make check`; commit "app: listable settings over SCPI; Utility WI-FI".

### Task 4: QR codes and the Wi-Fi page on the meter

**Files:** Create `lib/qr/qrcodegen.c`, `lib/qr/qrcodegen.h`, `lib/qr/LICENSE` (Nayuki QR Code generator, MIT, fetched from github.com/nayuki/QR-Code-generator `c/`), `lib/app/wifipage.c/.h`; Modify `lib/ui/ui.c/.h` (`ui_qr`), `lib/app/app.c` (draw/keys when `a->wifi_page`), `platformio.ini` (`-I lib/qr` in native); Test `test/test_ui/test_ui.c`, `test/test_app/test_app.c`.

**Interfaces:**
- `size_t wifi_qr_text(char *out, size_t cap, const char *ssid, const char *pass)` → `WIFI:T:WPA;S:<esc ssid>;P:<esc pass>;;` escaping `\ ; , : "` with `\`.
- `void ui_qr(fb_t *f, int x, int y, int module_px, const uint8_t *qr)` draws a qrcodegen buffer with a 4-module quiet zone in white.
- Wi-Fi page (from Utility → WI-FI SETUP, or WI-FI row RIGHT): title "WI-FI", status lines (state, network, node, address, signal); in `setup` state two QR codes: join (`wifi_qr_text(ap_ssid, ap_pass)`) and URL (`http://<ip>/`, setup AP IP 192.168.4.1); text of AP name and password beside; keys: F6/UTILITY/RUNSTOP back.
- [ ] Tests: `test_wifi_qr_escapes` (`ab;c` → `S:ab\;c`, `p"w\` → `P:p\"w\\`), `test_ui_qr_finder_patterns_dark` (render `"HELLO"` at module 4 into a band fb; the three finder corners' centres are black), `test_wifi_page_shows_setup_credentials` (link wifi state "setup" → view text contains ap_ssid and ap_pass), `test_wifi_setup_item_increments_request`.
- [ ] Implement; check `pio run -e xdm1241-ui` image size stays < 186,368 bytes (print it in the commit message); `make check`; commit "ui: QR codes; Utility WI-FI page".

### Task 5: Meter docs

**Files:** Modify `docs/scpi.md` (link, records, settings, key, state), `docs/features.md` (Wi-Fi page, link), `docs/backlog.md` (B42 status), `scenarios/scpi.sim` (a `SYST:STAT?` and `SYST:SETT? backlight` expect).
- [ ] `make check` (sim scenarios included); commit "docs: link mode, settings interface".

## Phase B: C3 portable libraries (`esp32/lib`, tests in root `test/`)

Root `[env:native]` gets `lib_extra_dirs = esp32/lib` and `-I esp32/lib/<each>`; tests live in `test/test_link_*` so `make check` runs them.

### Task 6: Stream parser and passthrough splitter (`esp32/lib/linkproto`)

**Interfaces:**
- `typedef struct { char kind; uint32_t seq; char fn[12]; int range; uint32_t flags; double value, sec; bool has_sec; } lp_reading_t;`
- `typedef struct { void *ctx; void (*reading)(void *ctx, const lp_reading_t *r); void (*display)(void *ctx, const char *const f[5]); void (*state)(void *ctx, const char *text); void (*pass)(void *ctx, const uint8_t *b, size_t n); void (*line)(void *ctx, const char *line); } lp_cb_t;` — `pass`: bytes that are not inside a record (to USB or to the reply matcher); `line`: complete non-record lines (for reply matching).
- `void lp_init(lp_t *p, const lp_cb_t *cb); void lp_feed(lp_t *p, const uint8_t *b, size_t n);` records capped at 256 bytes (longer: dropped, counted in `p->bad`).
- [ ] Tests: `test_record_split_everywhere` (each split point of a 3-record stream gives identical callbacks), `test_reply_between_records_passes_through`, `test_binary_passes_untouched` (all 256 byte values except 0x1E pass), `test_overlong_record_dropped`, `test_parse_R_with_and_without_sec`.
- [ ] Implement, test, commit.

### Task 7: UART multiplexer (`esp32/lib/mux`)

**Interfaces:**
- `typedef struct { void *ctx; void (*to_meter)(void*, const uint8_t*, size_t); void (*to_usb)(void*, const uint8_t*, size_t); void (*reply)(void*, int id, const char *line, bool timeout); uint32_t (*now_ms)(void*); } mux_io_t;`
- `void mux_init(mux_t *m, const mux_io_t *io); void mux_from_usb(mux_t*, const uint8_t*, size_t); void mux_from_meter_line(mux_t*, const char *line);` (non-record lines from linkproto) `void mux_from_meter_bytes(mux_t*, const uint8_t*, size_t)` (raw mode), `int mux_send(mux_t*, const char *cmd, bool expect_reply)` (queued, returns id; queue 8), `void mux_tick(mux_t*)`, `bool mux_raw(const mux_t*)`, `void mux_set_raw(mux_t*, bool)` (updater owns the line).
- Rules: USB lines go to the meter at once unless a C3 transaction is in flight (then held, max 512 bytes); a USB line ending in `?` (any `;`-separated part) expects one reply line, which goes to USB; C3 commands go only when no USB reply is pending and USB has been idle ≥ 20 ms; C3 reply timeout 500 ms (then `reply(..., timeout=true)`); USB reply wait gives up after 2 s. Raw mode: entered when USB bytes contain `start` or any byte ≥ 0x80 or < 0x09; everything passes both ways untouched, C3 queue paused; left after 5 s of silence both ways.
- [ ] Tests: `test_usb_line_waits_for_c3_reply`, `test_c3_waits_for_usb_reply`, `test_c3_reply_not_forwarded`, `test_usb_set_without_reply_not_blocking`, `test_start_enters_raw_and_times_out`, `test_raw_passes_bootloader_bytes_both_ways`, `test_c3_timeout_reported`.
- [ ] Implement, test, commit.

### Task 8: Backlog ring and WebSocket reading frames (`esp32/lib/ring`)

**Interfaces:** `typedef struct { uint32_t seq; float v, sec; uint8_t flags; } rg_item_t;` `void rg_init(rg_t*, rg_item_t *mem, uint32_t cap); void rg_push(rg_t*, const rg_item_t*); uint32_t rg_count(const rg_t*); bool rg_at(const rg_t*, uint32_t i, rg_item_t *out)` (0 oldest). `size_t rg_frame(const rg_item_t *items, uint16_t n, uint8_t *out, size_t cap)` → `[u8 1][u32 seq0][u16 n]` then per item `[f32 v][f32 sec][u8 flags][u8 seq delta]` little-endian (seq delta from previous, 255 = gap, then the page resyncs on the next frame).
- [ ] Tests: `test_ring_overwrites_oldest`, `test_frame_layout_bytes`, `test_frame_seq_gap`.
- [ ] Implement, test, commit.

### Task 9: Meter updater (`esp32/lib/mupd`)

**Interfaces:**
- `int mupd_check(const uint8_t *img, size_t len, bool restore, char *why, size_t cap)` → packs or -1 (all Global Constraints checks; SHA-256 for the V2.1.2 refusal via a small `sha256.c` in the same lib).
- `bool mupd_is_stock_way_back(const uint8_t *img, size_t len)` → SHA-256 equals V4.9.1's (`firmware/README.md` value, copied into a constant).
- State machine `mupd_t`, `void mupd_start(mupd_t*, const mupd_io_t*, const uint8_t *img, size_t len, bool restore, mupd_entry_t entry)`, `void mupd_rx(mupd_t*, const uint8_t*, size_t)`, `void mupd_tick(mupd_t*)`, `mupd_state_t mupd_state(const mupd_t*)`, progress `pack/npacks`, `const char *mupd_error(const mupd_t*)`. `mupd_io_t { write, now_ms, reset_pulse (may be NULL), log }`. Entry: `MUPD_ENTRY_DIAG_RESET` (send `*IDN?`, require `OpenOWON`, send `DIAG:RESET`), `MUPD_ENTRY_WIRE` (pulse reset 50 ms), `MUPD_ENTRY_WAIT` (power-on, no reset). Then `start` every 50 ms until `7` (timeout 10 s; 120 s for WAIT), drain late `7`s for 200 ms, area 0x05 (ack timeout 10 s), count (30 s), each pack (10 s), `0x14`.
- The byte 0x02 as an area: no API takes an area; a test greps the source for any area constant other than 0x05.
- [ ] Tests (fake bootloader in C, port of `scripts/test_serial_update.py`'s `SimBootloader` incl. noise `00 01 00`, late acks, status lines with `7`): `test_full_install_via_diag_reset`, `test_install_via_wire`, `test_power_on_noise_is_not_an_ack`, `test_status_line_with_7_not_bootloader`, `test_missing_ack_stops`, `test_recover_after_interrupted_install` (fake bootloader killed after pack 3; second start with WIRE succeeds), `test_refuse_linked_at_flash_base`, `test_refuse_past_our_log`, `test_restore_limit`, `test_refuse_v212`, `test_area_2_unreachable` (source scan), `test_stock_way_back_hash`.
- [ ] Implement, test, commit.

### Task 10: Wi-Fi setup logic (`esp32/lib/wsetup`)

**Interfaces:**
- `bool ws_node_name_ok(const char *n)`; `void ws_default_name(char out[25], const uint8_t mac[6])` → `openowon-<hex of mac[4..5]>`; `size_t ws_qr_text(...)` (same escaping as Task 4; shared test vectors).
- Saved networks: `typedef struct { char ssid[33], pass[65]; } ws_net_t; typedef struct { ws_net_t n[5]; uint8_t count; } ws_list_t;` `int ws_list_add(ws_list_t*, const char *ssid, const char *pass)` (replace same SSID, move to front, drop the last if full), `void ws_list_forget(ws_list_t*, const char *ssid)`, `void ws_list_move(ws_list_t*, int from, int to)`, `int ws_pick(const ws_list_t*, const ws_seen_t *seen, int nseen)` (saved network in range with the strongest RSSI, -1 none).
- Fallback machine: `ws_mode_t { WS_OFF, WS_CONNECTING, WS_CONNECTED, WS_SETUP }`; `void ws_init(ws_fsm_t*, bool wifi_on, bool have_saved, uint32_t now)`, events `ws_ev_connected/ws_ev_disconnected/ws_ev_setup_request/ws_ev_page_active(bool)/ws_ev_wifi_on(bool)`, `ws_tick(now)` → actions bitmask `WS_A_START_AP | WS_A_STOP_AP | WS_A_TRY_STA`. Timeouts: boot 20 s, drop 120 s, background retry every 30 s in setup mode; reconnect closes setup unless page active (then after the page has been idle 60 s).
- [ ] Tests: `test_node_name_rules`, `test_default_name_from_mac`, `test_wifi_qr_escapes` (same vectors as Task 4), `test_list_add_replace_and_cap_5`, `test_pick_strongest_saved`, `test_boot_no_network_enters_setup_after_20s`, `test_drop_enters_setup_after_120s`, `test_setup_retries_and_closes_on_reconnect`, `test_setup_stays_while_page_active`, `test_failed_join_keeps_setup_and_list`, `test_manual_setup_request`.
- [ ] Implement, test, commit.

## Phase C: C3 firmware (`esp32/`)

### Task 11: ESP-IDF project and glue

**Files:** Create `esp32/platformio.ini` (`[env:c3] platform = espressif32; board = esp32-c3-devkitm-1; framework = espidf; board_build.partitions = partitions.csv; board_build.embed_files = data/web.bin` (or `EMBED_FILES` in CMake)), `esp32/CMakeLists.txt`, `esp32/src/CMakeLists.txt`, `esp32/partitions.csv` (nvs 24K, otadata 8K, phy 4K, ota_0 1600K, ota_1 1600K, meterimg 256K, stockimg 256K), `esp32/sdkconfig.defaults` (console on USB Serial/JTAG, HTTP server WebSocket support on, max URI handlers 24, mDNS), `esp32/src/main.c`, `esp32/src/board.h`, `esp32/src/uarts.c`, `esp32/src/wifi.c`, `esp32/src/dns.c`, `esp32/src/web.c`, `esp32/src/store.c` (NVS: saved networks, node name, password, page password), `esp32/src/meter.c` (link: claim, stream, settings list cache, allowlist), `esp32/src/update.c` (partitions + mupd).
**Pins (`board.h`, Super Mini):** UART1 meter: TX GPIO21, RX GPIO20; UART0 USB-board side: TX GPIO7, RX GPIO6 (UART0 moved off the console); reset wire GPIO10 open-drain, initialised high-Z; avoid 2, 8, 9, 18, 19.
**Behaviour:** Meter link: on boot and whenever `*IDN?` fails for 3 s: probe `*IDN?` at 115200 then 57600/38400/19200/9600; on OpenOWON send `SYST:LINK ON` then `SYST:SETT:LIST?`, re-list when `cfg=` changes; on stock set state `stock`. USB side baud = state `baud=`. Page command allowlist (prefix, case-insensitive, after `;` split): `CONF` `FUNC` `RANGE` `AUTO` `RATE` `CALC` `SYST:SETT` `SYST:KEY` `SYST:BEEP` `SYST:DATE` `SYST:TIME` `SYST:REM` `SYST:LOC` `TEMP` `CONT:THRE` `LOG` `MEAS` `*IDN?` `SYST:STAT?`; anything else rejected with a message to the page.
**HTTP:** `GET /` and static assets (gzip, `Content-Encoding: gzip`, cache 1 h), `GET /ws` (WebSocket), `GET /api/scan` (JSON list ssid/rssi/secure), `POST /api/wifi` (`{ssid, pass, name}` → join test; result via WS `wifi` message and the response), `POST /api/forget`, `POST /api/order`, `POST /api/meter/image?restore=0|1` (body: image → meterimg partition; runs `mupd_check`), `POST /api/meter/install` (`{confirm:"INSTALL"}`), `POST /api/meter/recover`, `POST /api/stock` (way-back image → stockimg; accepted only if `mupd_is_stock_way_back`), `POST /api/ota` (C3 image, esp_ota), `GET /api/calib` (factory record dump via `INT:TXT`… only when stock; on OpenOWON via `CAL:FACT:LIST?` text). Optional password: HTTP Basic on `/api/*` and `/ws` when set. Captive portal in setup mode: DNS answers every A query with 192.168.4.1; HTTP 302 for unknown hosts to `/setup.html`.
**WebSocket messages:** binary readings frames (Task 8); JSON `{"t":"hello",model,fw,node,ver}`, `{"t":"state",...parsed S}`, `{"t":"disp",reading,unit,range,status}`, `{"t":"settings",list:[{name,type,value,text,options}]}`, `{"t":"wifi",state,ssid,node,ip,rssi}`, `{"t":"upd",state,pack,npacks,error}`, `{"t":"busy",why}`; page → C3: `{"t":"cmd",scpi}`, `{"t":"set",name,value}`, `{"t":"key",name}`. On connect: hello, state, settings, then the backlog in frames of ≤ 256 items.
- [ ] Build: `cd esp32 && pio run -e c3` succeeds (first run downloads ESP-IDF). No unit tests here (glue); logic lives in Phase B.
- [ ] Wire `make link-fw` (web bundle + C3 build) and `make link-test` into the root Makefile; `make check` gains `link-web-test` (Task 13) but not the C3 build (download size); commit.

## Phase D: the page (`esp32/web`)

### Task 12: Page modules from the mockup

**Files:** `esp32/web/index.html`, `css/app.css` (themes from the mockup, five), `js/main.js` (wiring), `js/conn.js` (WebSocket, reconnect with backoff, binary frame decode), `js/model.js` (session history: Float32Array chunks, seq → time using the meter rate and arrival time), `js/stats.js` (pure: rstats, rolling, median), `js/scales.js` (pure: nice, linScale, logScale, timeScale, si formatting), `js/plot.js`, `js/hist.js`, `js/controls.js` (functions, ranges via `CONF`/`RANGE`, speed `RATE`, Hold → `SYST:KEY RUNSTOP`, REL → `CALC:FUNC NULL`/`CALC:STAT OFF`, math, 2nd `FUNC2`), `js/settings.js` (drawer built from the `settings` list: BOOL toggle, ENUM segmented/select, INT slider, TEXT read-only, ACTION button with confirm), `js/update.js` (install/restore/recover screens, typed INSTALL, progress), `js/capture.js` (Record button: named spans, CSV/PNG export), `setup.html` + `js/setup.js` (Wi-Fi setup: scan list, password show/hide, node name validation as typed, connect with progress and reasons, saved networks manage), `scripts/web-bundle.py` (gzip all into `esp32/data/web.bin`: simple archive `[u16 path len][path][u32 len][gz bytes]…` and a C table generated as `esp32/src/web_files.h`).
- Theme remembered in `localStorage`. History may persist to IndexedDB (best effort; capped at 2 M readings).
- [ ] Implement; open `index.html?demo=1` (simulated stream, as the mockup) and check the page in a browser manually is not possible tonight — instead the bridge test (Task 14) exercises it end to end over WebSocket at the protocol level.
- [ ] Commit.

### Task 13: JS unit tests under JavaScriptCore

**Files:** `esp32/web/test/run.js`, `scripts/test-web.sh` (concatenates `js/stats.js js/scales.js js/model.js` + tests, runs `osascript -l JavaScript`; skips with a message if `osascript` is missing).
- [ ] Tests: `nice(0,1,5)` ticks `[0,.2,.4,.6,.8,1]`; `logScale(1500,4e5)` labelled includes 1e4 and 1e5, ends padded; `rstats([1,2,3,4])` mean 2.5, median 2.5, sd √1.25; rolling σ equals direct σ on a window; frame decode of a Task 8 byte vector gives the same items (shared vector file `test/data/link_frame.bin` produced by the C test); `wifi name` validation same cases as Task 10; si(14312.7,6) → `["14.3127","k"]`.
- [ ] Add `link-web-test` to `make check`; commit.

## Phase E: Mac bridge and docs

### Task 14: `scripts/link-bridge.py`

Serves `esp32/web` over HTTP and speaks the C3's WebSocket protocol (stdlib asyncio WebSocket, no extra packages), backed by either `--port /dev/cu.usbserial-…` (pyserial: claims the link like the C3, parses records, same allowlist; installs disabled) or `--sim` (spawns `build/meter-sim` reading/writing its serial through a pipe if supported, else a Python signal generator). Tests `scripts/test_link_bridge.py`: WebSocket handshake accept key (RFC 6455 vector), frame encode/decode, record parser parity with Task 6 vectors, allowlist parity with Task 11. Added to `make test-scripts`. Commit.

### Task 15: User and developer docs

`docs/link.md` (what it is; parts; wiring table with the bench unknowns marked; first flash of the C3 over its USB-C; Wi-Fi setup walkthrough; loading the way-back image; installing meter firmware from the page; recovery; the bridge for trying it without the C3; safety rules), `README.md` (a short "OpenOWON Link (in development)" section, stating plainly nothing is tested on hardware yet), `docs/features.md` (Utility WI-FI), `docs/README.md` index, `CLAUDE.md` layout (`esp32/`), `docs/backlog.md` B42/B43. `make check`; commit.

---

## Self-review notes

- Spec coverage: intent/goals 1–5 → Tasks 2–4, 6–14; USB keeps working → Task 7 (+BAUD Task 2); updates/way back/recovery → Tasks 9, 11, 12; reversible/reset wire → Task 11 pins + docs; Wi-Fi setup → Tasks 4, 10, 11, 12; themes, plot, stats, histogram, export, record → Task 12; battery Wi-Fi off → Task 3 (`wifi`) + Task 10/11; security → Task 11; bench unknowns → Task 15 docs.
- Not testable tonight: Task 1's ISR, all of Task 11 on hardware, the page in a real browser. Stated in the morning report.
