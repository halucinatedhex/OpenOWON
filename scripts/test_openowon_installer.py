#!/usr/bin/env python3
"""Tests for the installer app's core (scripts/openowon-installer.py, issue #3)
against the simulated meters and bootloader of test_serial_update.py."""
import hashlib
import importlib.util
import struct
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent


def load(name, file):
    spec = importlib.util.spec_from_file_location(name, HERE / file)
    m = importlib.util.module_from_spec(spec)
    sys.modules[name] = m
    spec.loader.exec_module(m)
    return m


tsu = load("tsu", "test_serial_update.py")
su = tsu.su
sd = load("sd", "serial-dump.py")
sys.modules["serial_update"], sys.modules["serial_dump"] = su, sd    # one copy of each
oi = load("oi", "openowon-installer.py")

Clock, SimBootloader, image = tsu.Clock, tsu.SimBootloader, tsu.image
STOCK = HERE.parent / "firmware" / "XDM1041_OS_V4.9.1_20260111.bin"


def factory_frame():
    """INT:TXT's reply: header, 20 identity bytes, the record padded to 2 KB,
    every owned coefficient 1.000000 (plausible)."""
    rec = bytearray(b"\xff" * sd.PAYLOAD)
    for f in range(11):
        for r in range(10):
            struct.pack_into("<i", rec, sd.COEF + (f * 10 + r) * 4, 1000000)
            struct.pack_into("<i", rec, sd.ZERO + (f * 10 + r) * 4, 0)
    return sd.HEADER + b"XDM1241 ".ljust(sd.ID_LEN, b"\0") + bytes(rec)


class StockMeter:
    """Stock firmware: answers *IDN? and INT:TXT, says nothing to `start`;
    switched off and on at `cycles_at`, the bootloader answers instead."""
    def __init__(self, clock, cycles_at=float("inf")):
        self.clock, self.sent, self.out = clock, [], b""
        self.boot = SimBootloader(clock, wakes_at=cycles_at)

    def write(self, b):
        b = bytes(b)
        if self.clock.now() >= self.boot.wakes_at:
            return self.boot.write(b)
        self.sent.append(b)
        if b.strip() == b"*IDN?":
            self.out += b"OWON,XDM1241,2400000,V4.3.0\r\n"
        elif b.strip() == b"INT:TXT":
            self.out += factory_frame()

    def read(self, n):
        if self.out:
            chunk, self.out = self.out[:n], self.out[n:]
            return chunk
        return self.boot.read(n)


class OurMeter(tsu.OurFirmwareThenBootloader):
    """OpenOWON: *IDN?, DIAG:RESET into the bootloader, CAL:FACT:LIST?."""
    def write(self, b):
        if bytes(b).strip() == b"CAL:FACT:LIST?" and self.boot.wakes_at == float("inf"):
            self.sent.append(bytes(b))
            self.out += b"DCV 50 mV,1.000000,0,OK;DCV 500 mV,1.000000,0,OK\r\n"
            return
        return super().write(b)


class LinkMeter(OurMeter):
    """OpenOWON with link mode (0.2.0 on): answers SYST:LINK:MARK? <n>."""
    def write(self, b):
        line = bytes(b).strip()
        if line.startswith(b"SYST:LINK:MARK?") and self.boot.wakes_at == float("inf"):
            self.sent.append(bytes(b))
            self.out += b"MARK " + line.split()[-1] + b"\r\n"
            return
        return super().write(b)


class StreamingMeter(LinkMeter):
    """Left in link mode (the app killed while starting the live view): it
    streams records, with commas and negative readings, around its replies."""
    REC = b"\x1eR,41,VOLT,0,10,-1.2345000E-03\r\n\x1eD,-1.234,mV DC,AUTO 50 mV,\r\n"

    def write(self, b):
        self.out += self.REC
        super().write(b)
        self.out += self.REC

    def read(self, n):
        if not self.out:
            self.out += self.REC
        return super().read(n)


class Silent:
    def __init__(self):
        self.sent = []

    def write(self, b):
        self.sent.append(bytes(b))

    def read(self, n):
        return b""


def installer(port, clock, said=None, progress=None):
    said = said if said is not None else []
    return oi.Installer(port, clock=clock.now, sleep=clock.sleep, say=said.append,
                        progress=progress)


class Identify(unittest.TestCase):
    def test_openowon(self):
        c = Clock()
        self.assertEqual(installer(OurMeter(c), c).identify()[0], "openowon")

    def test_stock(self):
        c = Clock()
        kind, idn = installer(StockMeter(c), c).identify()
        self.assertEqual(kind, "stock")
        self.assertIn("XDM1241", idn)

    def test_nothing(self):
        c = Clock()
        self.assertEqual(installer(Silent(), c).identify()[0], "none")


class Backup(unittest.TestCase):
    def test_stock_meter_saves_the_factory_record(self):
        c = Clock()
        with tempfile.TemporaryDirectory() as d:
            out = installer(StockMeter(c), c).backup(Path(d))
            self.assertEqual((out / "factory.bin").stat().st_size, sd.RECORD)
            self.assertIn("implausible coef slots: 0", (out / "report.txt").read_text())
            self.assertEqual(oi.find_backup(Path(d)), out)

    def test_stock_meter_gets_only_the_read_only_commands(self):
        c = Clock()
        m = StockMeter(c)
        with tempfile.TemporaryDirectory() as d:
            installer(m, c).backup(Path(d))
        self.assertTrue(set(s.strip() for s in m.sent) <= {b"*IDN?", b"INT:TXT"}, m.sent)

    def test_openowon_saves_the_calibration_list(self):
        c = Clock()
        with tempfile.TemporaryDirectory() as d:
            out = installer(OurMeter(c), c).backup(Path(d))
            self.assertIn("DCV 50 mV", (out / "calibration.txt").read_text())
            self.assertEqual(oi.find_backup(Path(d)), out)

    def test_no_meter_is_an_error(self):
        c = Clock()
        with tempfile.TemporaryDirectory() as d, self.assertRaises(su.UpdateError):
            installer(Silent(), c).backup(Path(d))


class Install(unittest.TestCase):
    def test_update_over_openowon_needs_no_power_cycle(self):
        c = Clock()
        m, steps = OurMeter(c), []
        installer(m, c, progress=lambda i, n: steps.append((i, n))).install(image())
        self.assertTrue(m.boot.exited)
        self.assertEqual(m.boot.area, su.AREA_APP)
        n = len(su.packs_of(image()))
        self.assertEqual(steps[-1], (n, n))

    def test_first_install_from_stock_needs_a_way_back(self):
        c = Clock()
        m = StockMeter(c, cycles_at=5.0)
        with tempfile.TemporaryDirectory() as d:
            cal = installer(StockMeter(c), c).backup(Path(d))
            with self.assertRaisesRegex(su.UpdateError, "way back"):
                installer(m, c).install(image(), calibration=cal)
        self.assertFalse(m.boot.exited)
        self.assertEqual(m.boot.starts_seen, 0)

    def test_first_install_from_stock_needs_the_calibration_saved(self):
        c = Clock()
        m = StockMeter(c, cycles_at=5.0)
        with self.assertRaisesRegex(su.UpdateError, "calibration"):
            installer(m, c).install(image(), way_back=image(size=150000))
        self.assertFalse(m.boot.exited)

    def test_first_install_from_stock_asks_for_a_power_cycle(self):
        c = Clock()
        m, said = StockMeter(c, cycles_at=5.0), []
        with tempfile.TemporaryDirectory() as d:
            cal = installer(StockMeter(c), c).backup(Path(d))
            installer(m, c, said).install(image(), way_back=image(size=150000), calibration=cal)
        self.assertTrue(m.boot.exited)
        self.assertTrue(any("OFF" in s and "ON" in s for s in said), said)
        self.assertNotIn(b"DIAG:RESET\r\n", m.sent)        # nothing but *IDN? to stock

    def test_way_back_must_be_a_stock_image_for_this_meter(self):
        c = Clock()
        m = StockMeter(c, cycles_at=5.0)
        with tempfile.TemporaryDirectory() as d:
            cal = installer(StockMeter(c), c).backup(Path(d))
            with self.assertRaises(su.UpdateError):
                installer(m, c).install(image(), way_back=b"not firmware" * 10, calibration=cal)
        self.assertFalse(m.boot.exited)

    def test_openowon_image_must_end_before_our_log(self):
        c = Clock()
        m = OurMeter(c)
        with self.assertRaises(su.UpdateError):
            installer(m, c).install(image(size=su.OUR_LIMIT - su.APP_BASE + 1))
        self.assertEqual(m.sent, [])                       # refused before talking

    def test_restore_stock_from_openowon(self):
        c = Clock()
        m = OurMeter(c)
        installer(m, c).install(image(size=170000), restore=True)
        self.assertTrue(m.boot.exited)

    def test_restore_stock_from_a_silent_meter_needs_nothing_else(self):
        """A meter left without an application (an install that stopped):
        the bootloader still answers at power-on."""
        c = Clock()
        b = SimBootloader(c, wakes_at=5.0)
        installer(b, c).install(image(size=170000), restore=True)
        self.assertTrue(b.exited)

    def test_v2_is_refused_as_a_restore(self):
        c = Clock()
        v2 = HERE.parent / "firmware" / "XDM1041_OS_V2.1.2_20210525.bin"
        if not v2.exists():
            self.skipTest("V2.1.2 image not present")
        with self.assertRaises(su.UpdateError):
            installer(OurMeter(c), c).install(v2.read_bytes(), restore=True)

    def test_never_area_2(self):
        c = Clock()
        m = OurMeter(c)
        installer(m, c).install(image())
        self.assertNotEqual(m.boot.area, 0x02)


class Images(unittest.TestCase):
    def test_sha256sums_beside_a_file_is_checked(self):
        with tempfile.TemporaryDirectory() as d:
            f = Path(d) / "OpenOWON-9.9.9-xdm1241.bin"
            f.write_bytes(image())
            good = hashlib.sha256(image()).hexdigest()
            (Path(d) / "SHA256SUMS").write_text(f"{good}  {f.name}\n")
            self.assertEqual(oi.load_image(f), image())
            (Path(d) / "SHA256SUMS").write_text(f"{'0' * 64}  {f.name}\n")
            with self.assertRaisesRegex(su.UpdateError, "SHA256SUMS"):
                oi.load_image(f)

    def test_stock_v491_is_recognised(self):
        if not STOCK.exists():
            self.skipTest("stock image not present")
        self.assertIn("V4.9.1", oi.check_stock(STOCK.read_bytes()))

    def test_another_stock_image_is_accepted_but_named_unknown(self):
        """As serial-update.py --restore: any image that passes the checks
        (an owner may have OWON's own file), said plainly not to be V4.9.1."""
        self.assertIn("not the V4.9.1", oi.check_stock(image(size=170000)))

    def test_not_firmware_is_no_stock_image(self):
        with self.assertRaises(su.UpdateError):
            oi.check_stock(b"not firmware" * 10)

    def test_v2_is_no_stock_image_for_this_meter(self):
        v2 = HERE.parent / "firmware" / "XDM1041_OS_V2.1.2_20210525.bin"
        if not v2.exists():
            self.skipTest("V2.1.2 image not present")
        with self.assertRaises(su.UpdateError):
            oi.check_stock(v2.read_bytes())

    def test_nothing_stock_is_bundled(self):
        """The app ships no OWON image: the stock file is the user's to choose."""
        self.assertFalse(hasattr(oi, "stock_image"))
        wf = (HERE.parent / ".github" / "workflows" / "installer.yml").read_text()
        self.assertNotIn("firmware/", wf)


class Toolkit(unittest.TestCase):
    """Apple's own Tk 8.5 (the Python in Xcode's tools) draws a blank window
    on current macOS: say so instead of showing one."""
    def test_apple_tk_85_is_refused_on_macos(self):
        why = oi.tk_problem("darwin", 8.5)
        self.assertIn("8.6", why)
        self.assertIn("python-tk", why)

    def test_newer_tk_and_other_systems_are_fine(self):
        self.assertIsNone(oi.tk_problem("darwin", 8.6))
        self.assertIsNone(oi.tk_problem("darwin", 9.0))
        self.assertIsNone(oi.tk_problem("linux", 8.5))


class PortList(unittest.TestCase):
    """Refresh keeps the chosen port while it is there, and moves off one
    that was unplugged."""
    P = [("/dev/a", "a"), ("/dev/b", "b")]

    def test_keeps_the_current_port(self):
        self.assertEqual(oi.choose_port(self.P, "/dev/b"), 1)

    def test_an_unplugged_port_moves_to_the_first(self):
        self.assertEqual(oi.choose_port(self.P, "/dev/gone"), 0)

    def test_nothing_plugged_in(self):
        self.assertEqual(oi.choose_port([], "/dev/a"), -1)
        self.assertEqual(oi.choose_port([], None), -1)


def tk_root():
    """A Tk root to test dialogs on, or None (no display, or a Tk the app
    refuses: Apple's 8.5)."""
    try:
        import tkinter as tk
        if oi.tk_problem(sys.platform, tk.TkVersion):
            return None
        r = tk.Tk()
        r.withdraw()
        return r
    except Exception:                                   # noqa: BLE001
        return None


class Dialogs(unittest.TestCase):
    """The INSTALL prompt, driven as a person would: type, press OK."""
    def setUp(self):
        self.root = tk_root()
        if self.root is None:
            self.skipTest("no usable Tk here")

    def tearDown(self):
        self.root.destroy()

    def answer(self, press, key=None):
        def act():
            import tkinter as tk
            tops = [w for w in self.root.winfo_children() if isinstance(w, tk.Toplevel)]
            self.assertEqual(len(tops), 1, "the prompt did not open")
            d = tops[0]
            self.assertTrue(d.winfo_viewable(), "the prompt is not visible")
            self.assertEqual(d.go.cget("text"), "Install")       # the action, by name
            if key:
                d.event_generate(key)
                self.root.after(100, lambda: d.winfo_exists() and d.cancel.invoke())
            else:
                (d.go if press == "go" else d.cancel).invoke()
        self.root.after(300, act)
        return oi.ask_confirm(self.root, "Install OpenOWON 0.2.0?", "Install")

    def test_the_named_button_confirms(self):
        self.assertTrue(self.answer("go"))

    def test_cancel_does_not(self):
        self.assertFalse(self.answer("cancel"))

    def test_return_alone_does_not(self):        # erasing the meter takes a click, not a stray Enter
        self.assertFalse(self.answer(None, key="<Return>"))

    def test_nothing_to_type(self):
        self.assertFalse(hasattr(oi, "ask_phrase"))


class Display(unittest.TestCase):
    """What the window shows: no serial number, no user name (screenshots
    of it get shared)."""
    def test_openowon_shown_without_the_serial(self):
        d = oi.describe_meter("openowon", "OWON,XDM1241,2412345,OpenOWON-0.1.1")
        self.assertEqual(d, "OpenOWON 0.1.1 · XDM1241")
        self.assertNotIn("2412345", d)

    def test_stock_shown_without_the_serial(self):
        d = oi.describe_meter("stock", "OWON,XDM1041,2412345,V4.3.0")
        self.assertEqual(d, "stock firmware V4.3.0 · XDM1041")

    def test_odd_replies_and_silence(self):
        self.assertEqual(oi.describe_meter("none", ""), "no answer")
        self.assertEqual(oi.describe_meter("stock", "something"), "stock firmware")

    def test_home_is_shortened(self):
        home = Path("/Users/someone")
        self.assertEqual(oi.short_path(home / "Documents" / "OpenOWON backups", home),
                         str(Path("~/Documents/OpenOWON backups")))
        self.assertEqual(oi.short_path(Path("/Volumes/x/y"), home), str(Path("/Volumes/x/y")))

    def test_the_install_log_names_no_serial(self):
        c, said = Clock(), []
        m = OurMeter(c, idn=b"OWON,XDM1241,2412345,OpenOWON-0.1.1\r\n")
        installer(m, c, said).install(image())
        self.assertFalse(any("2412345" in s for s in said), said)

    def test_the_backup_log_names_no_home(self):
        c, said = Clock(), []
        with tempfile.TemporaryDirectory() as d:
            oi.HOME = Path(d)
            try:
                installer(OurMeter(c), c, said).backup(Path(d) / "backups")
            finally:
                oi.HOME = Path.home()
        self.assertFalse(any(str(Path(d)) in s for s in said), said)


class PortLabels(unittest.TestCase):
    """The meter's port: the Link's C3 (Espressif) where it replaced the USB
    board, else the stock CH340; listed first, and said so."""
    def test_the_link_comes_first_and_is_named(self):
        ports = [oi.port_entry(0x1234, "/dev/x", "Other"),
                 oi.port_entry(0x1A86, "/dev/b", "USB Serial"),
                 oi.port_entry(0x303A, "/dev/a", "USB JTAG/serial debug unit")]
        ports.sort()
        self.assertEqual([p[1] for p in ports], ["/dev/a", "/dev/b", "/dev/x"])
        self.assertIn("OpenOWON Link", ports[0][2])
        self.assertIn("meter?", ports[1][2])
        self.assertNotIn("meter", ports[2][2])


class LinkReady(unittest.TestCase):
    """The Live view needs link mode in the meter's firmware: one harmless
    query decides, and the answer says what to do."""
    def test_link_firmware_is_ready(self):
        c = Clock()
        ok, why = installer(LinkMeter(c), c).link_ready()
        self.assertTrue(ok, why)

    def test_older_openowon_needs_an_update(self):
        c = Clock()
        ok, why = installer(OurMeter(c), c).link_ready()
        self.assertFalse(ok)
        self.assertIn("0.2.0", why)

    def test_stock_needs_openowon(self):
        c = Clock()
        m = StockMeter(c)
        ok, why = installer(m, c).link_ready()
        self.assertFalse(ok)
        self.assertIn("OpenOWON", why)
        self.assertEqual([x.strip() for x in m.sent], [b"*IDN?"])    # nothing else to stock

    def test_no_meter(self):
        c = Clock()
        ok, why = installer(Silent(), c).link_ready()
        self.assertFalse(ok)
        self.assertIn("didn't answer", why)


class LiveViewOnALink(unittest.TestCase):
    """Through a Link's USB the C3 keeps the meter's readings for its own
    page, so the Live view sends the owner to that page instead. The C3's
    USB serial number is its MAC; the page's default name ends in its last
    two bytes (ws_default_name)."""
    def test_address_from_the_c3s_serial_number(self):
        self.assertEqual(oi.link_page_url("EC:D6:1B:B7:86:E0"), "http://openowon-86e0.local/")

    def test_no_address_without_a_mac(self):
        self.assertIsNone(oi.link_page_url(None))
        self.assertIsNone(oi.link_page_url("not a mac"))

    def test_text_names_the_page_and_where_the_meter_shows_it(self):
        t = oi.live_on_link_text("http://openowon-86e0.local/")
        self.assertIn("http://openowon-86e0.local/", t)
        self.assertIn("WI-FI SETUP", t)

    def test_text_without_an_address(self):
        t = oi.live_on_link_text(None)
        self.assertIn("WI-FI SETUP", t)
        self.assertNotIn("None", t)


class LiveViewFiles(unittest.TestCase):
    """The Live view's page and bridge are found (from a clone here; the
    packaged app has them under web/ and scripts/)."""
    def test_page_and_bridge(self):
        self.assertTrue((oi.web_dir() / "index.html").is_file())
        lb = oi.bridge_module()
        self.assertTrue(hasattr(lb, "LiveServer") and hasattr(lb, "SerialMeter"))

    def test_make_live_serves_the_page(self):
        lb = oi.bridge_module()
        m = lb.SimMeter()
        m.close = lambda: None
        srv = oi.make_live(None, meter=m)
        try:
            url = srv.start()
            import urllib.request
            self.assertIn(b"OpenOWON Link", urllib.request.urlopen(url, timeout=5).read())
        finally:
            srv.stop()


class StillStreaming(unittest.TestCase):
    """A meter still streaming link records is still recognised."""
    def test_identify_skips_records(self):
        c = Clock()
        kind, idn = installer(StreamingMeter(c), c).identify()
        self.assertEqual(kind, "openowon")
        self.assertIn("OpenOWON", idn)

    def test_link_ready_skips_records(self):
        c = Clock()
        ok, why = installer(StreamingMeter(c), c).link_ready()
        self.assertTrue(ok, why)


class FlashLink(unittest.TestCase):
    """Flash Link writes the OpenOWON Link image to an ESP32-C3 over its own
    USB, and never to anything else."""
    def setUp(self):
        import tempfile
        self.tmp = tempfile.TemporaryDirectory()
        self.img = Path(self.tmp.name) / "OpenOWON-Link-0.2.0-c3-full.bin"
        self.img.write_bytes(b"\xe9" + bytes(4095))
        self.calls, self.said = [], []

    def tearDown(self):
        self.tmp.cleanup()

    def run_ok(self, argv):
        self.calls.append(list(argv))

    def test_refuses_non_espressif(self):
        for vid in (0x1A86, None, 0x0403):                 # CH340 (the meter's board), unknown, FTDI
            with self.assertRaises(oi.UpdateError) as e:
                oi.flash_link("/dev/x", vid, self.img, self.said.append, run=self.run_ok)
            self.assertIn("ESP32-C3", str(e.exception))
        self.assertEqual(self.calls, [])

    def test_args(self):
        oi.flash_link("/dev/cu.usbmodem3101", 0x303A, self.img, self.said.append, run=self.run_ok)
        self.assertEqual(self.calls, [["--chip", "esp32c3", "--port", "/dev/cu.usbmodem3101",
                                       "--baud", "460800", "write-flash", "0x0", str(self.img)]])

    def test_says_wifi_settings_are_erased(self):
        oi.flash_link("/dev/x", 0x303A, self.img, self.said.append, run=self.run_ok)
        self.assertIn("Wi-Fi settings are erased", " ".join(self.said))

    def test_says_how_to_set_up_wifi_again(self):     # the owner was left guessing (2026-12-06)
        oi.flash_link("/dev/x", 0x303A, self.img, self.said.append, run=self.run_ok)
        said = " ".join(self.said)
        self.assertIn("Utility → WI-FI SETUP", said)
        self.assertIn("OpenOWON-Setup-", said)

    def test_esptool_error(self):
        def boom(argv):
            raise RuntimeError("Failed to connect to ESP32-C3")
        with self.assertRaises(oi.UpdateError) as e:
            oi.flash_link("/dev/x", 0x303A, self.img, self.said.append, run=boom)
        self.assertIn("Failed to connect", str(e.exception))

    def test_esptool_exit(self):
        def bye(argv):
            raise SystemExit(2)
        with self.assertRaises(oi.UpdateError):
            oi.flash_link("/dev/x", 0x303A, self.img, self.said.append, run=bye)

    def test_not_an_esp_image(self):
        self.img.write_bytes(b"\x00" * 4096)
        with self.assertRaises(oi.UpdateError):
            oi.flash_link("/dev/x", 0x303A, self.img, self.said.append, run=self.run_ok)
        self.assertEqual(self.calls, [])

    def test_bundled_link(self):
        self.assertEqual(oi.bundled_link(self.tmp.name), self.img)
        self.assertIsNone(oi.bundled_link(Path(self.tmp.name) / "nowhere"))


class PortErrors(unittest.TestCase):
    def test_linux_permission_says_dialout(self):
        hint = oi.port_error_hint(PermissionError(13, "Permission denied"), "/dev/ttyUSB0", "linux")
        self.assertIn("dialout", hint)
        self.assertIn("/dev/ttyUSB0", hint)

    def test_busy_port_on_windows(self):
        hint = oi.port_error_hint(OSError("could not open port 'COM3': PermissionError(13, 'Access is denied.')"),
                                  "COM3", "win32")
        self.assertIn("another program", hint)

    def test_other_errors_pass_through(self):
        self.assertIn("no such", oi.port_error_hint(OSError("no such file"), "/dev/x", "darwin"))

    def test_bundled_openowon_image_is_found(self):
        with tempfile.TemporaryDirectory() as d:
            self.assertIsNone(oi.bundled_openowon(Path(d)))
            (Path(d) / "OpenOWON-0.1.2-xdm1241.bin").write_bytes(image())
            self.assertEqual(oi.bundled_openowon(Path(d)).name, "OpenOWON-0.1.2-xdm1241.bin")


if __name__ == "__main__":
    unittest.main()
