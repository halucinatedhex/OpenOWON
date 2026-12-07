#!/usr/bin/env python3
"""
OpenOWON Link on this computer: serve the page (esp32/web) and speak the
ESP32's WebSocket protocol, against the meter over its USB cable, or a
simulated meter. For trying the page before an ESP32 is fitted.

    scripts/link-bridge.py --port /dev/cu.usbserial-XXXX     # the meter (OpenOWON running)
    scripts/link-bridge.py --sim                              # no meter
    scripts/link-bridge.py --pipe build/meter-pipe            # the real firmware, simulated board
    then open http://localhost:8080/

Reads only: it claims the link (SYST:LINK ON), lists settings, forwards the
page's commands through the same allowlist the ESP32 uses, and releases the
link on exit. It never installs firmware (the page's Firmware buttons answer
"not on the bridge").

Standard library only, except pyserial for --port
(~/.platformio/penv/bin/python has it).
"""
import argparse
import asyncio
import base64
import hashlib
import json
import math
import random
import struct
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
WEB = ROOT / "esp32" / "web"
GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
RS = 0x1E

# ---- the ESP32's allowlist (esp32/lib/linkutil/linkutil.c) -----------------------

ALLOW = ["CONF", "FUNC", "RANGE", "AUTO", "RATE", "CALC", "MEAS",
         "SYST:SETT", "SYST:KEY", "SYST:BEEP", "SYST:DATE", "SYST:TIME", "SYST:REM", "SYST:LOC",
         "SYST:STAT", "SYST:ERR", "TEMP", "CONT:THRE", "LOG", "*IDN?", "*CLS", "CAL:FACT:LIST?",
         "CALIBRATION:FACTORY:LIST?", "INT:REC?", "INTERNAL:RECORD?",
         "SYSTEM:SETT", "SYSTEM:KEY", "SYSTEM:BEEP", "SYSTEM:DATE", "SYSTEM:TIME", "SYSTEM:REM",
         "SYSTEM:LOC", "SYSTEM:STAT", "SYSTEM:ERR",
         "CONFIGURE", "FUNCTION", "MEASURE", "CALCULATE", "TEMPERATURE", "CONTINUITY:THRESHOLD"]
DENY = ["SYST:LINK", "SYSTEM:LINK", "SYST:TERM", "SYSTEM:TERM", "DOWNLOAD", "VERSION",
        "INT:START", "INTERNAL:START", "MODEL", "PRO", "DIAG", "HYREG", "KEYRANDOM", "CAL:USER",
        "CALIBRATION:USER", "JPG", "BMP", "TXT", "WTXT"]


def allowed(scpi):
    if not scpi or any(ord(c) >= 0x80 or ord(c) < 0x20 for c in scpi):
        return False
    parts, q, cur = [], False, ""
    for c in scpi:
        if c == '"':
            q = not q
        if c == ";" and not q:
            parts.append(cur)
            cur = ""
        else:
            cur += c
    parts.append(cur)
    for p in parts:
        p = p.strip().lstrip(":")
        if not p:
            return False
        head = p.split()[0].upper()
        if any(head.startswith(d) for d in DENY) or not any(head.startswith(a) for a in ALLOW):
            return False
    return True


# ---- the meter's records (esp32/lib/linkproto) -------------------------------------

class Records:
    """Split the meter's bytes into records and everything else, byte-exact."""

    def __init__(self, on_reading, on_display, on_state, on_line):
        self.cb = (on_reading, on_display, on_state, on_line)
        self.in_rec, self.rec, self.line, self.bad = False, bytearray(), bytearray(), 0

    def feed(self, data):
        for c in data:
            if self.in_rec:
                if c == 0x0A:
                    self._record(bytes(self.rec))
                    self.in_rec = False
                elif c != 0x0D:
                    if len(self.rec) < 255:
                        self.rec.append(c)
                    else:
                        self.rec = bytearray(b"\xff")      # too long: marked bad
                continue
            if c == RS:
                self.in_rec, self.rec = True, bytearray()
            elif c == 0x0A:
                self.cb[3](bytes(self.line).rstrip(b"\r").decode("latin-1"))
                self.line = bytearray()
            else:
                self.line.append(c)

    def _record(self, r):
        try:
            text = r.decode()
        except UnicodeDecodeError:
            self.bad += 1
            return
        if len(text) < 2 or text[1] != ",":
            self.bad += 1
            return
        kind, body = text[0], text[2:]
        if kind == "R":
            f = body.split(",")
            try:
                seq, fn, rng, flags, v = int(f[0]), f[1], int(f[2]), int(f[3], 16), float(f[4])
                sec = float(f[5]) if len(f) > 5 else None
            except (ValueError, IndexError):
                self.bad += 1
                return
            self.cb[0](dict(seq=seq, fn=fn, range=rng, flags=flags, v=v, sec=sec))
        elif kind == "D":
            self.cb[1]((body.split(",") + ["", "", "", ""])[:4])
        elif kind == "S":
            self.cb[2](body)
        else:
            self.bad += 1


# ---- the page's binary frame (esp32/lib/ring) ----------------------------------------

def frame(items):
    """[u8 1][u32 seq][u16 n] then [f32 v][f32 sec][u8 flags][u8 step] per reading."""
    b = bytearray(struct.pack("<BIH", 1, items[0]["seq"] if items else 0, len(items)))
    prev = None
    for it in items:
        step = 0 if prev is None else min(255, (it["seq"] - prev) & 0xFFFFFFFF)
        b += struct.pack("<ffBB", it["v"], it.get("sec") or 0.0, it["flags"], step)
        prev = it["seq"]
    return bytes(b)


# ---- WebSocket (RFC 6455), server side ---------------------------------------------------

def ws_accept(key):
    return base64.b64encode(hashlib.sha1((key + GUID).encode()).digest()).decode()


def ws_encode(payload, text=True):
    if isinstance(payload, str):
        payload = payload.encode()
    n = len(payload)
    head = bytes([0x81 if text else 0x82])
    if n < 126:
        head += bytes([n])
    elif n < 65536:
        head += bytes([126]) + struct.pack(">H", n)
    else:
        head += bytes([127]) + struct.pack(">Q", n)
    return head + payload


async def ws_read(reader):
    """One client frame: (opcode, payload); clients always mask."""
    b0, b1 = await reader.readexactly(2)
    n = b1 & 0x7F
    if n == 126:
        n = struct.unpack(">H", await reader.readexactly(2))[0]
    elif n == 127:
        n = struct.unpack(">Q", await reader.readexactly(8))[0]
    mask = await reader.readexactly(4) if b1 & 0x80 else b"\0\0\0\0"
    data = bytearray(await reader.readexactly(n))
    for i in range(n):
        data[i] ^= mask[i % 4]
    return b0 & 0x0F, bytes(data)


# ---- meters ----------------------------------------------------------------------------------

class SimMeter:
    """A meter as the link sees it: records out, commands in. A light-dependent
    resistor on ohms, as in the mockup."""

    def close(self):
        pass

    def __init__(self):
        self.seq, self.lv, self.tgt, self.out = 0, 4.4, 4.4, bytearray()
        self.st = dict(fn="RES", range="2", auto="1", rate="F", hold="0", rel="0", math="OFF", dual="NONE",
                       power="0", rec="0", baud="115200", wifi="1", setup="0", cfg="00000001")
        self.backlight = 70

    def state(self):
        return ";".join(f"{k}={v}" for k, v in self.st.items())

    def write(self, b):
        for line in b.decode(errors="replace").splitlines():
            first = line.strip().split(";SYST:LINK:MARK? ")[0]
            self.command(first)
            if ";SYST:LINK:MARK? " in line:
                self.out += ("MARK " + line.strip().rsplit(" ", 1)[1] + "\r\n").encode()

    def command(self, c):
        u = c.upper()
        if u.startswith("SYST:LINK ON"):
            self.out += b"\x1eS," + self.state().encode() + b"\r\n"
        elif u == "*IDN?":
            self.out += b"OWON,XDM1241,SIM,OpenOWON-sim\r\n"
        elif u == "SYST:SETT:LIST?":
            self.out += (f"backlight|I|{self.backlight}|{self.backlight}%|10/100/10;theme|E|0|stock|stock/dark/amber/paper/synthwave;"
                         "beeper|B|1|ON|;speed|E|2|HIGH|LOW/MID/HIGH;wifi|B|1|ON|;version|T|0|OpenOWON-sim|;model|T|0|XDM1241|\r\n").encode()
        elif u.startswith("SYST:SETT BACKLIGHT,"):
            self.backlight = int(c.split(",")[1])
            self.st["cfg"] = f"{int(self.st['cfg'], 16) + 1:08x}"
            self.out += b"\x1eS," + self.state().encode() + b"\r\n"
        elif u.startswith("RATE "):
            self.st["rate"] = u[5:6]
            self.out += b"\x1eS," + self.state().encode() + b"\r\n"
        elif u.endswith("?"):
            self.out += b"0\r\n"


    def read(self):
        if random.random() < 1 / (16 * 8):
            self.tgt = 3.2 + random.random() * 2.4
        self.lv += (self.tgt + 0.03 * math.sin(self.seq / 80) - self.lv) * (1 - math.exp(-1 / (16 * 1.3)))
        v = 10 ** (self.lv + (random.random() - 0.5) * 0.0008)
        self.out += f"\x1eR,{self.seq},RES,2,10,{v:.7E}\r\n".encode()
        if self.seq % 4 == 0:
            self.out += f"\x1eD,{v / 1000:.4f},kΩ,50 kΩ,AUTO\r\n".encode()
        self.seq += 1
        b, self.out = bytes(self.out), bytearray()
        return b


class PipeMeter:
    """The real firmware on the simulated board (tools/meter-pipe.c), its
    serial port on a pipe."""

    def __init__(self, cmd):
        import os
        import subprocess
        self.p = subprocess.Popen([cmd], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        os.set_blocking(self.p.stdout.fileno(), False)

    def write(self, b):
        self.p.stdin.write(b)
        self.p.stdin.flush()

    def read(self):
        try:
            return self.p.stdout.read(65536) or b""
        except (BlockingIOError, TypeError):
            return b""

    def close(self):
        self.p.kill()


class SerialMeter:
    """The meter's USB serial port. Survives the port going away (cable out,
    the meter reset): reads and writes never raise; it tries to reopen once a
    second, and `connects` counts each successful open so the bridge can
    claim the link again."""
    RETRY_S = 1.0

    def __init__(self, port, opener=None, now=time.time):
        if opener is None:
            import serial      # pyserial: ~/.platformio/penv/bin/python has it
            opener = lambda p: serial.Serial(p, 115200, timeout=0)
        self.port, self.opener, self.now = port, opener, now
        self.s, self.connects, self.retry_at = None, 0, 0.0
        self._open()

    @property
    def connected(self):
        return self.s is not None

    def _open(self):
        try:
            self.s = self.opener(self.port)
        except Exception:                           # noqa: BLE001 (not there yet)
            self.s = None
            return False
        self.connects += 1
        if self.connects > 1:
            print(f"meter back on {self.port}", flush=True)
        return True

    def _lost(self, e):
        print(f"meter gone ({e}): waiting for {self.port} to come back", flush=True)
        try:
            self.s.close()
        except Exception:                           # noqa: BLE001
            pass
        self.s, self.retry_at = None, self.now() + self.RETRY_S

    def write(self, b):
        if self.s is None:
            return
        try:
            self.s.write(b)
        except Exception as e:                      # noqa: BLE001
            self._lost(e)

    def close(self):
        """Close for good (the Live view stopping): no reconnecting after."""
        self.opener = lambda p: (_ for _ in ()).throw(OSError("closed"))
        if self.s is not None:
            try:
                self.s.close()
            except Exception:                       # noqa: BLE001
                pass
        self.s = None

    def read(self):
        if self.s is None:
            if self.now() >= self.retry_at:
                self.retry_at = self.now() + self.RETRY_S
                self._open()
            return b""
        try:
            return self.s.read(4096)
        except Exception as e:                      # noqa: BLE001
            self._lost(e)
            return b""


# ---- the bridge --------------------------------------------------------------------------------

class Bridge:
    def __init__(self, meter, web=WEB):
        self.meter, self.clients, self.batch = meter, set(), []
        self.web = Path(web)
        self.state, self.settings, self.disp, self.idn = "", "", None, ""
        self.waiting = []                          # [page id, purpose, sent at, mark, lines], oldest first
        self.mark_n = 0
        self.backlog = []
        self.rec = Records(self.on_reading, self.on_display, self.on_state, self.on_line)
        self.claimed = None                        # the meter's connects count we last claimed on
        self.last_flush = time.time()

    def send_meter(self, line, expect, pid=None, purpose="page", marked=True):
        """Queries end with SYST:LINK:MARK? <n>: every line up to "MARK <n>" is
        theirs, however many (none for a query the meter doesn't answer).
        The probe (*IDN?) is a plain one-line query: it must work on stock."""
        mark = None
        if expect and marked:
            self.mark_n += 1
            mark = self.mark_n
            line = f"{line};SYST:LINK:MARK? {mark}"
        self.meter.write((line + "\n").encode())
        if expect:
            self.waiting.append([pid, purpose, time.time(), mark, []])

    def on_reading(self, r):
        self.batch.append(r)
        self.backlog.append(r)
        del self.backlog[:-6000]

    def on_display(self, f):
        self.disp = f
        self.broadcast(json.dumps({"t": "disp", "f": f}))

    def on_state(self, s):
        old = dict(kv.split("=", 1) for kv in self.state.split(";") if "=" in kv)
        self.state = s
        new = dict(kv.split("=", 1) for kv in s.split(";") if "=" in kv)
        if new.get("cfg") != old.get("cfg"):
            self.send_meter("SYST:SETT:LIST?", True, purpose="list")
        self.broadcast(json.dumps({"t": "state", "raw": s}))

    def on_line(self, line):
        while self.waiting and time.time() - self.waiting[0][2] > 5:
            self.waiting.pop(0)
        if not self.waiting:
            return
        head = self.waiting[0]
        pid, purpose, _, mark, lines = head
        if mark is not None and line != f"MARK {mark}":
            lines.append(line)                      # more of the reply
            head[2] = time.time()
            return
        self.waiting.pop(0)
        text = "\n".join(lines) if mark is not None else line
        if purpose == "list":
            self.settings = text
            self.broadcast(json.dumps({"t": "settings", "raw": text}))
        elif purpose == "idn":
            self.idn = text
        else:
            self.broadcast(json.dumps({"t": "reply", "id": pid, "line": text, "timeout": False}))

    def broadcast(self, msg, binary=False):
        data = ws_encode(msg, text=not binary)
        for w in list(self.clients):
            try:
                w.write(data)
            except Exception:
                self.clients.discard(w)

    def hello_messages(self):
        yield json.dumps({"t": "hello", "fw": "bridge", "node": "localhost", "meter": "ours", "idn": self.idn})
        if self.state:
            yield json.dumps({"t": "state", "raw": self.state})
        if self.settings:
            yield json.dumps({"t": "settings", "raw": self.settings})
        if self.disp:
            yield json.dumps({"t": "disp", "f": self.disp})
        yield json.dumps({"t": "wifi", "state": "connected", "ip": "127.0.0.1", "rssi": 0})

    def page_message(self, m):
        t = m.get("t")
        if t == "cmd":
            line = m.get("scpi", "")
        elif t == "set":
            line = f"SYST:SETT {m.get('name')},{int(m.get('value', 0))}"
        elif t == "key":
            line = f"SYST:KEY {m.get('name')}"
        else:
            return
        if not allowed(line):
            self.broadcast(json.dumps({"t": "reply", "id": m.get("id", 0), "line": "refused", "timeout": True}))
            return
        self.send_meter(line, "?" in line, m.get("id", 0))

    def meter_connected(self):
        return getattr(self.meter, "connected", True)

    def claim(self):
        """Identify the meter and claim the link: at start, and again each
        time the port comes back. Answers owed by the old connection are gone."""
        self.claimed = getattr(self.meter, "connects", 1)
        self.waiting.clear()
        self.rec = Records(self.on_reading, self.on_display, self.on_state, self.on_line)
        self.send_meter("*IDN?", True, purpose="idn", marked=False)
        self.send_meter("SYST:LINK ON", False)

    def pump_once(self):
        if self.meter_connected() and getattr(self.meter, "connects", 1) != self.claimed:
            self.claim()
        b = self.meter.read()
        if b:
            self.rec.feed(b)
        if self.batch and (time.time() - self.last_flush > 0.1 or len(self.batch) >= 48):
            self.broadcast(frame(self.batch), binary=True)
            self.batch, self.last_flush = [], time.time()

    async def pump(self, sim):
        while True:
            self.pump_once()
            await asyncio.sleep(1 / 16 if sim is True else 0.01)

    # ---- HTTP ----
    async def handle(self, reader, writer):
        try:
            req = (await reader.readline()).decode("latin-1").split()
            headers = {}
            while True:
                h = (await reader.readline()).decode("latin-1").strip()
                if not h:
                    break
                k, _, v = h.partition(":")
                headers[k.strip().lower()] = v.strip()
            if len(req) < 2:
                writer.close()
                return
            method, path = req[0], req[1].split("?")[0]
            body = await reader.readexactly(int(headers.get("content-length", 0) or 0))
            if path == "/ws" and headers.get("upgrade", "").lower() == "websocket":
                await self.websocket(reader, writer, headers)
                return
            status, ctype, data = self.route(method, path, body)
            writer.write(f"HTTP/1.1 {status}\r\nContent-Type: {ctype}\r\nContent-Length: {len(data)}\r\n"
                         "Connection: close\r\n\r\n".encode() + data)
            await writer.drain()
        except (asyncio.IncompleteReadError, ConnectionError):
            pass
        writer.close()

    def route(self, method, path, body):
        js = "application/json"
        if path == "/api/status":
            return "200 OK", js, json.dumps({"fw": "bridge", "node": "localhost",
                                             "meter": "ours" if self.meter_connected() else "none", "idn": self.idn,
                                             "wayback": False, "image": False, "image_len": 0, "usb_busy": False,
                                             # what only the ESP32 does: the page hides it (data-needs)
                                             "caps": {"wifi": False, "install": False}}).encode()
        if path in ("/api/install", "/api/image", "/api/stock", "/api/ota", "/api/password", "/api/wifi",
                    "/api/forget", "/api/order", "/api/setup"):
            if method == "GET" and path == "/api/wifi":
                return "200 OK", js, b'{"t":"wifi","state":"connected","node":"localhost","ip":"127.0.0.1","join":0,"msg":"","saved":[]}'
            return "200 OK", js, b'{"ok":false,"why":"not on the bridge: this needs the ESP32"}'
        if path == "/api/scan":
            return "200 OK", js, b"[]"
        if path == "/":
            path = "/index.html"
        f = (self.web / path.lstrip("/")).resolve()
        if self.web.resolve() in f.parents and f.is_file():
            ctype = {".html": "text/html; charset=utf-8", ".css": "text/css", ".js": "application/javascript"}.get(f.suffix, "application/octet-stream")
            return "200 OK", ctype, f.read_bytes()
        return "404 Not Found", "text/plain", b"not found"

    async def websocket(self, reader, writer, headers):
        writer.write(("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                      f"Sec-WebSocket-Accept: {ws_accept(headers.get('sec-websocket-key', ''))}\r\n\r\n").encode())
        for m in self.hello_messages():
            writer.write(ws_encode(m))
        for i in range(0, len(self.backlog), 256):
            writer.write(ws_encode(frame(self.backlog[i:i + 256]), text=False))
        self.clients.add(writer)
        try:
            while True:
                op, data = await ws_read(reader)
                if op == 8:
                    break
                if op == 1:
                    try:
                        self.page_message(json.loads(data))
                    except ValueError:
                        pass
        except (asyncio.IncompleteReadError, ConnectionError):
            pass
        self.clients.discard(writer)
        writer.close()


class LiveServer:
    """The bridge on its own thread and event loop, for the installer app's
    Live view: start() binds a free localhost port and returns the page's
    address; stop() releases the link, closes the meter and frees the port."""

    def __init__(self, meter, web=WEB, host="127.0.0.1", http=0):
        self.meter, self.web, self.host, self.http = meter, Path(web), host, http
        self.url, self.thread, self.loop = None, None, None
        self._ready, self._stop, self._err = threading.Event(), None, None

    @property
    def running(self):
        return self.thread is not None and self.thread.is_alive()

    def start(self, timeout=5.0):
        self.thread = threading.Thread(target=self._run, name="live-view", daemon=True)
        self.thread.start()
        if not self._ready.wait(timeout) or self._err:
            err = self._err or "timed out"
            self.stop()
            if not self.running:                    # nobody else holds it: let the port go
                try:
                    self.meter.close()
                except Exception:                   # noqa: BLE001
                    pass
            raise RuntimeError(f"the live view didn't start: {err}")
        return self.url

    def _run(self):
        self.loop = asyncio.new_event_loop()
        try:
            self.loop.run_until_complete(self._main())
        except Exception as e:                      # noqa: BLE001
            self._err = e
            self._ready.set()
        finally:
            self.loop.close()

    async def _main(self):
        bridge = Bridge(self.meter, web=self.web)
        server = await asyncio.start_server(bridge.handle, self.host, self.http)
        self.url = f"http://{self.host}:{server.sockets[0].getsockname()[1]}/"
        self._stop = asyncio.Event()
        self._ready.set()
        pump = asyncio.ensure_future(bridge.pump(isinstance(self.meter, SimMeter)))
        try:
            await self._stop.wait()
        finally:
            pump.cancel()
            server.close()
            for w in list(bridge.clients):          # open pages: or wait_closed waits for them
                w.close()
            try:
                await asyncio.wait_for(server.wait_closed(), 2)
            except asyncio.TimeoutError:
                pass
            try:
                self.meter.write(b"SYST:LINK OFF\n")   # leave the meter as we found it
            finally:
                self.meter.close()

    def stop(self, timeout=6.0):
        """True once the thread has finished: the link released, the meter
        closed, the port free. False if it's still closing after timeout
        (then don't open the port yet)."""
        if self.loop is not None and self._stop is not None and self.running:
            try:
                self.loop.call_soon_threadsafe(self._stop.set)
            except RuntimeError:                    # the loop already closed
                pass
        if self.thread is not None:
            self.thread.join(timeout)
        return not self.running


async def main_async(a):
    meter = SimMeter() if a.sim else PipeMeter(a.pipe) if a.pipe else SerialMeter(a.port)
    bridge = Bridge(meter)
    server = await asyncio.start_server(bridge.handle, a.host, a.http)
    print(f"OpenOWON Link bridge: http://localhost:{a.http}/  ({'simulated meter' if a.sim else a.pipe or a.port})")
    try:
        await asyncio.gather(server.serve_forever(), bridge.pump(a.sim))
    finally:
        meter.write(b"SYST:LINK OFF\n")       # leave the meter as we found it (a no-op if it's gone)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    g = ap.add_mutually_exclusive_group(required=True)
    g.add_argument("--port", help="the meter's serial port (OpenOWON running)")
    g.add_argument("--sim", action="store_true", help="a simulated meter")
    g.add_argument("--pipe", help="a program speaking the meter's serial on stdin/stdout (build/meter-pipe)")
    ap.add_argument("--http", type=int, default=8080)
    ap.add_argument("--host", default="127.0.0.1")
    a = ap.parse_args()
    try:
        asyncio.run(main_async(a))
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
