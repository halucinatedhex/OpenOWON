#!/usr/bin/env python3
"""Sweep the OpenOWON Link's Wi-Fi transmit power (bench).

For each level the Link runs a trial itself (POST /api/txtrial): it joins
its saved network n times at that level, logs each attempt, then goes back
to its saved level. A level where nothing joins can't strand it. This
script starts each trial, waits for it to end, and reads the results out
of /api/wifilog.

    scripts/link-txsweep.py http://openowon-86e0.local [--levels 20,28,34,44,52,60,78] [--n 10]

Levels are in 0.25 dBm (20 = 5 dBm, 34 = 8.5 dBm, 78 = 19.5 dBm). The
saved level is not changed: set it with
    curl -X POST -d '{"qdbm":34}' http://<name>.local/api/txpower
"""
import argparse
import json
import statistics
import sys
import time
import urllib.request

LEAVE = 8   # WIFI_REASON_ASSOC_LEAVE: our own disconnect before a new try
MAX_N = 14  # joins per level that fit the Link's 48-event log (up to 3 events a join, plus L and E)


def rebooted(log, t0):
    """The C3 restarted since t0 (its uptime clock went back): the reason it
    logged at boot (9 is a brown-out), -1 if none is logged; None if not."""
    if log.get("now", 0) >= t0:
        return None
    boots = [e for e in log.get("events", []) if e["ev"] == "B"]
    return boots[-1]["why"] if boots else -1


def summarise(log, after):
    """One trial's results from a /api/wifilog reply: the last trial that
    started after `after` (ms, the Link's clock). None if there is none."""
    ev = [e for e in log.get("events", []) if e["t"] > after]
    starts = [i for i, e in enumerate(ev) if e["ev"] == "L"]
    if not starts:
        return None
    ev = ev[starts[-1]:]
    end = next((i for i, e in enumerate(ev) if e["ev"] == "E"), None)
    done = end is not None
    if done:
        ev = ev[:end]
    tries = [e for e in ev if e["ev"] == "T"]
    level = tries[0]["txq"] if tries else None
    joined, secs, rssi, reasons = 0, [], [], []
    last_t = None
    for e in ev:
        if e["ev"] == "T":
            last_t = e["t"]
        elif e["ev"] == "C":
            joined += 1
            rssi.append(e["rssi"])
            if last_t is not None:
                secs.append((e["t"] - last_t) / 1000)
        elif e["ev"] == "D" and e["why"] != LEAVE:
            reasons.append(str(e["why"]))
        elif e["ev"] == "O":
            reasons.append("no answer")
    return {
        "dBm": level / 4 if level is not None else None,
        "joined": "%d/%d" % (joined, len(tries)),
        "join_s": round(statistics.median(secs), 1) if secs else None,
        "rssi": round(statistics.median(rssi)) if rssi else None,
        "reasons": ",".join(sorted(set(reasons), key=reasons.index)),
        "done": done,
    }


def row(r):
    f = lambda v, fmt: fmt % v if v is not None else "-"
    return "%6s dBm | %5s joined | median join %5s s | rssi %4s | %s" % (
        f(r["dBm"], "%.1f"), r["joined"], f(r["join_s"], "%.1f"), f(r["rssi"], "%d"), r["reasons"] or "-")


def get(base, path, body=None, timeout=5):
    req = urllib.request.Request(base + path, data=None if body is None else json.dumps(body).encode(),
                                 method="GET" if body is None else "POST")
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return json.loads(r.read())


def until(base, path, ok, limit):
    """Poll until ok(reply) or limit seconds: the Link drops off Wi-Fi
    between joins, so errors just mean wait."""
    t0 = time.time()
    while time.time() - t0 < limit:
        try:
            r = get(base, path)
            if ok(r):
                return r
        except OSError:
            pass
        time.sleep(2)
    return None


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("base", help="the Link's address, e.g. http://openowon-86e0.local")
    ap.add_argument("--levels", default="20,28,34,44,52,60,78", help="0.25 dBm steps, comma-separated")
    ap.add_argument("--n", type=int, default=10, help="joins per level (1-%d)" % MAX_N)
    a = ap.parse_args()
    a.n = max(1, min(a.n, MAX_N))
    base = a.base.rstrip("/")
    tp = until(base, "/api/txpower", lambda r: "qdbm" in r, 30)
    if not tp:
        sys.exit("no answer from %s/api/txpower (a Link with the trial, 0.2.1 or later?)" % base)
    print("saved level %.2f dBm; %d joins per level" % (tp["qdbm"] / 4, a.n))
    rows = []
    for q in [int(x) for x in a.levels.split(",")]:
        lg = until(base, "/api/wifilog", lambda r: "now" in r, 60)
        if not lg:
            print("%.2f dBm: no answer from the Link; stopping" % (q / 4))
            break
        t0 = lg["now"]
        try:
            r = get(base, "/api/txtrial", {"qdbm": q, "n": a.n})
        except OSError as e:
            print("%.2f dBm: %s" % (q / 4, e))
            continue
        if not r.get("ok"):
            print("%.2f dBm: refused (%s)" % (q / 4, r.get("why", "")))
            continue
        time.sleep(3)
        if not until(base, "/api/txpower", lambda r: not r["trial"], a.n * 30 + 60):
            print("%.2f dBm: the Link didn't come back; stopping (it returns to its saved level by itself)" % (q / 4))
            break
        lg = until(base, "/api/wifilog", lambda r: "now" in r, 60) or {}
        why = rebooted(lg, t0)
        if why is not None:
            print("%6.1f dBm | the Link restarted during the trial (reason %d%s)" % (q / 4, why, ", a brown-out" if why == 9 else ""), flush=True)
            continue
        s = summarise(lg, t0)
        if s:
            rows.append(s)
            print(row(s), flush=True)
        else:
            print("%6.1f dBm | no trial in the log" % (q / 4), flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
