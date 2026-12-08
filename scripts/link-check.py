#!/usr/bin/env python3
"""Read-only checks of a running OpenOWON Link (or the bridge / Live view).

    scripts/link-check.py http://openowon-86e0.local
    scripts/link-check.py http://127.0.0.1:8080          # link-bridge.py

What a page needs, the way the page gets it: the status, the page and its
script, the socket (hello, state, settings and the history, asked for as
the page asks), a command round trip, the meter's clock against this
computer's, and on a C3 its Wi-Fi log and transmit power. Nothing is
changed: only queries are sent, and only ones on the Link's allowlist.
Exit status 0 when every check passes.
"""
import argparse
import base64
import datetime
import gzip
import json
import os
import socket
import struct
import sys
import time
import urllib.parse
import urllib.request


class WS:
    """Just enough of a WebSocket client (RFC 6455) for the Link's /ws."""

    def __init__(self, host, port, timeout=8):
        self.s = socket.create_connection((host, port), timeout=timeout)
        key = base64.b64encode(os.urandom(16)).decode()
        self.s.sendall((f"GET /ws HTTP/1.1\r\nHost: {host}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                        f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n").encode())
        h = b""
        while b"\r\n\r\n" not in h:
            c = self.s.recv(1)
            if not c:
                raise EOFError("closed during the handshake")
            h += c
        self.status = h.split(b"\r\n")[0].decode(errors="replace")
        if " 101 " not in self.status:
            raise ConnectionError(self.status)

    def _n(self, n):
        b = b""
        while len(b) < n:
            c = self.s.recv(n - len(b))
            if not c:
                raise EOFError
            b += c
        return b

    def recv(self):
        h = self._n(2)
        n = h[1] & 127
        if n == 126:
            n = struct.unpack(">H", self._n(2))[0]
        elif n == 127:
            n = struct.unpack(">Q", self._n(8))[0]
        mask = self._n(4) if h[1] & 128 else None
        d = self._n(n)
        if mask:
            d = bytes(x ^ mask[i % 4] for i, x in enumerate(d))
        return h[0] & 15, d

    def send(self, obj):
        p, m = json.dumps(obj).encode(), os.urandom(4)
        n = len(p)
        hdr = bytes([0x81]) + (bytes([0x80 | n]) if n < 126 else bytes([0xFE]) + struct.pack(">H", n))
        self.s.sendall(hdr + m + bytes(x ^ m[i % 4] for i, x in enumerate(p)))

    def collect(self, seconds):
        """Text messages by type, and binary bytes, for `seconds`."""
        kinds, binary, msgs = {}, 0, []
        end = time.time() + seconds
        self.s.settimeout(0.5)
        while time.time() < end:
            try:
                op, d = self.recv()
            except socket.timeout:
                continue
            if op == 2:
                binary += len(d)
            elif op == 1:
                m = json.loads(d)
                kinds[m.get("t")] = kinds.get(m.get("t"), 0) + 1
                msgs.append(m)
        return kinds, binary, msgs

    def ask(self, i, scpi, limit=5):
        self.send({"t": "cmd", "id": i, "scpi": scpi})
        end = time.time() + limit
        self.s.settimeout(0.5)
        while time.time() < end:
            try:
                op, d = self.recv()
            except socket.timeout:
                continue
            if op == 1:
                m = json.loads(d)
                if m.get("t") == "reply" and m.get("id") == i:
                    return None if m.get("timeout") else m.get("line")
        return None


def clock_diff(date_reply, time_reply, now):
    """Seconds the meter's clock is ahead of `now`; None while unset or unreadable."""
    try:
        d = [int(x) for x in date_reply.split(",")]
        t = [int(x) for x in time_reply.split(",")]
    except (AttributeError, ValueError):
        return None
    if len(d) != 3 or len(t) != 3 or not any(d):
        return None
    return round((datetime.datetime(*d, *t) - now).total_seconds())


def body(headers, data):
    """The C3 serves its files gzip-compressed (the bridge doesn't)."""
    return gzip.decompress(data) if headers.get("Content-Encoding", "") == "gzip" else data


def get(base, path, timeout=6):
    with urllib.request.urlopen(base + path, timeout=timeout) as r:
        return r.status, r.headers, body(r.headers, r.read())


def run(base, out=print):
    """The checks, in order; returns the list of (name, ok, detail)."""
    res = []

    def check(name, ok, detail=""):
        res.append((name, bool(ok), detail))
        out("%s %-10s %s" % ("ok  " if ok else "FAIL", name, detail))
        return ok

    u = urllib.parse.urlparse(base)
    try:
        st = json.loads(get(base, "/api/status")[2])
    except (OSError, ValueError) as e:
        check("status", False, str(e))
        return res
    c3 = st.get("fw") != "bridge"
    check("status", st.get("meter") == "ours", "%s, meter %s, %s" % (st.get("fw"), st.get("meter"), st.get("idn")))
    s, h, page = get(base, "/")
    check("page", s == 200 and b"<html" in page.lower(), "%d bytes" % len(page))
    s, h, js = get(base, "/js/app.js")
    check("script", s == 200 and b"t: 'hello'" in js, "asks for hello on connect" if b"t: 'hello'" in js else "an old page")
    try:
        w = WS(u.hostname, u.port or 80)
    except (OSError, EOFError) as e:
        check("socket", False, str(e))
        return res
    w.send({"t": "hello"})
    kinds, binary, msgs = w.collect(3)
    check("socket", kinds.get("hello") and kinds.get("settings"),
          "hello %d, state %d, settings %d, history %d bytes" % (kinds.get("hello", 0), kinds.get("state", 0),
                                                                kinds.get("settings", 0), binary))
    rows = {}
    for m in msgs:
        if m.get("t") == "settings":
            rows = {e.split("|")[0]: e.split("|") for e in m["raw"].split(";") if "|" in e}
    idn = w.ask(1, "*IDN?")
    check("command", idn and idn.startswith("OWON,"), str(idn))
    dr, tr = w.ask(2, "SYST:DATE?"), w.ask(3, "SYST:TIME?")
    diff = clock_diff(dr, tr, datetime.datetime.now())
    if dr == "0,0,0" and tr == "0,0,0":
        check("clock", True, "not set (a page sets it when it opens)")
    else:
        check("clock", diff is not None and abs(diff) <= 5,
              "%s %s, %s s from this computer" % (dr, tr, diff))
    if "battery" in rows:
        check("battery", True, rows["battery"][3].strip())
    w.s.close()
    if c3:
        lg = json.loads(get(base, "/api/wifilog")[2])
        boots = [e for e in lg.get("events", []) if e["ev"] == "B"]
        check("wifilog", "events" in lg, "%d events%s" % (len(lg.get("events", [])),
              ", last restart reason %d" % boots[-1]["why"] if boots else ""))
        tp = json.loads(get(base, "/api/txpower")[2])
        check("txpower", "qdbm" in tp, "%.2f dBm saved, %.2f in use%s" % (tp["qdbm"] / 4, tp["now"] / 4,
                                                                           ", trial running" if tp.get("trial") else ""))
    return res


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("base", help="the Link's address, e.g. http://openowon-86e0.local")
    a = ap.parse_args()
    res = run(a.base.rstrip("/"))
    return 0 if res and all(ok for _, ok, _ in res) else 1


if __name__ == "__main__":
    sys.exit(main())
