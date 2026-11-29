#!/usr/bin/env python3
"""
Tests for scripts/fw-callargs.py against answers established independently:

  - V2.1.2's panel bus (PA0-7, PB1/PB2/PB10 Out_PP 50 MHz): lcd_gpio_init,
    read by hand and confirmed on our meter's panel;
  - the keypad groups (PB5-PB9 against PA14/PA15/PB3/PB4/PC13): the map read
    off our meter (lib/keypad), a different source from the image;
  - the HY3131 bus (PB12/13/15 out, PB14 in): the bit-bang functions;
  - the panel's window commands (indices 0x12/0x13/0x14).

The 4.x images, when present, must give the same map plus PB0 (analog) and
PA12. Skips if capstone or an image is missing.
Run: python3 scripts/test_fw_callargs.py
"""
import contextlib
import importlib.util
import io
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
try:
    import capstone  # noqa: F401
    HAVE_CS = True
except ImportError:
    HAVE_CS = False

if HAVE_CS:
    spec = importlib.util.spec_from_file_location("fca", HERE / "fw-callargs.py")
    fca = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(fca)

IMAGES = {
    "2.1.2": ("firmware/XDM1041_OS_V2.1.2_20210525.bin", "symbols/xdm1041_v2.1.2.sym"),
    "4.7.0": ("firmware/OS--XDM1041_OS_v4.7.0.bin", "symbols/xdm1041_v4.7.0.sym"),
    "4.9.1": ("firmware/XDM1041_OS_V4.9.1_20260111.bin", "symbols/xdm1041_v4.9.1.sym"),
}


def run(*args):
    out = io.StringIO()
    argv = sys.argv
    sys.argv = ["fw-callargs.py", *args]
    try:
        with contextlib.redirect_stdout(out):
            fca.main()
    finally:
        sys.argv = argv
    return out.getvalue()


def pinmap(ver):
    img, sym = IMAGES[ver]
    text = run(str(ROOT / img), str(ROOT / sym), "gpio", "--summary")
    pins = {}
    for line in text.split("summary:")[1].splitlines():
        parts = line.split()
        if len(parts) == 2:
            pins[parts[0]] = set(parts[1].split("/"))
    return text, pins


BASE = {
    **{f"PA{i}": {"OUT_PP"} for i in range(8)},
    "PB1": {"OUT_PP"}, "PB2": {"OUT_PP"}, "PB10": {"OUT_PP"},
    "PB12": {"OUT_PP"}, "PB13": {"OUT_PP"}, "PB14": {"IPU"}, "PB15": {"OUT_PP"},
    "PA9": {"AF_PP"}, "PA10": {"IN_FLOAT"}, "PA11": {"AF_PP"}, "PB11": {"AF_PP"},
    "PA8": {"OUT_PP"}, "PA13": {"OUT_PP"},
    **{p: {"IPU", "OUT_PP"} for p in
       ("PB5", "PB6", "PB7", "PB8", "PB9", "PA14", "PA15", "PB3", "PB4", "PC13")},
}


def have(ver):
    img, sym = IMAGES[ver]
    return HAVE_CS and (ROOT / img).exists() and (ROOT / sym).exists()


class PinMap(unittest.TestCase):
    @unittest.skipUnless(have("2.1.2"), "capstone or v2.1.2 image missing")
    def test_v212_matches_known_map_exactly(self):
        text, pins = pinmap("2.1.2")
        self.assertNotIn("?", text.split("summary:")[0], "a call site went unresolved")
        self.assertEqual(pins, BASE)

    def check_4x(self, ver):
        text, pins = pinmap(ver)
        self.assertNotIn("?", text.split("summary:")[0])
        self.assertEqual(pins, {**BASE, "PB0": {"AIN"}, "PA12": {"IPU"}})

    @unittest.skipUnless(have("4.7.0"), "capstone or v4.7.0 image missing")
    def test_v470(self):
        self.check_4x("4.7.0")

    @unittest.skipUnless(have("4.9.1"), "capstone or v4.9.1 image missing")
    def test_v491(self):
        self.check_4x("4.9.1")


class Panel(unittest.TestCase):
    @unittest.skipUnless(have("2.1.2"), "capstone or v2.1.2 image missing")
    def test_window_commands(self):
        img, sym = IMAGES["2.1.2"]
        cmds = [l.split()[2] for l in run(str(ROOT / img), str(ROOT / sym), "lcd").splitlines()
                if "lcd_cmd" in l]
        self.assertEqual(cmds, ["0x12", "0x13", "0x14"])


if __name__ == "__main__":
    if not HAVE_CS:
        print("test_fw_callargs: capstone not installed, skipped (pip install capstone)")
    unittest.main()
