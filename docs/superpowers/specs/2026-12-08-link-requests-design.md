# Link: clock auto-sync, Clear, a simple setup password, transmit power on trial

Forum #337 (Aluminio, the first Link built outside the owner's meter) asked
for clock sync with the PC, a clear button for statistics and plots, and an
easy setup password, and reported trouble joining Wi-Fi. The owner also
wants the 5 dBm transmit cap re-examined: it was set on 2026-12-04 while
other things were wrong (a battery-board cable found partly unplugged on
12-06; the C3 since moved into the printed holder).

## Decisions (owner, 2026-12-08)

| Request | Decision |
| --- | --- |
| Clock | **auto-sync in the page** (no NTP on the C3) |
| Clear | **this browser only**: the C3's history and other viewers are untouched |
| Setup password | **simple and fixed**: "it's a simple home use device" |
| Transmit power | investigate; offline work first, the bench sweep needs the owner |

## Clock auto-sync (page only: no meter change, so no meter install)

Today: a **Sync from this computer** button (⚙ → System → Clock) sends
`SYST:DATE y,m,d` then `SYST:TIME h,m,s` from the browser's local time. The
meter keeps local wall-clock time in its RTC (no zone, whole seconds,
~3 s/day drift). The button never showed until `5c40fa8`.

New: once per page load, after the meter's settings arrive and only if it
has a clock row, the page reads `SYST:DATE?` and `SYST:TIME?` and compares
with the device's clock:

| Meter clock | Action |
| --- | --- |
| not set (`0,0,0`) | set it, toast "Meter clock set from this device" |
| within 2 s | nothing |
| 2 s to 5 min out | set it (drift), toast "Meter clock corrected by 41 s" |
| more than 5 min out | **ask** in a bar: "The meter's clock is 1 h 0 min behind this device. [Sync] [Leave it]". A device in another time zone, or one side on daylight-saving time, must not move the meter's clock silently |

Every set (automatic or the button) waits if the device's time is within 3 s
of midnight, so the date and time commands can't straddle a day.
*My call:* the 2 s / 5 min thresholds; asking above 5 min.

## Clear (this browser only)

A **Clear** button beside the statistics. It empties the page's session:
plot, histogram, statistics, selection, captures. Readings arriving after it
build a new session. A reconnect's backlog burst must not bring cleared
readings back: readings timed before the clear are dropped. Reloading the
page shows the C3's full history again (said in the button's tooltip).

## Setup password: `openowon`

The setup network's password becomes the fixed `openowon` (WPA2's minimum
is 8 characters), the same on every Link, shown on the meter as now and in
the join QR code. The random password stored on the C3 (`appass`) is no
longer used. The docs say it plainly. Accepted by the owner: anyone in range
during the few minutes setup mode is up could join it.

## Transmit power on trial

The cap is a build constant (`LINK_WIFI_MAX_TX_QDBM`, 5 dBm). It becomes a
setting saved on the C3 (default 5 dBm until the bench says otherwise), and
the C3 gets a **trial** it runs itself, so a bad level can't strand it:
`POST /api/txtrial {"qdbm": 52, "n": 10}` drops and rejoins the saved
network n times at that level, logs each result (power, outcome, reason,
signal, time to join) to the Wi-Fi log, then goes back to the saved level.
`POST /api/txpower {"qdbm": …}` changes the saved level. The Wi-Fi log also
records the reset reason at boot (a brown-out would show there).
`scripts/link-txsweep.py` drives a sweep over HTTP and prints a table.

Bench (owner): 5, 7, 8.5, 11, 13, 15, 19.5 dBm × 10 joins, as fitted; then,
only if the results call for them, with the C3 fed from a USB charger (the
meter's supply out of the picture) and with 100-470 µF on its 5V pin. Then
the default becomes the highest level that joins 10/10. An adaptive
step-down is a later decision, on the data.

## Not in scope

NTP; a time-zone setting; a user-chosen setup password; changing the
meter's firmware.
