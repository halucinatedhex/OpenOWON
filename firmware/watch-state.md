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

- **Forum: post #304** (abeyer, about 2026-11-27).
- GitHub PRs: none open on either repo (2026-11-28).
- GitHub issues: none open on either repo (2026-11-28).

## Already handled

| Link | What | Done |
| --- | --- | --- |
| #283 `?action=dlattach;attach=2866418` | `OS--XDM1041_OS_v4.7.0.7z` → V4.7.0 image | in `firmware/` |
| #301 archive.org `xdm-1041-os-v-4.9.1-20260111` | V4.9.1 image | in `firmware/` |
| #301 archive.org `owon-xdm-1000-…-ds-wave-patch-1.17.7.v-20191126` | DS Wave flasher ZIP: no firmware inside | catalogued, not committed |
| #301 github anton-veretenenko default-speed patch | a patch, not stock | catalogued |
| #295 kernel-error.de V4.7.0 (20220913) | no files hosted; OWON package described | catalogued |

## Open for the owner (not answered on the forum yet)

- #300 Aluminio (XDM1241, V4.3.0) can't find the hex files: the public repo
  has **no GitHub release**.
- #302 Aldo22 asks about German: V4.7.0 and V4.9.1 contain "Deutsch".
- #304 abeyer: "complete but not universal?". Our finding: the OS image has
  no model/version, which come from the factory record
  (`docs/firmware-versions.md`).

## Log

- 2026-11-28: initial pass. V4.7.0 + V4.9.1 added and compared
  (`docs/firmware-versions.md`).
