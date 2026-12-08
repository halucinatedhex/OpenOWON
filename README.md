# OpenOWON

Open-source replacement firmware for the OWON XDM1241 and XDM1041 bench
multimeters. It does everything the stock firmware does, faster, and adds
live graphs, a large data log, power measurement and more.

It installs over USB with a desktop app, without opening the case, and you
can go back to OWON's firmware at any time. Your meter's factory
calibration is used as is and never modified.

<p align="center">
<img src="docs/screens/on-the-meter.gif" width="80%" alt="OpenOWON on an XDM1241: probing a 1.5 kΩ resistor, autoranging from overload to the reading">
</p>

## Features

- **Fast autoranging:** goes straight to the right range, typically in
  under a second (stock takes several).
- **Up to 16 readings a second** (stock: 1–3), and a continuity beeper
  that reacts within tens of milliseconds.
- **Graphs and statistics:** a live trend graph and histogram, full screen
  or under the reading; min, max, average and standard deviation.
- **Data logging:** 10,668 readings (stock: 1,000), from every 15 ms to
  every 5 minutes, kept through power cuts, browsable on screen and
  downloadable over USB.
- **Saved readings:** F5 saves the reading on screen to a list of 169, each
  in its own unit (volts, then amps, then ohms...), with its time; reviewed
  on the meter as a list or downloaded over USB.
- **Power and energy:** watts, Wh and Ah from current and voltage on one
  connection.
- **More measurement tools:** auto-hold, a bar graph, AC + DC on one
  input, PT1000 sensors, and a duty-cycle alarm for the 10 A input.
- **A nicer meter to use:** five colour themes, steady digits that don't
  shift as the reading changes, an adjustable beeper with its own key-click
  volume, an F5 shortcut key, and a backlight that dims without whining.
  It switches itself off after an idle time or on an empty battery.
  Every setting is remembered.
- **Standard SCPI remote control** over USB, compatible with stock's reply
  formats.
- **Live view in your browser** from the installer app: a big reading,
  scientific plots, statistics and a histogram over any stretch, and every
  control, over the USB cable (from OpenOWON 0.2.0).
- **OpenOWON Link (optional):** an ESP32-C3 board in place of the meter's
  USB board puts the same page on your Wi-Fi, from a phone or any computer,
  keeps USB working, and takes SCPI over the network on port 5025 for
  sigrok and other instrument software ([build it](docs/link.md)).

<p align="center">
<img src="docs/screens/hero-mini-trend.png" width="32%" alt="The reading with its trend underneath, synthwave theme">
<img src="docs/screens/hero-histogram.png" width="32%" alt="Histogram of a noisy input, paper theme">
<img src="docs/screens/hero-mini-hist.png" width="32%" alt="The reading with its histogram underneath, amber theme">
</p>

See [OpenOWON compared with stock](docs/comparison.md) for the full list.

## Supported meters

| Meter | Status |
| --- | --- |
| OWON XDM1241 (stock firmware V4.x) | Supported |
| OWON XDM1041 (stock firmware V4.x) | Reported working |
| XDM1041 / XDM1241 with stock firmware V3.x | Reported working |
| XDM1041 / XDM1241 with stock firmware V2.x (older STM32 board) | Not supported |
| OWON XDM2041 | Not supported |

Every meter reported so far, with its board and stock version, is in the
[install guide](docs/install.md#which-meters-it-runs-on).

## Installing

You need the meter's USB cable and a Windows, macOS or Linux computer.

1. Download the **installer app** for your computer from
   [Releases](https://github.com/halucinatedhex/OpenOWON/releases).
2. Download OWON's stock firmware,
   [`XDM1041_OS_V4.9.1_20260111.bin`](https://github.com/halucinatedhex/OpenOWON/raw/main/firmware/XDM1041_OS_V4.9.1_20260111.bin).
   It's your way back to stock: OWON doesn't publish it, and the meter's
   own copy can't be backed up.
3. Open the app, choose the meter's port, then press **Back up** to save
   your calibration.
4. Choose the stock file under **Stock image**, press **Install**, and
   confirm. Switch the meter off and on again when the app asks.

Later updates are one click, with no power cycle. **Restore stock** puts
OWON's firmware back.

<p align="center">
<img src="docs/screens/installer-app.png" width="60%" alt="The OpenOWON installer app">
</p>

The [install guide](docs/install.md) has the details, troubleshooting, and
the command-line installer.

## Documentation

- [Install guide](docs/install.md)
- [User guide](docs/features.md): keys, screens, menus, recording
- [Remote control (SCPI)](docs/scpi.md)
- [Developer guide](docs/developer-guide.md)
- [OpenOWON Link](docs/link.md): the meter on your Wi-Fi, with an ESP32-C3 inside it
- [All documentation](docs/README.md), including how the stock firmware
  and hardware were reverse-engineered

## Safety

- **Your factory calibration is never written.** The firmware only reads
  it, and the installer can't send the bootloader command that rewrites it.
- **Avoid the stock firmware's hidden service menus and commands** (the
  UTILITY-MATH / UTILITY-DUAL key sequences and `INT:START`): they can
  erase calibration ([details](docs/community-research.md)).

## Building from source

```sh
make setup              # once: checks the reference firmware image, generates fonts
make check              # all tests, the simulator and the firmware builds; no meter needed
make sim                # run the whole meter on your computer (screenshots in build/)
pio run -e xdm1241-ui   # the firmware: .pio/build/xdm1241-ui/firmware.bin
```

Needs [PlatformIO](https://platformio.org) and Python 3. Start with the
[developer guide](docs/developer-guide.md); planned work is in the
[backlog](docs/backlog.md).

## Credits

OpenOWON stands on what other owners found and shared:

- **The EEVblog community**, in the thread
  [OWON XDM1041, the unknown multimeter](https://www.eevblog.com/forum/testgear/owon-xdm1041-the-unknown-multimeter/):
  five years of measurements, hardware revisions, stock's quirks and the
  service commands to avoid. Our [summary](docs/community-research.md)
  cites posts by number.
- **Petteri Aimonen**,
  [owon-xdm2041-info](https://github.com/PetteriAimonen/owon-xdm2041-info):
  OWON's bootloader protocol (the reason this installs over USB at all),
  the calibration record, and decoded HY3131 captures of the sibling
  XDM2041, which our recovered register table was checked against.
- **TheHWcave**, [OWON-XDM1041](https://github.com/TheHWcave/OWON-XDM1041):
  the SCPI command list, a logger, and OWON's updater with firmware 2.1.2,
  the image this project's reverse engineering started from.
- **Digilent**,
  [Arduino-DMMShield-Library](https://github.com/Digilent/Arduino-DMMShield-Library):
  an open HY3131 driver, our reference for the chip's register layout.
- **aziemer**, [Project Phoenix](https://github.com/aziemer/Project-Phoenix):
  open firmware for the XDM2041 family, proof that a replacement was
  possible.
- **Elektroarzt**'s ESP32 interface board (`owon-xdm-remote`, EEVblog #256),
  the model for our own Wi-Fi plans.

Tools: [Ghidra](https://ghidra-sre.org),
[Unicorn](https://www.unicorn-engine.org) (stock's front-end table was
recovered by running v2.1.2 in it), [PlatformIO](https://platformio.org),
[Unity](https://www.throwtheswitch.org/unity). Labels are set in
[Liberation Sans](https://github.com/liberationfonts/liberation-fonts)
(SIL Open Font License, `lib/ui/LICENSE-Liberation`).

## Licence

OpenOWON is free software under the [GNU General Public License v3.0](LICENSE):
use it, change it and share it; if you distribute it, changed or not,
share the source under the same licence. The label font keeps its own
licence (SIL OFL 1.1, `lib/ui/LICENSE-Liberation`).

## Not affiliated with OWON

An independent project. OWON's stock firmware images are redistributed in
`firmware/` (catalog, sources and checksums in its README), as a way back to
stock and for analysis; they remain OWON's code. OWON's manual and the
datasheets are not included: the READMEs in `docs/manual/` and
`docs/datasheets/` say where to get them.
