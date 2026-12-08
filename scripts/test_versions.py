#!/usr/bin/env python3
"""The version strings agree: the meter's (lib/app/app.h), the Link's
(esp32/src/board.h), the simulator's *IDN? check (scenarios/scpi.sim), and
there are release notes for it (docs/releases/<v>.md). A release with one
of them left behind is easy to make and awkward to fix."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def grab(path, pattern):
    m = re.search(pattern, (ROOT / path).read_text(), re.M)
    return m.group(1) if m else None


class Versions(unittest.TestCase):
    def test_they_agree(self):
        app = grab("lib/app/app.h", r'^#define APP_VERSION "OpenOWON-([^"]+)"')
        link = grab("esp32/src/board.h", r'^#define LINK_FW_VERSION\s+"link-([^"]+)"')
        sim = grab("scenarios/scpi.sim", r"OpenOWON-(\S+)\s*$")
        self.assertIsNotNone(app)
        self.assertEqual(link, app, "esp32/src/board.h LINK_FW_VERSION")
        self.assertEqual(sim, app, "scenarios/scpi.sim")

    def test_a_release_has_notes(self):
        app = grab("lib/app/app.h", r'^#define APP_VERSION "OpenOWON-([^"]+)"')
        if "-rc" in app:
            return
        self.assertTrue((ROOT / "docs" / "releases" / (app + ".md")).exists(), "docs/releases/%s.md" % app)


if __name__ == "__main__":
    unittest.main(verbosity=0)
