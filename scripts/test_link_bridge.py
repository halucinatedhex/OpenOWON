#!/usr/bin/env python3
"""Tests for scripts/link-bridge.py and scripts/web-bundle.py: the bridge
must speak exactly what the ESP32 speaks (same vectors as the C tests)."""
import asyncio
import json
import gzip
import importlib.util
import struct
import tempfile
import unittest
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent


def load(name, file):
    spec = importlib.util.spec_from_file_location(name, HERE / file)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


lb = load("lb", "link-bridge.py")
wb = load("wb", "web-bundle.py")


class WebSocket(unittest.TestCase):
    def test_accept_key_rfc6455_example(self):
        self.assertEqual(lb.ws_accept("dGhlIHNhbXBsZSBub25jZQ=="), "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=")

    def test_server_frames(self):
        self.assertEqual(lb.ws_encode("hi"), b"\x81\x02hi")
        f = lb.ws_encode(b"x" * 300, text=False)
        self.assertEqual(f[:4], b"\x82\x7e\x01\x2c")

    def test_reads_a_masked_client_frame(self):
        mask, text = b"\x01\x02\x03\x04", b'{"t":"cmd"}'
        raw = bytes([0x81, 0x80 | len(text)]) + mask + bytes(c ^ mask[i % 4] for i, c in enumerate(text))

        async def go():
            r = asyncio.StreamReader()
            r.feed_data(raw)
            return await lb.ws_read(r)
        self.assertEqual(asyncio.run(go()), (1, text))


class Parity(unittest.TestCase):
    STREAM = (b"\x1eR,1,VOLT,2,10,1.2345000E+00\r\n" b"OK\r\n" b"\x1eS,fn=VOLT;range=2\r\n"
              b"\x1eD,1.2345,V,5 V,AUTO\r\n" b"\x1eR,2,VOLT AC,1,11,2.0000000E-01,5.0002000E+01\r\n")

    def collect(self, chunks):
        ev = []
        p = lb.Records(lambda r: ev.append(("R", r["seq"], r["fn"], r["flags"], r["v"], r["sec"])),
                       lambda f: ev.append(("D",) + tuple(f)), lambda s: ev.append(("S", s)),
                       lambda l: ev.append(("L", l)))
        for c in chunks:
            p.feed(c)
        return ev

    def test_records_split_everywhere(self):
        whole = self.collect([self.STREAM])
        self.assertIn(("L", "OK"), whole)
        self.assertIn(("R", 2, "VOLT AC", 0x11, 0.2, 50.002), whole)
        for k in range(1, len(self.STREAM)):
            self.assertEqual(self.collect([self.STREAM[:k], self.STREAM[k:]]), whole)

    def test_frame_matches_the_c3(self):
        vec = bytes([0x01, 0x64, 0x00, 0x00, 0x00, 0x03, 0x00,
                     0x00, 0x00, 0xC0, 0x3F, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00,
                     0x00, 0x00, 0x10, 0xC0, 0x00, 0x00, 0x48, 0x42, 0x11, 0x01,
                     0x00, 0x00, 0x40, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF])
        items = [dict(seq=100, v=1.5, sec=0, flags=0x10), dict(seq=101, v=-2.25, sec=50.0, flags=0x11),
                 dict(seq=400, v=3.0, sec=None, flags=0)]
        self.assertEqual(lb.frame(items), vec)

    def test_allowlist_matches_the_c3(self):
        ok = ["CONF:VOLT:DC", "conf:res 5000", 'FUNC "VOLT AC"', "RANGE 3", "AUTO ON", "RATE F",
              "CALC:FUNC NULL", "SYST:SETT backlight,40", "SYST:SETT:LIST?", "SYST:KEY RUNSTOP",
              "SYST:BEEP:PLAY TEST", "LOG:DATA? 0,100", "MEAS?", "*IDN?", "SYST:STAT?", "*IDN?;MEAS?",
              "SYSTEM:SETTING backlight,40", "CONFIGURE:VOLTAGE:DC", "MEASURE?"]
        no = ["DOWNLOAD", "download", "VERSION 4.9", "INT:START", "MODEL XDM1041", "PROduce", "DIAG:RESET",
              "CAL:USER:ZERO", "SYST:LINK OFF", "MEAS?;DOWNLOAD", "*RST;INT:START", "", "start", "SYST:TERM ON",
              "SYSTEM:LINK OFF", "system:terminal on", "SYSTEM:TERM ON", "SYSTEM:FOO"]
        for c in ok:
            self.assertTrue(lb.allowed(c), c)
        for c in no:
            self.assertFalse(lb.allowed(c), c)

    def test_c_allowlist_lists_are_the_same(self):
        src = (HERE.parent / "esp32" / "lib" / "linkutil" / "linkutil.c").read_text()
        for word in lb.ALLOW + lb.DENY:
            self.assertIn(f'"{word}"', src, word)


class Bridge(unittest.TestCase):
    def test_sim_meter_streams_and_answers(self):
        m = lb.SimMeter()
        b = lb.Bridge(m)
        b.send_meter("*IDN?", True, purpose="idn", marked=False)
        b.send_meter("SYST:LINK ON", False)
        for _ in range(20):
            b.rec.feed(m.read())
        self.assertEqual(b.idn, "OWON,XDM1241,SIM,OpenOWON-sim")
        self.assertTrue(b.state.startswith("fn=RES"))
        self.assertIn("backlight|I|70", b.settings)
        self.assertGreaterEqual(len(b.backlog), 19)

    def test_refused_commands_never_reach_the_meter(self):
        m = lb.SimMeter()
        sent = []
        m.write = lambda data: sent.append(data)
        b = lb.Bridge(m)
        b.page_message({"t": "cmd", "id": 3, "scpi": "INT:START"})
        b.page_message({"t": "cmd", "id": 4, "scpi": "MEAS?;DOWNLOAD"})
        self.assertEqual(sent, [])
        b.page_message({"t": "set", "name": "backlight", "value": 40})
        self.assertEqual(sent, [b"SYST:SETT backlight,40\n"])


class FakePort:
    """A serial port that delivers `chunks`, then fails as an unplugged
    CH340 does (OSError: Device not configured)."""
    def __init__(self, chunks, log):
        self.chunks, self.log = list(chunks), log

    def write(self, b):
        if not self.chunks:
            raise OSError(6, "Device not configured")
        self.log.append(bytes(b))

    def read(self, n):
        if not self.chunks:
            raise OSError(6, "Device not configured")
        return self.chunks.pop(0)

    def close(self):
        pass


class Unplug(unittest.TestCase):
    """The meter's USB cable comes out and goes back in (or the meter resets):
    the bridge keeps serving, says there is no meter meanwhile, and claims
    the link again when the port returns."""
    def test_unplug_then_replug(self):
        sent, t = [], [0.0]
        ports = [FakePort([b""] * 3, sent), None, FakePort([b""] * 50, sent)]   # None: not back yet

        def opener(_):
            p = ports.pop(0)
            if p is None:
                raise OSError(2, "No such file or directory")
            return p
        m = lb.SerialMeter("/dev/fake", opener=opener, now=lambda: t[0])
        b = lb.Bridge(m)
        for _ in range(4):                       # claims, reads, then the port dies
            b.pump_once()
        self.assertFalse(m.connected)
        self.assertEqual(json.loads(b.route("GET", "/api/status", b"")[2])["meter"], "none")
        t[0] += 1.1
        b.pump_once()                            # first retry: not back yet
        self.assertFalse(m.connected)
        t[0] += 1.1
        b.pump_once()                            # back: claimed again
        b.pump_once()
        self.assertTrue(m.connected)
        self.assertEqual(sum(s.startswith(b"SYST:LINK ON") for s in sent), 2)
        self.assertEqual(json.loads(b.route("GET", "/api/status", b"")[2])["meter"], "ours")


class Live(unittest.TestCase):
    """The installer app's Live view: the bridge on a free localhost port, on
    its own thread; stopping releases the meter and frees the port."""
    def test_start_serve_stop(self):
        with tempfile.TemporaryDirectory() as d:
            Path(d, "index.html").write_text("<title>live</title>")
            m = lb.SimMeter()
            sent, closed = [], []
            write = m.write
            m.write = lambda b: (sent.append(bytes(b)), write(b))[1]
            m.close = lambda: closed.append(True)
            srv = lb.LiveServer(m, web=Path(d))
            url = srv.start()
            self.assertTrue(srv.running)
            self.assertRegex(url, r"^http://127\.0\.0\.1:\d+/$")
            st = json.loads(urllib.request.urlopen(url + "api/status", timeout=5).read())
            self.assertEqual(st["caps"], {"wifi": False, "install": False})
            self.assertIn(b"<title>live</title>", urllib.request.urlopen(url, timeout=5).read())
            port = int(url.rstrip("/").rsplit(":", 1)[1])
            srv.stop()
            self.assertFalse(srv.running)
            self.assertTrue(any(b.startswith(b"SYST:LINK OFF") for b in sent), sent[-3:])
            self.assertEqual(closed, [True])
            m2 = lb.SimMeter()                     # the port is free: a second live view takes it
            m2.close = lambda: None
            again = lb.LiveServer(m2, web=Path(d), http=port)
            self.assertEqual(again.start(), url)
            again.stop()

    def test_stop_says_it_finished(self):
        m = lb.SimMeter()
        m.close = lambda: None
        srv = lb.LiveServer(m)
        srv.start()
        self.assertTrue(srv.stop())            # the port is closed when it says so

    def test_a_failed_start_closes_the_meter(self):
        m1 = lb.SimMeter()
        m1.close = lambda: None
        first = lb.LiveServer(m1)
        url = first.start()
        port = int(url.rstrip("/").rsplit(":", 1)[1])
        closed = []
        m2 = lb.SimMeter()
        m2.close = lambda: closed.append(True)
        try:
            with self.assertRaises(RuntimeError):
                lb.LiveServer(m2, http=port).start()   # taken
            self.assertEqual(closed, [True])
        finally:
            first.stop()

    def test_only_localhost(self):
        m = lb.SimMeter()
        m.close = lambda: None
        srv = lb.LiveServer(m)
        url = srv.start()
        try:
            self.assertIn("127.0.0.1", url)
            self.assertEqual(srv.host, "127.0.0.1")
        finally:
            srv.stop()


class Bundle(unittest.TestCase):
    def test_bundle_layout(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d) / "web"
            (root / "js").mkdir(parents=True)
            (root / "test").mkdir()
            (root / "index.html").write_text("<p>hi</p>")
            (root / "js" / "a.js").write_text("var a=1;")
            (root / "test" / "t.js").write_text("not shipped")
            files, _ = wb.bundle(root, Path(d) / "web.bin")
            blob = (Path(d) / "web.bin").read_bytes()
        self.assertEqual(blob[:4], b"OOWB")
        self.assertEqual(struct.unpack_from("<I", blob, 4)[0], 2)
        o, seen = 8, {}
        for _ in range(2):
            pl = struct.unpack_from("<H", blob, o)[0]; o += 2
            path = blob[o:o + pl].decode(); o += pl
            tl = struct.unpack_from("<H", blob, o)[0]; o += 2 + tl
            n = struct.unpack_from("<I", blob, o)[0]; o += 4
            seen[path] = gzip.decompress(blob[o:o + n]); o += n
        self.assertEqual(seen, {"/index.html": b"<p>hi</p>", "/js/a.js": b"var a=1;"})


class EndToEnd(unittest.TestCase):
    """The real server on a free port, a WebSocket client, the simulated meter."""

    def test_page_session(self):
        async def go():
            b = lb.Bridge(lb.SimMeter())
            server = await asyncio.start_server(b.handle, "127.0.0.1", 0)
            port = server.sockets[0].getsockname()[1]
            pump = asyncio.ensure_future(b.pump(sim=True))
            await asyncio.sleep(0.3)
            r, w = await asyncio.open_connection("127.0.0.1", port)
            w.write(b"GET /ws HTTP/1.1\r\nHost: x\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                    b"Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\n\r\n")
            head = await r.readuntil(b"\r\n\r\n")
            texts, frames = [], []

            async def read_for(sec):
                end = asyncio.get_event_loop().time() + sec
                while asyncio.get_event_loop().time() < end:
                    try:
                        b0, b1 = await asyncio.wait_for(r.readexactly(2), 0.2)
                    except asyncio.TimeoutError:
                        continue
                    n = b1 & 0x7F
                    if n == 126:
                        n = struct.unpack(">H", await r.readexactly(2))[0]
                    data = await r.readexactly(n)
                    (texts if b0 & 0x0F == 1 else frames).append(data)
            await read_for(1.0)
            msg = b'{"t":"set","name":"backlight","value":40}'
            mask = b"\x00\x00\x00\x00"
            w.write(bytes([0x81, 0x80 | len(msg)]) + mask + msg)
            await read_for(0.8)
            page = await asyncio.open_connection("127.0.0.1", port)
            page[1].write(b"GET / HTTP/1.1\r\nHost: x\r\n\r\n")
            html = await page[0].read()
            pump.cancel()
            server.close()
            return head, texts, frames, html
        head, texts, frames, html = asyncio.run(go())
        self.assertIn(b"101 Switching Protocols", head)
        self.assertIn(b"s3pPLMBiTxaQ9kYGzzhZRbK+xOo=", head)
        joined = b"\n".join(texts)
        self.assertIn(b'"t": "hello"', joined)
        self.assertIn(b'"t": "state"', joined)
        self.assertIn(b"backlight|I|40", joined)          # the set went through, the list came back
        self.assertGreater(len(frames), 3)
        self.assertEqual(frames[0][0], 1)                 # the readings frame
        self.assertIn(b"200 OK", html)
        self.assertIn(b"OpenOWON Link", html)


class RealFirmware(unittest.TestCase):
    """The bridge against the real lib/app (tools/meter-pipe.c): the link
    records, state and settings list as the meter's firmware sends them."""

    def test_bridge_reads_the_real_link(self):
        import subprocess
        import time
        exe = HERE.parent / "build" / "meter-pipe"
        subprocess.run(["make", "-s", "-C", str(HERE.parent / "tools"), "pipe"], check=True,
                       stdout=subprocess.DEVNULL)
        m = lb.PipeMeter(str(exe))
        b = lb.Bridge(m)
        try:
            b.send_meter("*IDN?", True, purpose="idn", marked=False)
            b.send_meter("RATE F", False)
            b.send_meter("SYST:LINK ON", False)
            end = time.time() + 3.0
            while time.time() < end:
                b.rec.feed(m.read())
                time.sleep(0.02)
            self.assertIn("OpenOWON", b.idn)
            self.assertTrue(b.state.startswith("fn=VOLT;"), b.state)
            names = [e.split("|")[0] for e in b.settings.split(";")]
            self.assertIn("backlight", names)
            self.assertIn("wifi_setup", names)
            self.assertIn("click_volume", names)                    # 0.2.0
            self.assertEqual(len(names), len(set(names)))            # each once
            self.assertGreaterEqual(len(names), 33)
            self.assertGreater(len(b.backlog), 20)
            seqs = [r["seq"] for r in b.backlog]
            self.assertEqual(seqs, list(range(seqs[0], seqs[0] + len(seqs))))
            self.assertIsNotNone(b.disp)
            b.page_message({"t": "set", "name": "backlight", "value": 30})
            end = time.time() + 1.0
            while time.time() < end:
                b.rec.feed(m.read())
                time.sleep(0.02)
            self.assertIn("backlight|I|30|30%", b.settings)
            # a query the meter doesn't answer can't take the next one's reply (review I2)
            got = []
            b.broadcast = lambda msg, binary=False: got.append(msg)
            b.page_message({"t": "cmd", "id": 7, "scpi": "CONF:VOLT?"})       # allowed, never answered
            b.page_message({"t": "cmd", "id": 8, "scpi": "*IDN?"})
            end = time.time() + 1.0
            while time.time() < end:
                b.rec.feed(m.read())
                time.sleep(0.02)
            replies = {json.loads(g)["id"]: json.loads(g)["line"] for g in got
                       if isinstance(g, str) and '"reply"' in g}
            self.assertIn("OpenOWON", replies[8])
            self.assertEqual(replies[7], "")                # nothing came back for it, and it took nothing
            self.assertEqual(b.rec.bad, 0)
        finally:
            m.write(b"SYST:LINK OFF\n")
            m.close()


if __name__ == "__main__":
    unittest.main()
