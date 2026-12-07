#!/usr/bin/env python3
"""Bundle the OpenOWON Link page for the ESP32: every file under the web
directory (tests excluded), gzipped, into one blob the firmware embeds
(esp32/src/web.c reads it):

    "OOWB" u32 count, then per file
    [u16 path length][path][u16 type length][content type][u32 length][gzip bytes]

    scripts/web-bundle.py esp32/web esp32/data/web.bin
"""
import gzip
import struct
import sys
from pathlib import Path

TYPES = {".html": "text/html; charset=utf-8", ".css": "text/css", ".js": "application/javascript",
         ".svg": "image/svg+xml", ".png": "image/png", ".ico": "image/x-icon", ".json": "application/json"}


def bundle(root, out):
    root = Path(root)
    files = sorted(p for p in root.rglob("*") if p.is_file() and "test" not in p.relative_to(root).parts
                   and p.suffix in TYPES)
    blob = bytearray(b"OOWB" + struct.pack("<I", len(files)))
    for p in files:
        path = ("/" + p.relative_to(root).as_posix()).encode()
        typ = TYPES[p.suffix].encode()
        data = gzip.compress(p.read_bytes(), compresslevel=9, mtime=0)
        blob += struct.pack("<H", len(path)) + path + struct.pack("<H", len(typ)) + typ
        blob += struct.pack("<I", len(data)) + data
    Path(out).parent.mkdir(parents=True, exist_ok=True)
    Path(out).write_bytes(bytes(blob))
    return files, len(blob)


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    files, size = bundle(sys.argv[1], sys.argv[2])
    print(f"{sys.argv[2]}: {len(files)} files, {size:,} bytes")
