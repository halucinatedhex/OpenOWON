# Link requests (forum #337) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** clock auto-sync and a Clear button on the Link page, the fixed setup password `openowon`, and the C3's transmit power as a saved setting with a self-reverting trial, ready for the owner's bench sweep.

**Architecture:** page logic as pure helpers in `esp32/web/js/core.js` (tested by `esp32/web/test/run.js` under `scripts/test-web.sh`), wired in `app.js`; C3 logic as portable C in `esp32/lib/wsetup` and `esp32/lib/linkutil` (Unity tests in `test/test_link_*`), glue in `esp32/src`. No meter firmware change.

**Tech Stack:** ES5 JavaScript (JavaScriptCore via osascript), C99 + Unity (`pio test -e native`), ESP-IDF 6.1 glue, Python 3 for the sweep script.

**Spec:** `docs/superpowers/specs/2026-12-08-link-requests-design.md`

## Global Constraints

- Work on `serial-path`; commit per task, gated on `make check` (PlatformIO on the path: `export PATH="$HOME/.platformio/penv/bin:$PATH"`). No pushes.
- **No meter installs, no C3 flashing**: Task 6 is the owner's bench session, each flash with the owner's OK.
- The page and the C3 never send `DOWNLOAD`, `VERSION <arg>`, `INT:START`, `MODEL`, `PROduce`; nothing here adds a meter command beyond `SYST:DATE[?]`/`SYST:TIME[?]` (already allowed).
- Setup password: exactly `openowon`.
- Transmit power in 0.25 dBm units (`esp_wifi_set_max_tx_power`): valid 8..80 (2-20 dBm); default stays `LINK_WIFI_MAX_TX_QDBM` (20).
- Clock thresholds: ≤2 s nothing; ≤300 s set silently; >300 s ask; never set within 3 s before midnight (local).
- Commit identity `halucinatedhex <353946089+halucinatedhex@users.noreply.github.com>`.

## Review Focus

- A reconnect after Clear: the backlog burst must not refill the cleared session (readings timed before the clear are dropped), yet live readings after it must show.
- Meter replies to `SYST:DATE?`/`SYST:TIME?` that are `null` (timeout), malformed, or `0,0,0` for only one half: no set, no exception.
- A page whose device clock is in another zone (meter 1 h off): asks, never sets silently; "Leave it" holds for the rest of that page load.
- A trial at a level where nothing joins: the C3 returns to the saved level and rejoins; the setup-mode fallback must not fire mid-trial and lock the bench out.
- An old C3 with a stored random `appass` updated over the air: it advertises `openowon` afterwards.

---

### Task 1: Setup password `openowon`

**Files:** Modify `esp32/lib/wsetup/wsetup.h`, `wsetup.c`, `esp32/src/wifi.c:279-284`, `test/test_link_wsetup/test_link_wsetup.c:40-55`, `docs/link.md` (Wi-Fi setup), `docs/features.md:345`.

**Interfaces:** Produces `#define WS_AP_PASS "openowon"` and `WS_AP_PASS_LEN 8`; `ws_ap_pass()` and its random alphabet are removed.

- [ ] **Step 1: failing test** in `test_setup_network_name_and_password`: replace the random-password block with `TEST_ASSERT_EQUAL_STRING("openowon", WS_AP_PASS); TEST_ASSERT_EQUAL_size_t(WS_AP_PASS_LEN, strlen(WS_AP_PASS));` and in `test_wifi_qr_escapes` add `ws_qr_text(o, sizeof o, "OpenOWON-Setup-m", WS_AP_PASS); TEST_ASSERT_EQUAL_STRING("WIFI:T:WPA;S:OpenOWON-Setup-m;P:openowon;;", o);`
- [ ] **Step 2:** `pio test -e native -f test_link_wsetup` → FAIL (`WS_AP_PASS` undeclared).
- [ ] **Step 3:** define the constant, drop `ws_ap_pass`; in `wifi_start` copy `WS_AP_PASS` into `ap_pass` and stop reading/writing the `appass` key (leave any stored value unread).
- [ ] **Step 4:** test passes; `make link-fw` builds (skip with a note if ESP-IDF is not installed; disk has ~10 GB).
- [ ] **Step 5:** docs: link.md Wi-Fi setup step 1 names the password `openowon`; features.md row says so. Commit "Link: the setup network's password is openowon (forum #337)".

### Task 2: Clear (this browser only)

**Files:** Modify `esp32/web/js/core.js`, `esp32/web/js/app.js` (ingest, `wire*`), `esp32/web/index.html` (statistics header), `esp32/web/test/run.js`, `scripts/test-web.sh` (drive: click it), `docs/link.md` / `docs/features.md` (the page).

**Interfaces:** Produces `OO.keepAfter(times, cut) -> index` (first index with `times[i] >= cut`; `times.length` if none) and an element `#clear`.

- [ ] **Step 1: failing tests** in run.js: `eq(OO.keepAfter([1,2,3], 2), 1)`, `eq(OO.keepAfter([1,2,3], 9), 3)`, `eq(OO.keepAfter([], 5), 0)`; in the test-web.sh drive, after the existing steps: `E.clear.onclick(); step();` (must not throw).
- [ ] **Step 2:** `scripts/test-web.sh` → FAIL (`OO.keepAfter` undefined).
- [ ] **Step 3:** `clearedAt = 0`; Clear sets `clearedAt = Date.now()`, empties `D`, `sel`, `hover`, `captures`, `recStart`, sets `dirty`. In `ingest`, skip readings whose computed `t < clearedAt` (this is what stops a reconnect's burst refilling it). Button text "Clear", title "Start the statistics and plots afresh in this browser (reload the page for the full history)".
- [ ] **Step 4:** tests pass; open `esp32/web/index.html?demo=1` in a browser, press Clear: plot, histogram, statistics restart.
- [ ] **Step 5:** docs line; commit "Link page: Clear starts statistics and plots afresh in this browser (forum #337)".

### Task 3: Clock auto-sync

**Files:** Modify `esp32/web/js/core.js`, `esp32/web/js/app.js` (`onMessage` 'settings', `wireSettings` sync button), `esp32/web/test/run.js`, `docs/link.md`, `docs/features.md` (Clock row).

**Interfaces:** Produces
- `OO.clockPlan(dateReply, timeReply, now) -> { act: 'set'|'none'|'ask'|'error', diff: seconds (meter − device) }`; `now` a `Date`; replies as the meter sends them (`"2026,12,8"`, `"14,5,33"`) or `null`.
- `OO.clockCmds(now) -> ['SYST:DATE y,m,d', 'SYST:TIME h,m,s']`.
- `OO.clockSafe(now) -> bool` (false from 23:59:57 local).
- `OO.clockDiffText(diff) -> "41 s behind" | "1 h 0 min ahead"`.

- [ ] **Step 1: failing tests** in run.js, with `var n = new Date(2026, 11, 8, 14, 5, 33)`:
  - `clockPlan('0,0,0','0,0,0',n).act === 'set'`; `clockPlan('2026,12,8','14,5,34',n)` → `none`, diff 1; `('2026,12,8','14,4,52',n)` → `set`, diff −41; `('2026,12,8','13,5,33',n)` → `ask`, diff −3600; `(null,'14,5,33',n)` and `('x','14,5,33',n)` → `error`; `('2026,12,8','0,0,0',n)` → `error` (half set).
  - `clockCmds(n)` deep-equals `['SYST:DATE 2026,12,8','SYST:TIME 14,5,33']`.
  - `clockSafe(new Date(2026,11,8,23,59,57)) === false`, `clockSafe(n) === true`.
  - `clockDiffText(-41) === '41 s behind'`, `clockDiffText(3600) === '1 h 0 min ahead'`.
- [ ] **Step 2:** `scripts/test-web.sh` → FAIL.
- [ ] **Step 3:** wire: once per page load, on the first 'settings' that has a `clock` row, `cmd('SYST:DATE?')` then `cmd('SYST:TIME?')`, then `clockPlan` with the time of the second reply. `set` → `syncClock()` and toast "Meter clock set from this device" (unset) / "Meter clock corrected by 41 s"; `ask` → the existing `banner()` area with the text "The meter's clock is 1 h 0 min behind this device." and **Sync** / **Leave it** buttons; `none`/`error` → nothing. `syncClock()` (used by the button too) waits until `clockSafe(new Date())` then sends `clockCmds`. Live view (`scripts/link-bridge.py`) relays the same `cmd`/`reply` messages: no bridge change.
- [ ] **Step 4:** tests pass; demo mode still loads (smoke).
- [ ] **Step 5:** docs: link.md (Wi-Fi setup or a "The page" line) and features.md Clock row: the page sets the clock when it opens; asks when it's more than 5 min out. Commit "Link page: the meter's clock syncs when the page opens; asks when it's far out (forum #337)".

### Task 4: Transmit power as a saved setting, with a trial

**Files:** Modify `esp32/lib/linkutil/linkutil.{h,c}`, `test/test_link_util/test_link_util.c`, `esp32/src/wifi.c` (`tx_cap`, `wlog`, boot), `esp32/src/web.c` (two handlers; `max_uri_handlers` has room: 17 of 24 used), `esp32/src/board.h` (comment: default, not the only value). Create `scripts/link-txsweep.py`, `scripts/test_link_txsweep.py`.

**Interfaces:** Produces
- `int lu_txq_clamp(int qdbm)` → 8..80 (non-numbers are the caller's problem).
- `typedef struct { int qdbm, n, i; bool active; } lu_trial_t;` with `void lu_trial_start(lu_trial_t*, int qdbm, int n)`, `int lu_trial_next(lu_trial_t*)` → the level for the next join, or `-1` when done (then restore the saved level).
- HTTP: `GET /api/txpower` → `{"qdbm":20,"trial":false}`; `POST /api/txpower {"qdbm":N}` saves (NVS key `txq`), applies, `{"ok":true,"qdbm":N}`; `POST /api/txtrial {"qdbm":N,"n":K}` (K 1..20) → `{"ok":true}` and runs in the Wi-Fi task. Both `authorised(req)` like `/api/password`.
- Wi-Fi log entries gain `"txq"`; a boot entry `ev:'B'`, `why` = `esp_reset_reason()`.
- `scripts/link-txsweep.py http://<name>.local [--levels 20,28,34,44,52,60,78] [--n 10]` prints `dBm | joined | median join s | reasons | rssi`.

- [ ] **Step 1: failing tests** (test_link_util): `lu_txq_clamp(0)==8`, `(20)==20`, `(200)==80`; a trial of `(52, 3)` yields 52, 52, 52, −1 and `active` false after; `lu_trial_start(&t, 200, 3)` yields 80. test_link_txsweep.py: `summarise()` on a canned `/api/wifilog` JSON (two joins at txq 52: one `C` after 3.1 s, one fail `why 34`) gives `{'dBm': 13.0, 'joined': '1/2', 'reasons': '34'}`.
- [ ] **Step 2:** `pio test -e native -f test_link_util` and `python3 scripts/test_link_txsweep.py` → FAIL.
- [ ] **Step 3:** implement. In wifi.c: load `txq` at start (default `LINK_WIFI_MAX_TX_QDBM`); `tx_cap()` applies the current level; a trial suspends the setup-mode fallback (`ws` drop/boot timers) for its duration, and each join waits up to 20 s for connected/failed before the next; when `lu_trial_next` returns −1, apply the saved level and rejoin. Log each attempt with its `txq`.
- [ ] **Step 4:** tests pass; `make link-fw` builds.
- [ ] **Step 5:** link.md "Hardware notes": the default, `/api/txpower`, the trial, the script. Add `scripts/test_link_txsweep.py` to `make check` beside the other script tests. Commit "Link: transmit power saved on the C3, and a self-reverting trial for a bench sweep".

### Task 5: Docs and record

- [ ] `docs/link.md` troubleshooting "It won't join": mention the transmit power and the trial; `docs/test-plan.md` Link section: the open question "is 5 dBm still needed?" with the bench card below. `docs/backlog.md`: a row for this work (done offline; bench open). Commit.

### Task 6: Bench (owner; each step needs the owner's go)

1. Build `make link-release`; update the C3 from its page with `-c3-update.bin` (keeps Wi-Fi). Check `/api/txpower` answers.
2. Meter on, as fitted (holder, case closed), router where it usually is: `scripts/link-txsweep.py http://openowon-86e0.local --n 10`. About 10-15 min.
3. Only if levels above 5 dBm fail: repeat with the C3 fed from a USB charger (meter on its battery; the diode keeps the two apart); then with 100-470 µF across the C3's 5V and GND.
4. Decide the default (highest 10/10 level) with the owner; `POST /api/txpower` on this C3, and change `LINK_WIFI_MAX_TX_QDBM` for new builds only if the evidence holds for the Super Mini in general.
