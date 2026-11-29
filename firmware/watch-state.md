# Watch state: EEVblog thread, GitHub, new stock firmware

Read and updated by the scheduled watcher (a cloud agent, every 2 hours).
Newest log entry at the bottom.

## Sources

- EEVblog thread "OWON XDM1041 the unknown multimeter..." (topic 271596),
  25 posts per page:
  `https://www.eevblog.com/forum/testgear/owon-xdm1041-the-unknown-multimeter/<offset>/`
  (offset = 25 × (page − 1); offset 300 is page 13). The owner posts as
  `halucinatedhex`; OpenOWON was announced in #296 (2026-11-21).
- GitHub: `halucinatedhex/OpenOWON` (public, squashed export) and
  `halucinatedhex/OpenOWON-dev` (private, this repo).

## Last seen

- **Forum: post #307** (halucinatedhex, 2026-11-29 13:40: answers #306, languages + V4.9.1 restored from a Mac).
- GitHub PRs: none open on either repo (2026-11-29).
- GitHub issues: none open on either repo (2026-11-29).
- Release v0.1.0 (public, pre-release): .bin 4, .hex 4, SHA256SUMS 3 downloads at 2026-11-29 (third tick). Report download counts when they change.

## Already handled

| Link | What | Done |
| --- | --- | --- |
| #283 `?action=dlattach;attach=2866418` | `OS--XDM1041_OS_v4.7.0.7z` → V4.7.0 image | in `firmware/` |
| #301 archive.org `xdm-1041-os-v-4.9.1-20260111` | V4.9.1 image | in `firmware/` |
| #301 archive.org `owon-xdm-1000-…-ds-wave-patch-1.17.7.v-20191126` | DS Wave flasher ZIP: no firmware inside | catalogued, not committed |
| #301 github anton-veretenenko default-speed patch | a patch, not stock | catalogued |
| #295 kernel-error.de V4.7.0 (20220913) | no files hosted; OWON package described | catalogued |
| #306 `?action=dlattach;topic=271596.0;attach=2994075;image` | screenshot: XDM1241 stock **V4.2.0** system page in Russian and Chinese | languages table in `docs/firmware-versions.md` |

## Open for the owner (not answered on the forum yet)

- #302 Aldo22 asks about German: V4.7.0 and V4.9.1 contain "Deutsch".
- #306 Aldo22 (languages; Linux install of stock V4.9.1): **answered by the owner in #307**.
- Watch for replies to #305: anyone trying the one-liner (it is untested as a
  whole), install problems, XDM1041 reports, and new stock image links.
- #304 abeyer: "complete but not universal?". Our finding: the OS image has
  no model/version, which come from the factory record
  (`docs/firmware-versions.md`).

## Log

- 2026-11-28: initial pass. V4.7.0 + V4.9.1 added and compared
  (`docs/firmware-versions.md`).
- 2026-11-29: release v0.1.0 published on the public repo (bin, hex,
  SHA256SUMS). Stock images made public. Owner posted #305 (answers #300).
- 2026-11-29: no new posts after #305, no PRs/issues; release downloads 0 -> 2 (bin, hex, sums).
- 2026-11-29: no new posts after #305, no PRs/issues; release downloads 2 -> 3 (bin, hex, sums).
- 2026-11-29: #306 Aldo22 (languages; Linux install of stock V4.9.1 with our script). Languages table corrected (V2.1.2 has Chinese). Downloads: bin 4, hex 4, sums 3.
- 2026-11-29: owner had stock V4.9.1 installed on our meter (`--restore --reset`): works; factory record byte-identical (backups/serial-20261129-082957). Docs now say restore is tested; first install recommends `--stock firmware/XDM1041_OS_V4.9.1_20260111.bin`.
- 2026-11-29: owner posted #307 (answers #306). No other posts, no PRs/issues; downloads unchanged.
- 2026-11-29: OpenOWON 0.1.0 reinstalled over stock V4.9.1 (meter off first; a first try with stock running got no area-byte ack, nothing written). Round trip done.
- 2026-11-29: second round trip, testing the installer: stock V4.9.1 silent to `start`; factory record still identical; logged install (area ack after 2.55 s = the erase). OpenOWON 0.1.0 back on the meter.
