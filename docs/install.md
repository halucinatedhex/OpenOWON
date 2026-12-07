# Installing OpenOWON

OpenOWON installs over the meter's USB port, through OWON's own
bootloader (the same route OWON's updates take). There are two ways to do
it:

- **[The installer app](#the-installer-app)** for Windows, macOS and Linux.
  Most people should use this.
- **[The command line](#command-line)**, for developers and your own
  builds.

Both run the same checks and never write your calibration.

## Before you start

- **Your calibration is safe.** It is stored separately from the firmware;
  installing never writes it, and OpenOWON only reads it.
- **Keep a copy of OWON's firmware.** The meter's own copy can't be backed
  up (the chip is read-protected), and OWON doesn't publish its firmware.
  Download stock V4.9.1,
  [`XDM1041_OS_V4.9.1_20260111.bin`](https://github.com/halucinatedhex/OpenOWON/raw/main/firmware/XDM1041_OS_V4.9.1_20260111.bin),
  and keep it: it's your way back to stock. (It is also on
  [archive.org](https://archive.org/details/xdm-1041-os-v-4.9.1-20260111).)
- **Every install clears OpenOWON's settings and recordings.** Download any
  recordings you want to keep first.

## Which meters it runs on

OpenOWON runs on the XDM1241 and XDM1041 with the GD32 digital board
(stock firmware V3.x and V4.x). The meters below have run it. "Tested" is
the developer's own meter, checked against reference parts; the rest are
owners' reports on the
[EEVblog thread](https://www.eevblog.com/forum/testgear/owon-xdm1041-the-unknown-multimeter/)
and GitHub.

| Meter | Digital board | Stock firmware it replaced | Result | Source |
| --- | --- | --- | --- | --- |
| XDM1241 | XDM1041_dig v1.7 | V4.3.0 | works, every function checked | tested |
| XDM1241 | not stated | V4.2 | works | forum #327 |
| XDM1241 | not stated | not stated | works | forum #312 |
| XDM1041 | not stated | V4.2 | works; installed with the Windows app on Windows 11 | GitHub issue #1, forum #313, #326 |
| XDM1041 | XDM1041_dig V1.5 | V3.7.0 | installed and running | forum #322 |
| XDM1041 | XDM1041_dig V1.3 | V3.3.0 | works; installed with the installer app | forum #334 |
| not stated | XDM1041_dig V1.1 | V3.0.1 | "everything looks good" | forum #323 |

Not supported: meters with stock firmware V2.x (an older board with an
STM32), and the XDM2041.

**Meters that came with V3.x:** the way back is stock V4.9.1, the only
stock image available; nobody has reported putting it on a V3 board yet.
OWON may send a V3 update file if you ask.

If OpenOWON runs on your meter, a post on the thread with its model,
board and stock version helps the next owner.

## The installer app

![The OpenOWON installer app](screens/installer-app.png)

### Download

Get the file for your computer from [Releases](https://github.com/halucinatedhex/OpenOWON/releases).

| System | File | Opening it the first time |
| --- | --- | --- |
| Windows | `OpenOWON-Installer-<version>-windows.exe` | Windows may warn about an unknown publisher: click **More info**, then **Run anyway** |
| macOS (Apple Silicon) | `OpenOWON-Installer-<version>-macos.zip`: unzip, then open the app | macOS blocks it the first time: open **System Settings → Privacy & Security** and click **Open Anyway** |
| Linux (x86-64) | `OpenOWON-Installer-<version>-linux.tar.gz`: extract and run | add yourself to the `dialout` group first (see [Troubleshooting](#troubleshooting)) |

On an Intel Mac, or anywhere else with Python 3, you can run the app from
source: see [Command line](#command-line).

### First install

Your meter is running OWON's firmware.

1. Connect the meter and switch it on.
2. Choose the meter's **Port** (marked "meter?") and press **Check meter**.
   It should say *stock firmware*.
3. Press **Back up**. This saves your calibration to
   `Documents/OpenOWON backups`. The app won't install without a backup.
4. Under **Stock image**, press **Choose…** and select the V4.9.1 file.
5. Press **Install**. The app says what will be erased; press **Install**
   again in that box to go ahead (Return alone doesn't).
6. When the app says **Switch the meter OFF, then ON again**, do it. The
   bootloader only listens briefly after power-on.

Installing takes about 20 seconds, then OpenOWON starts.

### Updating

Your meter is running OpenOWON. Press **Install** and confirm. The
app restarts the meter into the bootloader itself; you don't need to
switch it off.

### Going back to stock

Choose the stock image as above, then press **Restore stock**.

### Live view

With OpenOWON 0.2.0 or later on the meter, **Live view** (next to **Check
meter**) opens the meter in your web browser: a big live reading, a plot
with lin/log axes and selectable traces, statistics and a histogram over any
stretch you pick, and every control and setting. It runs on your computer
over the USB cable, with nothing else to install, and only on this computer
(the page is served on `127.0.0.1`).

The live view holds the meter's port while it runs: **Stop live view**, or
any other button, hands it back. An older OpenOWON says it needs updating;
stock firmware has no live view. ([User guide](features.md#live-view).)

With an [OpenOWON Link](link.md) fitted, the Link's own page is the live
view: on the Link's port, **Live view** gives its address
(`http://openowon-xxxx.local`, also in the meter's Utility → **WI-FI
SETUP**) and offers to open it. Through the Link's USB the readings go to
that page, not to the computer.

### OpenOWON Link flash (optional)

Section 3 of the app is for a hardware mod: the [OpenOWON Link](link.md),
an ESP32-C3 board you fit in place of the meter's USB board so the meter is
on your Wi-Fi. Skip it if you haven't built one.

**Flash Link** writes the Link's whole firmware over its own USB port: for
a new Link, or one that won't start. Choose the port listed as "(meter,
OpenOWON Link)"; the app writes only to an ESP32-C3, never to the meter, and
the meter keeps running. Close any other program using that port first
(another installer window, a serial monitor). It erases the Link's Wi-Fi
settings, and the app then lists the steps to set Wi-Fi up again: on the
meter, Utility → WI-FI SETUP shows the Link's setup network and a QR code
for your phone.

To update a Link that already works, use its page instead (⚙ → Firmware):
that keeps the Wi-Fi settings.

## Troubleshooting

**The install stopped partway.** Nothing is lost: the bootloader is never
changed and runs every time the meter is switched on. Switch the meter
off, start the same step again, and switch it on when asked. This also
works if the meter shows nothing at all.

**The meter doesn't answer.** Check the port, that the meter is on, and
that its baud rate is 115200 (Utility menu). Close any other program using
the port.

**Linux: permission denied on the port.** Add yourself to the serial
group, then log out and back in:

```sh
sudo usermod -aG dialout $USER     # Debian, Ubuntu, Fedora; on Arch the group is uucp
```

**macOS: the app shows a blank window** (running from source). Your Python
uses Apple's old Tk. Use the release app, or a Python from python.org or
Homebrew (`brew install python-tk`).

## Command line

The installer is also a set of Python scripts in this repository, which is
what the app runs. You need Python 3 and pyserial:

```sh
git clone https://github.com/halucinatedhex/OpenOWON && cd OpenOWON
python3 -m pip install pyserial
```

The port is `/dev/cu.usbserial-XXXX` on macOS, usually `/dev/ttyUSB0` on
Linux, and `COMx` on Windows. The firmware is the release's
`OpenOWON-<version>-xdm1241.bin`, or your own build
(`.pio/build/xdm1241-ui/firmware.bin`).

**The app, from source:**

```sh
python3 scripts/openowon-installer.py
```

**First install** (switch the meter off first, and on when asked):

```sh
scripts/serial-dump.py PORT        # back up your calibration to backups/
scripts/serial-update.py PORT firmware.bin --stock firmware/XDM1041_OS_V4.9.1_20260111.bin
```

**Update** (no power cycle):

```sh
scripts/serial-update.py PORT firmware.bin --stock-gone --reset
```

**Back to stock** (`--reset` when coming from OpenOWON; from a stock meter,
power-cycle when asked):

```sh
scripts/serial-update.py PORT firmware/XDM1041_OS_V4.9.1_20260111.bin --restore --reset
```

Each command checks the image and asks you to type `INSTALL`. Add
`--check` to see what it would do without touching the meter.

## What the installer checks

| | |
| --- | --- |
| Calibration | never written: the installer can only send the application area (bootloader area 5), never area 2 |
| The image | must be built for the application slot (0x08002800) and fit before the data storage; known-wrong images (stock V2.1.2, for the older board) are refused |
| First install over stock | needs a stock image for the way back and a calibration backup |
| Updates | the meter must identify as OpenOWON first |
| Confirmation | nothing is written until you confirm: in the app (and on the Link's page) a button named for what it does; on the command line, typing `INSTALL` |
| Every step | acknowledged by the meter, or the installer stops |

How the bootloader protocol was worked out: [community-research.md](community-research.md).
Why the stock firmware can't be read off the meter:
[readout-protection.md](readout-protection.md).
