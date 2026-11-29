# Stock firmware images

OWON's application images ("OS" files) for the XDM1041 / XDM1241, as
published by OWON or by other owners. They are OWON's code, redistributed
here as other owners already do, so that anyone can analyse them or go back
to stock. Each is un-ignored by name in `.gitignore`.

**Flashing any of these is at your own risk.** Read
[`docs/firmware-versions.md`](../docs/firmware-versions.md) and
[`docs/install.md`](../docs/install.md) first. Never send area 2
(calibration).

To install one (macOS, Linux or Windows, no OWON software):
`scripts/serial-update.py PORT firmware/XDM1041_OS_V4.9.1_20260111.bin --restore`
([Installing OWON's firmware](../docs/install.md#installing-owons-firmware-stock-v491)).
V4.9.1 was installed this way on our XDM1241 (`dig_v1.7`) on 2026-11-29 and
works, calibration untouched.

What each image tells us about the hardware it was built for:
[`docs/firmware-versions.md`](../docs/firmware-versions.md).

## In hand

| Version | File | Bytes | SHA-256 | Source | Status |
| --- | --- | --- | --- | --- | --- |
| **V2.1.2** (20210525) | `XDM1041_OS_V2.1.2_20210525.bin` | 119,092 | `16e2706a0f3160d5efd742969f1defe2131c2886c779f17a996111568da67224` | OWON, via [TheHWcave/OWON-XDM1041](https://github.com/TheHWcave/OWON-XDM1041) (OWON's updater, split into chunks) | analysed in depth (`firmware-analysis.md`); `make setup` needs it |
| **V4.7.0** | `OS--XDM1041_OS_v4.7.0.bin` | 150,804 | `37600a5800b4b14301e118c1281a01745147b1294f109f4a0ee6a47f7e7590b9` | EEVblog [#283](https://www.eevblog.com/forum/testgear/owon-xdm1041-the-unknown-multimeter/275/), user Muck, 2026-07-29: `OS--XDM1041_OS_v4.7.0.7z` (76,344 B, one file inside), "got it from a colleague, doesn't work well for me" | triaged, pin map, symbols ported; **installed and working on our XDM1241 (`dig_v1.7`), 2026-11-29** |
| **V4.9.1** (20260111) | `XDM1041_OS_V4.9.1_20260111.bin` | 165,504 | `735492f5b90ac7dee63bcb255e43d63a289aefd17c0b885c4a57bb715576f08b` | [archive.org/details/xdm-1041-os-v-4.9.1-20260111](https://archive.org/details/xdm-1041-os-v-4.9.1-20260111), uploaded 2026-11-27, linked in EEVblog #301 (avrnoob): "complete firmware for XDM1041 and XDM1241"; MD5 `13de72b9c51480f42cd4d0a915edfc4a` matches the item's listing | triaged, pin map, symbols ported; **installed and working on our XDM1241 (`dig_v1.7`), 2026-11-29** |

None of these carries its own version number or date: the version a meter
shows comes from its factory record (`settings-storage.md`). The filename and
the poster's word are the only provenance. The V4.7.0 file has the `OS--`
prefix of OWON's own V4.7.0 package (below), but that package publishes only
a ZIP checksum, so the two cannot be matched.

Ported symbols for each 4.x image are in `symbols/xdm1041_v4.*.sym`
(`scripts/port-symbols.py`).

## Known, not in hand

| Version | Where | Notes |
| --- | --- | --- |
| 1.2.0, 1.3.0 | first boards (2021) | never published |
| 3.0.1, 3.1.0, 3.3.1 (XDM1241), 3.6.0 | OWON support only | `community-research.md` |
| 4.0.0 – 4.5.0, 4.2.1 | OWON support only | 4.3.0 was on our meter until our first install; it did not survive (backlog B7e) |
| V4.7.0 (20220913) | [kernel-error.de](https://www.kernel-error.de/2026/01/08/owon-xdm1041-firmware-v4-7-0-20220913-update-dateien-und-vorgehen/): OWON's per-meter package `XDM10412212508.zip` (MD5 `509766ba23eb008f32f60a82cddca08b`): `OS--XDM1041_OS_V4.7.0_20220913.bin` + `TX-2212508.bin` + DS Wave | the author was asked by OWON not to share the files. `TX-<serial>.bin` is very probably that meter's factory record: **never flash someone else's** |

## Not firmware

| What | Where | Notes |
| --- | --- | --- |
| DS Wave Patch 1.17.7 (20191126), OWON's Windows flasher | [archive.org](https://archive.org/details/owon-xdm-1000-xdm-10141-xdm-1241-firmware-flasher-ds-wave-patch-1.17.7.v-20191126), linked in #301 | 75 MB ZIP (MD5 `3149c0e9…d824a`, checked): the installer `.exe`, libusb drivers and a PDF guide. **No firmware inside.** Not committed |
| Default-speed patch | [anton-veretenenko/owon-xdm1000-xdm1041-xdm1241-default-speed-firmware-patch](https://github.com/anton-veretenenko/owon-xdm1000-xdm1041-xdm1241-default-speed-firmware-patch), linked in #301 | patches a stock image |

## Adding an image

1. Download into an empty scratch directory. Check any published checksum.
2. `python3 -I scripts/fw-triage.py <img>`: the load address must be
   CONFIRMED at 0x08002800.
3. Copy it here **under its original name**, add a `!firmware/<name>` line to
   `.gitignore` and a row above (version, bytes, SHA-256, source URL, poster,
   date, the poster's exact words on model and hardware).
4. `scripts/port-symbols.py --new-base 0x08002800 -o symbols/xdm1041_v<ver>.sym <img>`
5. `scripts/fw-callargs.py <img> symbols/xdm1041_v<ver>.sym gpio --summary`,
   and add what differs to `docs/firmware-versions.md`.

## Setup

`make setup` checks the V2.1.2 image's SHA-256 and generates
`lib/ui/stock_fonts.h` from it. Without that image, the tests that read it are
skipped and the UI does not build.
