# Stock firmware versions and the hardware they target

What OWON's application images say about the boards they were built for,
from the images in [`firmware/`](../firmware/README.md) (catalog, checksums,
sources). Analysed offline 2026-11-28; nothing here has been run on a meter.

Board-level reports from other owners (fuses, LDO, shielding, dates) are in
[`community-research.md`](community-research.md#hardware-versions); this file
is what the code itself shows.

## Summary

| | V2.1.2 (2021-05-25) | V4.7.0 | V4.9.1 (2026-01-11) |
| --- | --- | --- | --- |
| Size / end | 119,092 B, to 0x0801F934 | 150,804 B, to 0x08027514 | 165,504 B, to 0x0802AE80 |
| Load address | 0x08002800 | 0x08002800 | 0x08002800 |
| Packs over serial | 12 | 15 | 17 |
| Vector table | 43 IRQs | 43 IRQs | 43 IRQs |
| Initial SP | 0x20005260 | 0x20006550 | 0x20006350 |
| GPIO pin map | base map (below) | base + **PB0 analog, PA12 input** | same as V4.7.0 |
| ADC | none | **ADC1 ch 8 (PB0)** | same |
| Panel commands | DCS 0x28/0x29/0x2A/0x2B/0x2C | same | same, plus a fast glyph path (below) |
| Command table | RAM (from `.data`) | RAM 0x2000003E | flash 0x0801DB01 |
| Flash records | 0x0803D800 / F000 / F800 | same | same |
| Bootloader state page 0x0803D000 | never touched | **read and written at boot** | same |
| Languages | English, 中文 | English, 中文, **Deutsch** | English, 中文, Deutsch, **Русский** |
| `serial-update.py` checks | refused (known wrong for v3.x boards) | pass | pass; **installed and working on our XDM1241, 2026-11-29** |

## What the images agree on: one board family

The pin map is recovered from every `GPIO_Init` call
(`scripts/fw-callargs.py <img> <sym> gpio --summary`). It is **identical
across all three images** for every pin V2.1.2 uses:

| Pins | Use |
| --- | --- |
| PA0–PA7 | panel D0–D7 |
| PB1, PB2, PB10 | panel CS (`bootloader.md`), D/C, WR |
| PA11 | backlight, TIM1_CH4 (AF_PP) |
| PB11 | beeper, TIM2_CH4, full remap (AF_PP) |
| PA9 / PA10 | USART1 TX / RX |
| PB12–PB15 | HY3131 CS / CK / MISO (IPU) / MOSI |
| PA8, PA13 | outputs set up in the AFE init (PA13 is SWDIO) |
| PB5–PB9 ↔ PA14, PA15, PB3, PB4, PC13 | keypad: the two groups take turns driving (`keypad_row_select`, `keypad_scan`) |

So V2.1.2 drives the same panel bus, AFE bus, keypad, backlight and beeper
pins as the 4.x builds that run on GD32F303 boards. The keypad groups agree
with the map read off our meter (`lib/keypad`), which checks the tool
against something independent.

Also unchanged: the load address, the 10 KB bootloader slot, the three flash
records (data log 0x0803D800, preferences 0x0803F000, factory/calibration
0x0803F800), the panel command vocabulary, and the AFIO setup (only the TIM2
remap). **No app image disables SWJ**, yet all of them use PA13/PA14/PA15/PB3/PB4
as GPIO, so the bootloader must do it. That matches our meter (`bench.md`).

### The 43-IRQ vector table is not evidence of an STM32F103 build

Earlier notes took V2.1.2's 43-entry IRQ table as proof that it targets the
STM32F103. **The 4.x images, which run on GD32F303 boards, have the same
43-entry table**: the last handler is slot 58 and code starts at slot 59 in
all three. OWON kept the STM32F10x startup file. V2.1.2 may well be an
STM32-era build (owners and OWON say so, `community-research.md`), but the
vector table doesn't show it.

(`fw-triage.py` reports "155 external IRQs, load address QUESTIONABLE" for
the 4.x images. It measures the table up to the reset handler, and in 4.x
that sits 0x2AC in instead of 0x100. The table itself is 59 words.)

## What 4.x adds

### PB0: an analog input, read by ADC1

`0x08004A74` (both 4.x images) clocks ADC1, sets PB0 to analog, and
configures ADC1 for one software-triggered conversion of channel 8 (PB0) at
239.5 cycles, then calibrates it. `0x08004AEE` reads it. There are two
callers (V4.7.0 addresses):
- **boot** (`0x08004CEA`): `adc × 3.0 / 4096 × 2.388`, i.e. a 3.0 V reference
  (the debug header pin is labelled 3V) behind a divider of about 2.39:1,
  stored as the starting value;
- **periodic** (`0x080087CA`, only when a RAM flag is 1): the same reading,
  scaled, smoothed 99:1 into that value, then a small multi-segment icon is
  drawn.

**Most likely a battery gauge.** The XDM1041 takes an optional Li-ion pack,
and a 2.39:1 divider puts a 3.0–4.2 V cell at 1.26–1.76 V on the pin.
Unconfirmed: what is on PB0 on each board, and where the RAM flag comes
from.

### PA12: a digital input

Set up as input, pull-up mode, at `0x08004DDA` (V4.7.0), immediately followed
by `pin_write(GPIOA, PA12, 0)` (`0x0800529C` → `GPIO_ResetBits`). On this GPIO
that writes ODR = 0, which selects the pull-**down**.

**PA12 is stock's auto power-off line** (read 2026-12-08). Only one other call
in the whole image touches it: `pin_write(GPIOA, PA12, 1)` (V4.9.1 `0x0800537A`,
V4.7.0 `0x080051E6`), which switches the input's pull from down to **up**. It
runs in `stock_TIM4_IRQHandler` (`0x080051AC`), which also counts a word at
`0x20003720+0x3EC` once a tick. A key press flag clears the count. The
limit is a float setting (RAM `0x20001548+0x14`, -1.0 = never) times
60 × 60 × 1000: hours, on a 1 ms tick. When the count passes the limit, PA12 goes
to pull-up. The settings loader prints `auto off time %f default!` when the
stored value is invalid. So the GD32 asks for power-off through a weak pull on
PA12 (LQFP48 pin 33). That points to the ATtiny202 (U6) reading this line
and cutting `PWR_EN` when it goes high. V2.1.2, the mains XDM1041 build, has
neither the pin nor the string. **Confirmed on our meter 2026-12-08:** our firmware switching PA12 to
pull-up (as stock does, never driven) switched the meter off.

Our firmware reads PB0 for the battery gauge (B47). Since 2026-12-08 it asks for power-off as stock does, PA12 pulled up (AUTO OFF, LOW BATT OFF, POWER OFF; `lib/app/power.h`), never driven; until asked it leaves PA12 as the chip resets it (stock pulls it down at power-on), so boards that use the pin otherwise see no change. If the meter is still running 3 s after the request, it lets go and carries on.

### The bootloader handshake (0x0803D000)

At start-up (`0x08016D80` in V4.9.1) the app reads 12 bytes from 0x0803D000,
the bootloader's state page (`bootloader.md`). If word +8 is not `0x50505050`,
it computes a CRC-16/CCITT (poly 0x1021) over all **117 pages of 2 KB from
0x08002800**, exactly the area the bootloader erases for an update. It
stores the CRC, sets word +8 to `0x50505050` and writes the 12 bytes back
(`0x0800770C`: erase 0x0803D000–0x0803D7FF, then program).

V2.1.2 never touches this page, so the handshake is part of the 4.x app and
bootloader generation, which our meter has. Two leads for `bootloader.md`'s
open question about the stored CRC:
- The CRC loop reads bytes with `ldrsb` (sign-extended), not `ldrb`. A
  straight CRC-16/CCITT won't reproduce it for bytes ≥ 0x80.
- It covers the whole erased area, 0xFF padding included, not just the packs.

Our firmware does not write this page and runs normally. So the bootloader
does not require the handshake to boot the app, at least while the marker is
absent.

### V4.9.1 only: a fast text path

V4.9.1 adds a 1-bit-per-pixel glyph blitter (`0x08018150`). It bit-bangs the
panel bus directly through GPIOA BSRR/BRR (data) and GPIOB BRR/BSRR (WR,
PB10), plus a second window helper for 2×2 plots (`0x08006BEA`). Same pins
and the same DCS opcodes: a speed-up, not new hardware. It also uses TIM2
CCR4 directly (the beeper's duty, i.e. volume) and reads TIM4's counter.

### Languages

Read from the UI strings in each image (the language menu's own names and
labels such as 直流电压 / "Функция"):

| | English | 中文 (Chinese) | Deutsch | Русский |
| --- | --- | --- | --- | --- |
| V2.1.2 | yes | yes (GBK) | no | no |
| V4.7.0 | yes | yes (GBK) | yes | not found |
| V4.9.1 | yes | yes (UTF-8) | yes | yes (UTF-8) |

"Not found" means no Russian strings in UTF-8, CP1251, KOI8-R, CP866,
ISO 8859-5 or UTF-16, raw or in the unpacked `.data`. A private glyph
encoding can't be ruled out, because V4.2.0 shows Russian on an owner's
XDM1241 (#306, screenshot). V4.9.1 switched all UI text to UTF-8.

## One image for XDM1041 and XDM1241

None of the images carries a model name or version string. The model
(`XDM1241`) and the version shown (`V4.3.0` on ours) live in the **factory
record** at 0x0803F800 (`settings-storage.md`). That supports the V4.9.1
uploader's claim that one OS file serves both models: the record, which an
OS update never writes, tells the code what it is.

The same explains OWON's per-meter packages (kernel-error.de: `OS--…bin`
plus `TX-<serial>.bin`). The OS is generic; the `TX` file is almost certainly
that serial number's factory record. **Never flash another meter's TX file:
it carries someone else's calibration.**

## V4.9.1 as a way back to stock

**Tested on our meter on 2026-11-29: V4.9.1 works on a `dig_v1.7` XDM1241.**
Installed from OpenOWON with `serial-update.py --restore --reset` (17 packs,
each acknowledged); stock started, and the owner checked display, keys and
readings. Over SCPI it answers `OWON,XDM1241,<serial>,V4.3.0,3`: the version
is the factory record's, not the file's, which confirms the section above.
The factory record read back (`serial-dump.py`, read-only) is byte-identical
to the dumps taken under the original V4.3.0 on 2026-11-08/09.

Why it was expected to work, from the offline analysis:
- it passes every check `serial-update.py` makes (linked at 0x08002800, 17
  packs, ends far below 0x0803D800);
- it uses the same three records, so our factory record (calibration
  included) would be read where it is;
- it belongs to the bootloader generation our meter has (the 0x0803D000
  handshake);
- its pin map is a superset of what our board is known to wire.

Still open: other board revisions (#304 warns that firmware isn't universal
across them) and the XDM1041. Its provenance is the poster's word; avrnoob
(#301) also restored a meter with it, and the uploader reports it updating
4.2.1.

## Open

- ~~What PA12 is~~ (stock's auto power-off request, above; to confirm on the meter). Whether the PB0 gauge is a battery: yes (B47).
- Whether the bootloader checks the 0x0803D000 CRC once the marker is set.
- 3.x images: none in hand. They would show whether "different LCD panel"
  (OWON, about 3.x) changed anything in the app, or only in the bootloader,
  which does the panel init.
- 1.x images: "the screen changed" (#112, #250).

## How to reproduce

```sh
pip install capstone
python3 -I scripts/fw-triage.py firmware/XDM1041_OS_V4.9.1_20260111.bin
python3 -I scripts/fw-callargs.py firmware/XDM1041_OS_V4.9.1_20260111.bin \
    symbols/xdm1041_v4.9.1.sym gpio --summary
python3 -I scripts/fw-callargs.py firmware/XDM1041_OS_V4.9.1_20260111.bin \
    symbols/xdm1041_v4.9.1.sym lcd
```

`.data` for the 4.x images: scatter table at 0x08026784 (V4.7.0) and
0x0802A324 (V4.9.1). The same `__decompress1` scheme applies:
`unpack-data.py --src 0x080268E0 --dst 0x20000000 --len 6684` (V4.7.0)
gives the panel command table at 0x2000003E. That table is byte-identical to
the plain one V4.9.1 keeps in flash, which validates the decompressor on a
second build. (Ignore the "display command table @ RAM 0x2000003A" line it
prints: that address is V2.1.2's.)
