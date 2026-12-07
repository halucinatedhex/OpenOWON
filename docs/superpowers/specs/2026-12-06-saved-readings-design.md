# Saved readings: an on-meter list in mixed units (0.2.0)

## Why

Forum #329/#331 (Aldo22): stock keeps a list of readings on the meter, and
an owner uses it to save readings by hand in mixed units (V, A, Ω) and
review them later. A graph doesn't do that job. OpenOWON's recording holds
one quantity and shows as a graph, so it can't. Stock's log stores a
function and range for every point and shows them 9 rows to a page
(`docs/settings-storage.md`); that is the behaviour to match.

## Goals

- Save the reading on screen, in whatever function and unit, with one key.
- Review the saved readings on the meter as a list: number, value, unit,
  time taken.
- Survive power cuts; read them over serial in stock's per-point format.

Non-goals: graphing the saved list; saving from the Live view page (later);
changing the existing recording, which stays as it is.

Anti-goals: anything that writes at or above 0x0803D800; losing saved
readings silently (a full list refuses, it never overwrites).

## Approaches

1. Let MANUAL recordings mix units and add a list view to the record
   screen. One concept, ~5,300 points, but changes the recording's format.
2. **A separate saved list beside the recording** (chosen by the owner,
   2026-12-06): its own flash pages, its own screen; recordings untouched.
3. A list view of the current recording only: one unit, doesn't meet #331.

## Design

**Storage** (`lib/savelist`, new, host-tested on the NOR model and
power-cut fuzzed like `lib/datalog`): the two free pages
0x0803C800-0x0803D7FF (below the stock region; `lib/store` uses only the
first two pages of 0x0803B800-0x0803D7FF). Each page: a 16-byte header
(list number, page index, magic programmed last), then 12-byte entries:
value (float32, NaN stored as 0x7FC00000, overload +Inf), time (Unix
seconds, 0 without a clock), and a meta word written last (function, the
recording's unit tag `app_rec_tag`, a valid bit) so a cut entry is never
read. An erased word ends the data. 169 entries a page, **338 in all**.
Page 1 belongs to the list only if its header carries the list number and
index 1; it is erased when reached (the bootloader's update erase stops at
0x0803CFFF, so page 1 can hold a stale page after an update; the rule
above ignores it). Full: SAVE refuses and says FULL. CLEAR erases both
pages (new list number).

**HAL:** a third gated flash region, `SAVE_LO/SAVE_HI`, with a static
assert that it ends at or below 0x0803D800 and doesn't overlap the
settings pages; `platform_t` gets `save_flash` (NULL: no saved list).

**Keys and screens:**
- RECORD now cycles: measurement → RECORD screen → **SAVED** screen →
  measurement. F5 EXIT on either returns to the measurement.
- SAVED screen: the list, 9 rows a page, newest page first on opening:
  `#12  12.0034 V DC  14:05:32` (clock time if set, else no time). ▲/▼
  scroll a row, RANGE a page. Softkeys: F1 **SAVE KEY** ON/OFF, F2
  **DELETE LAST**, F3 **CLEAR** (press twice: the label turns to SURE?),
  F4 —, F5 EXIT.
- While SAVE KEY is ON, the measurement screen's F5 is **SAVE** in every
  function (labelled SAVE), overriding its usual job (shortcut, A jack,
  temperature unit, period) until SAVE KEY is turned off. A save beeps the
  click and flashes `SAVED #n` in the status line; FULL or an overload
  says so. Off at power-on (not a stored setting).
- The value saved is what the display shows (`app_measurement`: REL,
  dBm/dB, temperature unit, period, power mode's watts).

**SCPI:** `SAVE:DATA?` returns stock's per-point format
(`start:n,DCV,12.0034,VDC,...,end`, via the existing `rec_point`);
`SAVE:COUNt?`, `SAVE:CAPacity?`, `SAVE:TAKE` (save the current reading),
`SAVE:CLEar`, `SAVE:TIME? <n>`.

**Docs:** `features.md` "Saved readings" section, `comparison.md` row,
`scpi.md` commands, `boot.md` flash map, README feature line.

## Changed in building (2026-12-06)

- **One page, 169 readings**, not two: 0x0803D000 is OWON's bootloader
  state page (`docs/bootloader.md`), caught before any install. The HAL now
  refuses it for every region and the flash model ends below it.
- DELETE LAST appends a marker instead of zeroing the entry: the FMC won't
  program a word that isn't erased.

## Left to the builder

Row layout and fonts on the SAVED screen; exact status-line wording;
how `DELETE LAST` marks an entry (an all-zero meta word is the natural
tombstone on NOR).
