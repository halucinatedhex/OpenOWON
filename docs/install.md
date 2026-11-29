# Installing OpenOWON

OpenOWON installs over the meter's USB serial port, through OWON's own
bootloader: the same path OWON uses for its updates. No opening the case,
no debug probe.

> **Installing replaces your OWON firmware, but there is a way back.**
>
> The bootloader erases the whole application before writing a new one,
> and you can't back the stock firmware up first: the chip is
> **readout-protected** (below). OWON doesn't publish its V4.x firmware
> and declined to send it when asked (2026-11).
>
> Another owner posted stock **V4.9.1**, which is in `firmware/`. We put it
> back on our XDM1241 with the installer on 2026-11-29 and it works:
> display, keys and readings normal, calibration untouched
> ([below](#installing-owons-firmware-stock-v491)). That is one meter and
> one board revision (`XDM1041_dig_v1.7`, GD32F303); it is not OWON's
> word, and it may not be the version your meter shipped with.
>
> **Your calibration is kept.** It lives in its own flash page, which the
> installer never writes, and OpenOWON reads it, never changes it.

## Why there is no backup: readout protection

The meter's GD32F303 has readout protection switched on from the factory.
A debug probe can identify the chip, but it can't read the flash, so the
stock firmware can't be copied off the meter. The protection can be
cleared, but **clearing it erases the whole chip, bootloader included**,
and the bootloader is what makes serial updates (and recovery) possible.
Never clear it. Details: [`readout-protection.md`](readout-protection.md).

What *can* be read safely, over serial, is the **factory calibration
record**, and the installer insists you save it first.

## What you need

1. **The meter's USB cable and a computer with Python 3 and pyserial**
   (`python3 -m pip install pyserial`). macOS, Linux and Windows all work:
   no OWON software is needed. The port is `/dev/cu.usbserial-XXXX` on a
   Mac, usually `/dev/ttyUSB0` on Linux (check `ls /dev/ttyUSB* /dev/ttyACM*`
   with the meter plugged in), `COMx` on Windows.
2. **The firmware image**: `OpenOWON-<version>-xdm1241.bin` from
   [Releases](https://github.com/halucinatedhex/OpenOWON/releases) (check it
   against `SHA256SUMS`), or build it:
   `pio run -e xdm1241-ui` → `.pio/build/xdm1241-ui/firmware.bin`.

## First install

1. **Save your calibration record** (read-only; writes
   `backups/serial-<date>/`):
   ```sh
   scripts/serial-dump.py /dev/cu.usbserial-XXXX
   ```
   Keep that folder somewhere safe.
2. **Install**, naming stock V4.9.1 as your way back:
   ```sh
   scripts/serial-update.py /dev/cu.usbserial-XXXX firmware.bin \
       --stock firmware/XDM1041_OS_V4.9.1_20260111.bin
   ```
   It checks both images and asks you to type `INSTALL`. (Without a stock
   image, `--no-way-back` also works: it insists on your saved calibration
   and asks you to type `NO WAY BACK`.)
3. **Switch the meter off before you start**, and switch it on when it
   says **"Switch the meter ON now"**. The bootloader only listens for a
   moment after power-on. Stock ignores the call (V4.9.1 sends nothing
   back), and the installer ignores anything a running firmware says in
   words. If it stops at "no acknowledgement to the area byte", the
   bootloader answered and then went quiet, most likely because the meter
   was switched off again (seen once, 2026-11-29): switch off and run it
   again. A normal area acknowledgement takes about 2.5 s: that is the
   erase.
4. It writes the image in 10 KB packs, each acknowledged by the meter (about
   20 s in all), then starts OpenOWON.

If you have OWON's own update file for your meter, you can pass that to
`--stock` instead, and keep it.

## Updating

With OpenOWON running, no power cycle is needed:

```sh
scripts/serial-update.py /dev/cu.usbserial-XXXX firmware.bin --stock-gone --reset
```

The installer asks the meter `*IDN?`; only if OpenOWON answers does it
reset the meter into the bootloader and install. If anything else answers
(or nothing), it stops without writing. Every update rewrites the whole
application area, so **settings and recordings are cleared** by an update.

## Installing OWON's firmware (stock V4.9.1)

The same script installs OWON's own firmware, back over OpenOWON or on a
stock meter, without OWON's Windows tool:

```sh
git clone https://github.com/halucinatedhex/OpenOWON && cd OpenOWON
python3 -m pip install pyserial
scripts/serial-update.py /dev/ttyUSB0 firmware/XDM1041_OS_V4.9.1_20260111.bin --restore
```

Switch the meter off first, type `INSTALL`, then switch it on when it
asks. Coming
from OpenOWON, add `--reset` and no power cycle is needed. The same
rules hold as for OpenOWON: area 5 (the application) only, never area 2
(calibration, the area behind the corrupted calibration in thread #194);
the image is checked before anything is sent; every 10 KB pack is
acknowledged; the bootloader is untouched, so a failed transfer can be
run again. Your model name, serial number and calibration live in the
factory record, which this never writes.

**Tested on 2026-11-29** on our XDM1241 (`XDM1041_dig_v1.7`, GD32F303),
from OpenOWON with `--restore --reset`: all 17 packs acknowledged, stock
V4.9.1 started, display, keys and readings normal. The meter reports
`V4.3.0` over SCPI and on screen, because the model and version shown come
from the factory record, not the firmware file. The factory record
(calibration included) read back byte-identical to a dump taken under the
original stock firmware three weeks earlier. From a stock meter the
bootloader steps are the same; only the power cycle differs. Other boards
and versions: please report back. The languages each stock version offers
are in `firmware-versions.md`.

Back to OpenOWON from stock: the first-install command above, with the
meter off until it asks (stock can't be reset into the bootloader over
serial). **Round trip done on our meter on 2026-11-29**: OpenOWON → stock
V4.9.1 → OpenOWON 0.1.0 (the release `.bin`, with `--stock` naming V4.9.1).

Never install V2.1.2 on a GD32 board: the script refuses it.

## If something goes wrong

The bootloader is never touched, and it runs first at every power-on. So
whatever state the application is in (half written, crashing), switching
the meter on while the installer is calling gets you back into the
bootloader. Run the installer again.

## What the installer checks, and what it never does

| | |
| --- | --- |
| Writes calibration (bootloader area 2) | **never**: there is no option for it, and the code refuses any area but 5 |
| Image linked for the app slot | stack pointer in RAM; reset and exception vectors inside the image at 0x08002800 |
| Size | OpenOWON must end before 0x08030000, where its own data log starts; a stock image (`--restore`) before 0x0803D800, stock's own records |
| Known-wrong images | refused by hash (stock V2.1.2, built for the older board) |
| First install without OWON's file | `--no-way-back`, a saved calibration record, and the phrase typed |
| Updates | the meter must answer as OpenOWON before anything is written |
| You are there | needs a terminal and the phrase typed (or `--confirm` with it) |
| Every step | acknowledged by the meter within 10–30 s, or it stops |

Check what it would do without touching the meter: add `--check`.

The bootloader protocol, from OWON's updater as captured by Petteri
Aimonen, is in [`community-research.md`](community-research.md); what the
bootloader erases is in [`bootloader.md`](bootloader.md).
