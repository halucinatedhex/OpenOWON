#!/usr/bin/env python3
"""Tests for scripts/link-check.py, end to end: its checks against the
bridge serving the real page, driving the real meter firmware built for the
host (tools/meter-pipe.c). The page's protocol (hello on request, a command
round trip, the clock queries) through the same code a Live view runs."""
import datetime
import importlib.util
import subprocess
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent


def load(name, file):
    spec = importlib.util.spec_from_file_location(name, HERE / file)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


lc = load("linkcheck", "link-check.py")
lb = load("linkbridge", "link-bridge.py")


class ClockDiff(unittest.TestCase):
    def test_diff(self):
        now = datetime.datetime(2026, 12, 8, 14, 5, 33)
        self.assertEqual(lc.clock_diff("2026,12,8", "14,5,34", now), 1)
        self.assertEqual(lc.clock_diff("2026,12,8", "13,5,33", now), -3600)

    def test_unset_or_unreadable(self):
        now = datetime.datetime(2026, 12, 8)
        self.assertIsNone(lc.clock_diff("0,0,0", "0,0,0", now))
        self.assertIsNone(lc.clock_diff(None, "1,2,3", now))
        self.assertIsNone(lc.clock_diff("x", "1,2,3", now))
        self.assertIsNone(lc.clock_diff("2026,12", "1,2,3", now))


class Body(unittest.TestCase):
    def test_gzip_as_the_c3_serves_it(self):
        import gzip
        self.assertEqual(lc.body({"Content-Encoding": "gzip"}, gzip.compress(b"<html>")), b"<html>")
        self.assertEqual(lc.body({}, b"<html>"), b"<html>")


class AgainstTheRealFirmware(unittest.TestCase):
    def test_every_check_passes_through_the_bridge(self):
        subprocess.run(["make", "-s", "-C", str(HERE.parent / "tools"), "pipe"], check=True,
                       stdout=subprocess.DEVNULL)
        srv = lb.LiveServer(lb.PipeMeter(str(HERE.parent / "build" / "meter-pipe")))
        url = srv.start()
        try:
            lines = []
            res = lc.run(url.rstrip("/"), out=lines.append)
        finally:
            srv.stop()
        names = [n for n, _, _ in res]
        for n in ("status", "page", "script", "socket", "command", "clock"):
            self.assertIn(n, names, lines)
        self.assertTrue(all(ok for _, ok, _ in res), "\n".join(lines))
        self.assertNotIn("wifilog", names)            # C3-only checks skipped on the bridge


if __name__ == "__main__":
    unittest.main(verbosity=0)
