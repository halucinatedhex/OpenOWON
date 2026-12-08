#!/usr/bin/env python3
"""Tests for scripts/link-txsweep.py: reading a trial's results out of the
Link's Wi-Fi log (/api/wifilog)."""
import importlib.util
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("txsweep", HERE / "link-txsweep.py")
sw = importlib.util.module_from_spec(spec)
spec.loader.exec_module(sw)

# Two joins at 13 dBm (txq 52): one connects after 3.1 s, one fails with
# reason 34 (missed ACKs); then the trial ends and the saved level rejoins.
LOG = {"now": 90000, "events": [
    {"t": 1000, "ev": "C", "why": 0, "rssi": -40, "txq": 20},     # before the trial: ignored
    {"t": 50000, "ev": "L", "why": 2, "rssi": 0, "txq": 20},
    {"t": 51000, "ev": "T", "why": 0, "rssi": -41, "txq": 52},
    {"t": 51000, "ev": "D", "why": 8, "rssi": 0, "txq": 52},       # our own leave: not a failure
    {"t": 54100, "ev": "C", "why": 0, "rssi": -39, "txq": 52},
    {"t": 55000, "ev": "T", "why": 0, "rssi": -40, "txq": 52},
    {"t": 61000, "ev": "D", "why": 34, "rssi": -76, "txq": 52},
    {"t": 62000, "ev": "E", "why": 0, "rssi": 0, "txq": 20},
    {"t": 63000, "ev": "T", "why": 0, "rssi": -40, "txq": 20},     # after: ignored
    {"t": 65000, "ev": "C", "why": 0, "rssi": -40, "txq": 20},
]}


class Summarise(unittest.TestCase):
    def test_a_trial(self):
        r = sw.summarise(LOG, 40000)
        self.assertEqual(r["dBm"], 13.0)
        self.assertEqual(r["joined"], "1/2")
        self.assertEqual(r["reasons"], "34")
        self.assertAlmostEqual(r["join_s"], 3.1)
        self.assertEqual(r["rssi"], -39)
        self.assertTrue(r["done"])

    def test_a_join_with_no_answer(self):
        log = {"now": 0, "events": [
            {"t": 10, "ev": "L", "why": 1, "rssi": 0, "txq": 20},
            {"t": 20, "ev": "T", "why": 0, "rssi": -50, "txq": 78},
            {"t": 20030, "ev": "O", "why": 0, "rssi": 0, "txq": 78},
            {"t": 20040, "ev": "E", "why": 0, "rssi": 0, "txq": 20}]}
        r = sw.summarise(log, 0)
        self.assertEqual(r["joined"], "0/1")
        self.assertEqual(r["reasons"], "no answer")
        self.assertIsNone(r["join_s"])

    def test_unfinished_or_missing(self):
        self.assertFalse(sw.summarise({"now": 0, "events": LOG["events"][:5]}, 40000)["done"])
        self.assertIsNone(sw.summarise({"now": 0, "events": []}, 0))

    def test_a_restart_during_the_trial(self):
        log = {"now": 9000, "events": [{"t": 40, "ev": "B", "why": 9, "rssi": 0, "txq": 20},
                                       {"t": 3600, "ev": "T", "why": 0, "rssi": -40, "txq": 20}]}
        self.assertEqual(sw.rebooted(log, 50000), 9)          # the C3's clock went back: it restarted (9 brown-out)
        self.assertIsNone(sw.rebooted(LOG, 40000))
        self.assertEqual(sw.rebooted({"now": 100, "events": []}, 5000), -1)   # restarted, reason not logged

    def test_joins_per_level_fit_the_log(self):
        self.assertLessEqual(sw.MAX_N * 3 + 2, 48)

    def test_a_row(self):
        row = sw.row(sw.summarise(LOG, 40000))
        self.assertIn("13.0", row)
        self.assertIn("1/2", row)


if __name__ == "__main__":
    unittest.main(verbosity=0)
