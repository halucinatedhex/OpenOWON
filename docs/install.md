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
5. Press **Install** and type `INSTALL`.
6. When the app says **Switch the meter OFF, then ON again**, do it. The
   bootloader only listens briefly after power-on.

Installing takes about 20 seconds, then OpenOWON starts.

### Updating

Your meter is running OpenOWON. Press **Install** and type `INSTALL`. The
app restarts the meter into the bootloader itself; you don't need to
switch it off.

### Going back to stock

Choose the stock image as above, then press **Restore stock**.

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
| Confirmation | nothing is written until you type `INSTALL` |
| Every step | acknowledged by the meter, or the installer stops |

How the bootloader protocol was worked out: [community-research.md](community-research.md).
Why the stock firmware can't be read off the meter:
[readout-protection.md](readout-protection.md).
