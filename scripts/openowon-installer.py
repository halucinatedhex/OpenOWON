#!/usr/bin/env python3
"""
OpenOWON Installer: back up, install and restore stock with buttons instead of
the command line (issue #3). Built for Windows, macOS and Linux by
.github/workflows/installer.yml, and runs from Python anywhere:

    python3 -m pip install pyserial
    python3 scripts/openowon-installer.py

It ships no OWON firmware: for the way back and for Restore stock you choose
the stock image yourself (V4.9.1: firmware/README.md says where to get it).

It is a window over the same code as the command-line tools: the bootloader
conversation, the image checks and the refusals are serial-update.py's
(`Link`, `check_image`, `refuse_known_wrong`), the calibration read-out is
serial-dump.py's. So the same rules hold:

  - only bootloader area 5 (the application) is ever sent, never area 2
    (calibration): `Link.send_area` refuses anything else;
  - an OpenOWON image must end before 0x08030000, a stock one before
    0x0803D800;
  - a first install over stock needs the way back in hand (a stock image
    you chose, checked as --stock is) and the meter's calibration saved;
  - updating needs the meter to answer *IDN? as OpenOWON, and then needs no
    power cycle (DIAG:RESET); stock is sent nothing but *IDN? and the
    read-only INT:TXT;
  - you confirm, with a button named for what it does, before anything is
    written.
"""
import hashlib
import importlib.util
import queue
import re
import struct  # noqa: F401  (bundled for serial-update.py)
# The bridge (link-bridge.py) is loaded at run time, so PyInstaller can't see
# its imports: name them here so the packaged app carries them.
import argparse, asyncio, base64, math, random  # noqa: E401,F401
import urllib.request  # noqa: F401  (the --smoke check of the live view)
import sys
import threading
import time
import webbrowser
from pathlib import Path

HERE = Path(__file__).resolve().parent
FROZEN = getattr(sys, "frozen", False)
ROOT = Path(sys._MEIPASS) if FROZEN else HERE.parent      # bundled files live here
SCRIPTS = ROOT / "scripts" if FROZEN else HERE


def _load(name, file):
    if name in sys.modules:
        return sys.modules[name]
    spec = importlib.util.spec_from_file_location(name, SCRIPTS / file)
    m = importlib.util.module_from_spec(spec)
    sys.modules[name] = m
    spec.loader.exec_module(m)
    return m


su = _load("serial_update", "serial-update.py")
sd = _load("serial_dump", "serial-dump.py")
UpdateError = su.UpdateError

STOCK_NAME = "XDM1041_OS_V4.9.1_20260111.bin"
STOCK_V491_SHA256 = "735492f5b90ac7dee63bcb255e43d63a289aefd17c0b885c4a57bb715576f08b"   # firmware/README.md
CH340_VID = 0x1A86
ESPRESSIF_VID = 0x303A      # the OpenOWON Link's C3, where it replaced the USB board (docs/link.md)
HOME = Path.home()


def short_path(p, home=None):
    """A path as the window shows it: the home folder as ~, so a screenshot
    names no user."""
    home = Path(home or HOME)
    try:
        return str(Path("~") / Path(p).relative_to(home))
    except ValueError:
        return str(p)


def describe_meter(kind, idn):
    """The meter in a few words, from *IDN? (maker,model,serial,version),
    leaving out the serial number."""
    if kind == "none":
        return "no answer"
    f = [x.strip() for x in idn.split(",")]
    model = f[1] if len(f) > 1 else ""
    ver = f[3] if len(f) > 3 else ""
    if kind == "openowon":
        v = ver.replace("OpenOWON-", "").replace("OpenOWON", "").strip("- ")
        head = f"OpenOWON {v}".strip()
    else:
        head = f"stock firmware {ver}".strip() if model else "stock firmware"
    return f"{head} · {model}" if model else head


# ---- files --------------------------------------------------------------------

def check_stock(img):
    """Check a stock image as serial-update.py --stock/--restore does and say
    what it is. Raises UpdateError if it can't be one for this meter."""
    packs = su.check_image(img, su.STOCK_LIMIT)
    su.refuse_known_wrong(img)
    if hashlib.sha256(img).hexdigest() == STOCK_V491_SHA256:
        return f"stock V4.9.1 ({packs} packs, the catalogued image)"
    return (f"a stock-sized image, {packs} packs, not the V4.9.1 we tested "
            "(use it only if it is OWON's file for your meter)")


def port_error_hint(e, device, platform=sys.platform):
    """What to do when the port won't open."""
    text = str(e)
    if isinstance(e, PermissionError) or "Permission denied" in text or "Access is denied" in text:
        if platform.startswith("linux"):
            return (f"No permission to open {device}. Add yourself to the serial group "
                    "(Debian/Ubuntu/Fedora: sudo usermod -aG dialout $USER; Arch: uucp), "
                    "then log out and back in.")
        if platform == "win32":
            return (f"{device} is in use by another program (a terminal, OWON's software?). "
                    "Close it and try again.")
        return f"{device} is in use by another program. Close it and try again."
    return text


def bundled_openowon(root=ROOT):
    """The OpenOWON release image shipped with this installer, if any."""
    found = sorted(Path(root).glob("OpenOWON-*-xdm1241.bin"))
    return found[-1] if found else None


def load_image(path):
    """Read an image; if a SHA256SUMS lies beside it and lists it, it must match."""
    path = Path(path)
    img = path.read_bytes()
    sums = path.with_name("SHA256SUMS")
    if sums.exists():
        for line in sums.read_text(errors="replace").splitlines():
            parts = line.split()
            if len(parts) == 2 and parts[1].lstrip("*") == path.name:
                if parts[0].lower() != hashlib.sha256(img).hexdigest():
                    raise UpdateError(f"{path.name} doesn't match SHA256SUMS: "
                                      "download it again")
    return img


def find_backup(root):
    """The newest calibration backup under root (serial-*/), or None."""
    root = Path(root)
    if not root.is_dir():
        return None
    for d in sorted(root.glob("serial-*"), reverse=True):
        f, t = d / "factory.bin", d / "calibration.txt"
        if (f.exists() and f.stat().st_size >= 0x400) or (t.exists() and t.stat().st_size > 0):
            return d
    return None


def default_backup_dir():
    docs = Path.home() / "Documents"
    return (docs if docs.is_dir() else Path.home()) / "OpenOWON backups"


# ---- the meter ----------------------------------------------------------------

class Installer:
    """What the buttons do, on a pyserial-like port (write, read). No GUI here:
    the window runs these on a worker thread."""

    def __init__(self, port, clock=time.monotonic, sleep=time.sleep, say=print,
                 progress=None, attention=None):
        self.port, self.clock, self.sleep, self.say = port, clock, sleep, say
        self.progress = progress
        self.attention = attention or say

    def _collect(self, timeout, done):
        got, end = b"", self.clock() + timeout
        while self.clock() < end:
            got += self.port.read(4096)
            if done(got):
                break
            self.sleep(0.05)
        return got

    def identify(self, timeout=2.0):
        """("openowon" | "stock" | "none", the *IDN? reply). Sends only *IDN?."""
        self.port.read(65536)                       # a heartbeat, stale output
        self.port.write(b"*IDN?\r\n")
        # A meter left in link mode streams records (0x1E-framed, full of
        # commas) around the reply: never take one for it.
        replies = lambda g: [ln for ln in g.split(b"\n") if b"\x1e" not in ln]
        got = self._collect(timeout, lambda g: su.ours(g) or
                            any(b"," in ln for ln in replies(g)[:-1]))
        line = next((ln.strip() for ln in replies(got) if b"," in ln), b"")
        text = line.decode("ascii", "replace")
        if su.ours(got):
            return "openowon", text
        return ("stock", text) if line else ("none", "")

    def link_ready(self, timeout=2.0):
        """(ok, why): can the Live view run? It needs OpenOWON with link mode
        (0.2.0 on), which answers `MARK 1` to `SYST:LINK:MARK? 1`. Stock is
        sent nothing but *IDN?."""
        kind, idn = self.identify()
        if kind == "none":
            return False, "the meter didn't answer: check the port and that it is on"
        if kind == "stock":
            return False, "the live view needs OpenOWON on the meter (Install first)"
        self.port.read(65536)
        self.port.write(b"SYST:LINK:MARK? 1\r\n")
        got = self._collect(timeout, lambda g: b"MARK 1" in g)   # older firmware: no answer
        if b"MARK 1" in got:
            return True, ""
        return False, ("this OpenOWON has no live view: update the meter to "
                       "OpenOWON 0.2.0 or later (Install)")

    def backup(self, dest):
        """Save the meter's calibration under dest/serial-<time>/ and return
        that folder. Stock: the factory record, by the read-only INT:TXT
        (serial-dump.py's frame and checks). OpenOWON: CAL:FACT:LIST?."""
        kind, idn = self.identify()
        if kind == "none":
            raise UpdateError("the meter didn't answer: check the port, that the meter "
                              "is on, and that its baud rate is 115200")
        out = Path(dest) / time.strftime("serial-%Y%m%d-%H%M%S")
        if kind == "stock":
            got = b""
            for cmd in sd.SAFE_COMMANDS:
                sd.check_command(cmd)
                self.port.write(cmd.encode() + b"\n")
                got = self._collect(5.0, lambda g: sd.HEADER in g and
                                    len(g) - g.find(sd.HEADER) >= sd.TOTAL)
                if sd.HEADER in got:
                    break
            identity, rec = sd.split_stream(got)    # ValueError if it never came
            text, bad = sd.report(identity, rec)
            out.mkdir(parents=True, exist_ok=True)
            (out / "raw.bin").write_bytes(got)
            (out / "factory.bin").write_bytes(rec)
            (out / "report.txt").write_text(f"idn: {idn}\n{text}\n")
            self.say(text)
            if bad:
                self.say(f"WARNING: {len(bad)} calibration slots look implausible "
                         "(saved anyway; see report.txt)")
        else:
            self.port.write(b"CAL:FACT:LIST?\r\n")
            got = self._collect(5.0, lambda g: g.endswith(b"\n"))
            text = got.decode("ascii", "replace").strip()
            if not text or text.startswith("ERR"):
                raise UpdateError(f"the meter didn't list its calibration ({text or 'no reply'})")
            out.mkdir(parents=True, exist_ok=True)
            (out / "calibration.txt").write_text(f"idn: {idn}\n" + text.replace(";", "\n") + "\n")
            self.say(f"{text.count(';') + 1} calibration slots listed")
        self.say(f"Saved {short_path(out)}")
        return out

    def install(self, img, restore=False, way_back=None, calibration=None):
        """Install img (restore: it is a stock image). Over OpenOWON: reset
        into the bootloader. Otherwise a power cycle, and for OpenOWON over
        stock the way back and the calibration must be in hand first."""
        packs = su.check_image(img, su.STOCK_LIMIT if restore else su.OUR_LIMIT)
        if restore:
            su.refuse_known_wrong(img)
        link = su.Link(self.port, clock=self.clock, sleep=self.sleep, say=self.say)
        kind, idn = self.identify()
        self.say(f"Meter: {describe_meter(kind, idn)}")
        if kind != "openowon" and not restore:
            if way_back is None:
                raise UpdateError("no way back: choose a stock image first (V4.9.1; "
                                  "docs/install.md says where to get it). Nothing written")
            su.check_image(way_back, su.STOCK_LIMIT)
            su.refuse_known_wrong(way_back)
            if calibration is None or not Path(calibration).exists():
                raise UpdateError("save the meter's calibration first (Back up). "
                                  "Nothing written")
        reset = kind == "openowon" and link.request_reset()
        if not reset:
            self.attention("Switch the meter OFF, then ON again.")
        link.enter(prompt=False)
        self.attention("Installing: leave the meter on.")
        link.install(img, su.packs_of(img), progress=self.progress)
        self.attention("Done.")


# ---- the window ---------------------------------------------------------------

def tk_problem(platform, tk_version):
    """Why this Tk can't show the window, or None. Apple's Tk 8.5 (the
    python3 in Xcode's command-line tools) draws an empty window on current
    macOS."""
    if platform == "darwin" and tk_version < 8.6:
        return (f"This Python's Tk is {tk_version}, Apple's old one: the window would "
                "be blank. Use a Python with Tk 8.6 or newer: the release's macOS app, "
                "or Homebrew (brew install python-tk, then run this with that "
                "python3), or python.org's installer.")
    return None


def choose_port(ports, current):
    """Index to select after a refresh: the current port if it is still
    there, else the first (CH340s sort first), -1 with none."""
    if not ports:
        return -1
    devices = [d for d, _ in ports]
    return devices.index(current) if current in devices else 0


def ask_confirm(parent, message, action):
    """A modal question with Cancel and a button named for the action
    ("Install", "Put stock back"): True only if that button is clicked.
    Nothing to type, and Return doesn't confirm: erasing the meter's
    application takes a deliberate click. Our own rather than
    tkinter.simpledialog, which fails on Tk 9 under macOS."""
    import tkinter as tk
    from tkinter import ttk
    d = tk.Toplevel(parent)
    d.title("Confirm")
    if parent.winfo_viewable():
        d.transient(parent)
    result = {"ok": False}
    body = ttk.Frame(d, padding=14)
    body.pack(fill="both", expand=True)
    ttk.Label(body, text=message, wraplength=400, justify="left").pack(anchor="w")
    row = ttk.Frame(body)
    row.pack(anchor="e", pady=(12, 0))

    def go():
        result["ok"] = True
        d.destroy()

    def cancel(*_):
        d.destroy()
    d.go = ttk.Button(row, text=action, command=go)
    d.cancel = ttk.Button(row, text="Cancel", command=cancel, default="active")
    d.go.pack(side="right")
    d.cancel.pack(side="right", padx=6)
    d.bind("<Escape>", cancel)
    d.protocol("WM_DELETE_WINDOW", cancel)
    d.update_idletasks()
    if parent.winfo_viewable():
        x = parent.winfo_rootx() + (parent.winfo_width() - d.winfo_reqwidth()) // 2
        y = parent.winfo_rooty() + 80
        d.geometry(f"+{max(x, 0)}+{max(y, 0)}")
    d.deiconify()
    d.lift()
    d.cancel.focus_set()
    # No grab_set: on macOS (Tk 9) a grabbed dialog ignored clicks on its
    # buttons (owner, 2026-12-04). The window's own buttons are held off by
    # the caller instead.
    d.wait_window()
    return result["ok"]

def port_entry(vid, device, description):
    """(rank, device, label): the Link's C3 first, then CH340s (the stock USB
    board), then anything else."""
    if vid == ESPRESSIF_VID:
        return (0, device, f"{device}  {description}  (meter, OpenOWON Link)")
    if vid == CH340_VID:
        return (1, device, f"{device}  {description}  (meter?)")
    return (2, device, f"{device}  {description}")


# ---- Flash Link: the OpenOWON Link firmware onto its ESP32-C3 -----------------

def bundled_link(root=None):
    """The Link's full image shipped with this installer (or built in a clone:
    build/link/), if any."""
    dirs = [Path(root)] if root else ([ROOT] if FROZEN else [ROOT, ROOT / "build" / "link"])
    for d in dirs:
        found = sorted(d.glob("OpenOWON-Link-*-c3-full.bin")) if d.is_dir() else []
        if found:
            return found[-1]
    return None


def port_vid(device):
    """The USB vendor ID of a port, looked up now (None if unknown or gone)."""
    from serial.tools import list_ports as lp
    return next((p.vid for p in lp.comports() if p.device == device), None)


def port_serial(device):
    """The USB serial number of a port (the C3's is its MAC), or None."""
    from serial.tools import list_ports as lp
    return next((p.serial_number for p in lp.comports() if p.device == device), None)


def link_page_url(mac):
    """The Link page's default address from the C3's MAC "EC:D6:1B:B7:86:E0":
    openowon-<last two bytes> (esp32/lib/wsetup ws_default_name). None if
    it isn't a MAC."""
    parts = (mac or "").split(":")
    if len(parts) != 6 or not all(len(p) == 2 and all(c in "0123456789abcdefABCDEF" for c in p)
                                  for p in parts):
        return None
    return f"http://openowon-{parts[4].lower()}{parts[5].lower()}.local/"


def live_on_link_text(url):
    """What the Live view says on a Link's port: through the Link's USB the
    C3 keeps the meter's readings for its own page, so that page is the live
    view."""
    where = (f"Its page is the live view: {url}\n(unless you renamed it). "
             if url else "Its page is the live view. ")
    return ("This port is an OpenOWON Link. " + where +
            "The meter shows the address in Utility → WI-FI SETUP; open it on any "
            "computer or phone on the same Wi-Fi.\n\n"
            "Live view here is for meters without a Link, over the meter's own USB board.")


def flash_link(device, vid, image_path, say, run=None):
    """Write the Link's full image at 0x0 of an ESP32-C3, over the C3's own USB.
    Only an Espressif port (the C3's USB-Serial/JTAG), and esptool's
    --chip esp32c3 refuses any other chip: nothing here can reach the meter."""
    if vid != ESPRESSIF_VID:
        raise UpdateError("that port isn't an ESP32-C3's own USB (Espressif): choose the "
                          "Link's port, listed as \"(meter, OpenOWON Link)\"")
    image_path = Path(image_path)
    try:
        head = image_path.read_bytes()[:1]
    except OSError as e:
        raise UpdateError(f"can't read {image_path.name}: {e}")
    if head != b"\xe9":
        raise UpdateError(f"{image_path.name} isn't an ESP32 image")
    if run is None:
        import esptool
        run = esptool.main
    argv = ["--chip", "esp32c3", "--port", device, "--baud", "460800",
            "write-flash", "0x0", str(image_path)]
    say(f"Flashing {image_path.name} to the ESP32-C3 on {device}...")
    import contextlib
    import io
    out = io.StringIO()
    try:
        with contextlib.redirect_stdout(out):
            run(argv)
    except SystemExit as e:
        if e.code not in (0, None):
            raise UpdateError(f"esptool stopped ({e.code}): " + out.getvalue()[-300:].strip())
    except Exception as e:                                  # noqa: BLE001 (esptool's FatalError and friends)
        raise UpdateError(f"esptool: {e}")
    finally:
        for line in out.getvalue().splitlines()[-12:]:
            if line.strip():
                say(line.rstrip())
    say("Done. The Link restarts with the new firmware. Its Wi-Fi settings are erased, "
        "so it starts its own setup network (OpenOWON-Setup-…) for you to set Wi-Fi up again:")
    say("  1. On the meter: Utility → WI-FI SETUP shows that network's name, password and a QR code.")
    say("  2. Join it from your phone (scan the QR code) and keep the phone near the meter.")
    say("  3. The setup page opens (or go to http://192.168.4.1/): choose your network and its password.")
    say("  The Link then joins your network and the page is back at http://<name>.local/.")


# ---- the live view: the Link page over USB, in the browser ------------------

def web_dir():
    """The Link page: esp32/web in a clone, web/ in the packaged app."""
    return ROOT / "web" if FROZEN else HERE.parent / "esp32" / "web"


def bridge_module():
    return _load("link_bridge", "link-bridge.py")


def live_check(device):
    """(ok, why): open the port, ask whether the meter has link mode, close."""
    import serial
    try:
        port = serial.Serial(device, su.BAUD, timeout=0.05)
    except (OSError, serial.SerialException) as e:
        return False, port_error_hint(e, device)
    with port:
        port.reset_input_buffer()
        return Installer(port, say=lambda t: None).link_ready()


def make_live(device, meter=None):
    """The live view's server (not started) on the meter's port."""
    lb = bridge_module()
    return lb.LiveServer(meter or lb.SerialMeter(device), web=web_dir())


def list_ports():
    """[(device, label)], the meter's likely ports first."""
    from serial.tools import list_ports as lp
    ports = sorted(port_entry(p.vid, p.device, p.description) for p in lp.comports())
    return [(d, label) for _, d, label in ports]


def run_gui(smoke_ms=0):
    """smoke_ms: build the window, close it after that long and return
    (a check that it starts; CI runs it on the built .exe too)."""
    import tkinter as tk
    from tkinter import filedialog, messagebox, ttk

    why = tk_problem(sys.platform, tk.TkVersion)
    if why:
        print(why, file=sys.stderr)
        sys.exit(2)

    root = tk.Tk()
    root.title("OpenOWON Installer")
    root.minsize(640, 520)
    events = queue.Queue()
    state = {"busy": False, "image": None, "image_name": None, "stock": None, "live": None,
             "backup_dir": default_backup_dir()}

    def post(kind, *args):
        events.put((kind, args))

    pad = {"padx": 8, "pady": 4}
    frm = ttk.Frame(root, padding=10)
    frm.pack(fill="both", expand=True)
    frm.columnconfigure(1, weight=1)

    ttk.Label(frm, text="Port").grid(row=0, column=0, sticky="w", **pad)
    port_var = tk.StringVar()
    port_box = ttk.Combobox(frm, textvariable=port_var, state="readonly")
    port_box.grid(row=0, column=1, sticky="ew", **pad)
    ports = []

    def refresh():
        nonlocal ports
        i = port_box.current()
        current = ports[i][0] if 0 <= i < len(ports) else None
        try:
            ports = list_ports()
        except Exception as e:                  # noqa: BLE001
            ports = []
            log(f"can't list ports: {e}")
        port_box["values"] = [lbl for _, lbl in ports]
        i = choose_port(ports, current)
        if i < 0:
            port_var.set("")
        else:
            port_box.current(i)
        if current and (i < 0 or ports[i][0] != current):
            meter_var.set("Meter: not checked")
    ttk.Button(frm, text="Refresh", command=refresh).grid(row=0, column=2, **pad)

    meter_var = tk.StringVar(value="Meter: not checked")
    ttk.Label(frm, textvariable=meter_var).grid(row=1, column=1, sticky="w", **pad)
    meter_btns = ttk.Frame(frm)
    meter_btns.grid(row=1, column=2, **pad)
    ttk.Button(meter_btns, text="Check meter", command=lambda: start("identify")).pack(side="left")
    live_btn = ttk.Button(meter_btns, text="Live view", command=lambda: start("live"))
    live_btn.pack(side="left", padx=(6, 0))

    sep = lambda r: ttk.Separator(frm).grid(row=r, column=0, columnspan=3, sticky="ew", pady=6)
    sep(2)
    ttk.Label(frm, text="1. Back up calibration", font=("", 11, "bold")).grid(row=3, column=0, columnspan=2, sticky="w", **pad)
    backup_var = tk.StringVar()
    ttk.Label(frm, textvariable=backup_var, wraplength=420).grid(row=4, column=0, columnspan=2, sticky="w", **pad)
    ttk.Button(frm, text="Back up", command=lambda: start("backup")).grid(row=3, column=2, **pad)

    def pick_backup_dir():
        d = filedialog.askdirectory(initialdir=state["backup_dir"], title="Where to keep backups")
        if d:
            state["backup_dir"] = Path(d)
            show_backup()
    ttk.Button(frm, text="Folder…", command=pick_backup_dir).grid(row=4, column=2, **pad)

    def show_backup():
        b = find_backup(state["backup_dir"])
        backup_var.set(f"Latest backup: {short_path(b)}" if b else
                       f"No backup yet (they go in {short_path(state['backup_dir'])})")

    sep(5)
    ttk.Label(frm, text="2. Install OpenOWON", font=("", 11, "bold")).grid(row=6, column=0, columnspan=2, sticky="w", **pad)
    image_var = tk.StringVar(value="Image: none chosen")
    ttk.Label(frm, textvariable=image_var, wraplength=420).grid(row=7, column=0, columnspan=2, sticky="w", **pad)

    def choose_image():
        f = filedialog.askopenfilename(title="OpenOWON firmware (.bin)",
                                       filetypes=[("Firmware", "*.bin"), ("All files", "*")])
        if f:
            set_image(Path(f))

    def set_image(p, quiet=False):
        try:
            img = load_image(p)
            n = su.check_image(img, su.OUR_LIMIT)
        except (OSError, UpdateError) as e:
            if quiet:
                log(f"{p.name}: not usable: {e}")
            else:
                messagebox.showerror("Not usable", str(e))
            return
        state["image"], state["image_name"] = img, p.name
        image_var.set(f"Image: {p.name} ({len(img):,} bytes, {n} packs): checked")
    ttk.Button(frm, text="Choose…", command=choose_image).grid(row=7, column=2, **pad)
    ttk.Button(frm, text="Install", command=lambda: start("install")).grid(row=6, column=2, **pad)

    sep(8)
    ttk.Label(frm, text="Stock firmware: the way back, and Restore stock", font=("", 11, "bold")).grid(row=9, column=0, columnspan=2, sticky="w", **pad)
    ttk.Button(frm, text="Restore stock", command=lambda: start("restore")).grid(row=9, column=2, **pad)
    stock_var = tk.StringVar(value="Stock image: none chosen (needed for a first install over stock, and to restore)")
    ttk.Label(frm, textvariable=stock_var, wraplength=420).grid(row=10, column=0, columnspan=2, sticky="w", **pad)

    def set_stock(p, quiet=False):
        try:
            img = p.read_bytes()
            what = check_stock(img)
        except (OSError, UpdateError) as e:
            if quiet:
                log(f"{p.name}: not usable as stock: {e}")
            else:
                messagebox.showerror("Not a stock image", str(e))
            return
        state["stock"] = img
        stock_var.set(f"Stock image: {p.name}: {what}")

    def choose_stock():
        f = filedialog.askopenfilename(title="OWON stock firmware (e.g. XDM1041_OS_V4.9.1_20260111.bin)",
                                       filetypes=[("Firmware", "*.bin"), ("All files", "*")])
        if f:
            set_stock(Path(f))
    ttk.Button(frm, text="Choose…", command=choose_stock).grid(row=10, column=2, **pad)

    sep(11)
    ttk.Label(frm, text="3. OpenOWON Link flash (optional)", font=("", 11, "bold")).grid(row=12, column=0, columnspan=2, sticky="w", **pad)
    ttk.Button(frm, text="Flash Link…", command=lambda: start("flash_link")).grid(row=12, column=2, **pad)
    link_img = bundled_link()
    link_var = tk.StringVar(value=(
        "A hardware mod: the OpenOWON Link is an ESP32-C3 board you fit in place of the "
        "meter's USB board, so the meter is on your Wi-Fi (docs/link.md). Skip this if you "
        "haven't built one.\n\n"
        "Flash Link writes the Link's whole firmware over its own USB port: for a new Link, or "
        "one that won't start. It erases the Link's Wi-Fi settings. To update a Link that "
        "works, use its page instead (⚙ → Firmware): that keeps Wi-Fi.\n\n"
        + (f"Carries {link_img.name}." if link_img else "This installer carries no Link firmware.")))
    ttk.Label(frm, textvariable=link_var, wraplength=440, justify="left").grid(row=13, column=0, columnspan=3, sticky="w", **pad)

    attn_var = tk.StringVar()
    ttk.Label(frm, textvariable=attn_var, font=("", 14, "bold"), foreground="#b45309").grid(row=14, column=0, columnspan=3, sticky="w", **pad)
    bar = ttk.Progressbar(frm, maximum=1, value=0)
    bar.grid(row=15, column=0, columnspan=3, sticky="ew", **pad)
    logbox = tk.Text(frm, height=10, state="disabled", wrap="word")
    logbox.grid(row=16, column=0, columnspan=3, sticky="nsew", **pad)
    frm.rowconfigure(16, weight=1)

    def log(text):
        logbox.configure(state="normal")
        logbox.insert("end", text + "\n")
        logbox.see("end")
        logbox.configure(state="disabled")

    def confirm(what, action):
        state["busy"] = True                   # the other buttons wait for the prompt
        try:
            return ask_confirm(root, f"{what}\n\nThe bootloader erases the meter's application "
                               "first: OpenOWON's settings, recordings and saved readings go with it. "
                               "Calibration is never written.", action)
        finally:
            state["busy"] = False

    def start(job):
        if state["busy"]:
            return
        if job == "live" and state["live"]:          # the button says Stop live view
            srv, state["live"] = state["live"], None
            state["busy"] = True
            threading.Thread(target=lambda: post("live_stopped", False, srv.stop()), daemon=True).start()
            return
        i = port_box.current()
        if i < 0:
            messagebox.showinfo("Port", "Choose the meter's port first (Refresh to look again).")
            return
        device = ports[i][0]
        args = {}
        if job == "install":
            if state["image"] is None:
                messagebox.showinfo("Image", "Choose an OpenOWON .bin first.")
                return
            if not confirm(f"Install {state['image_name']} on the meter?", "Install"):
                return
            args = {"img": state["image"], "calibration": find_backup(state["backup_dir"]),
                    "way_back": state["stock"]}
        elif job == "restore":
            if state["stock"] is None:
                messagebox.showinfo("Stock image", "Choose the stock image first "
                                    "(XDM1041_OS_V4.9.1_20260111.bin; docs/install.md says where to get it).")
                return
            if not confirm("Put OWON's stock firmware back on the meter?", "Put stock back"):
                return
            args = {"img": state["stock"], "restore": True}
        elif job == "flash_link":
            if link_img is None:
                messagebox.showinfo("Link firmware", "This installer carries no Link image.")
                return
            if port_vid(device) != ESPRESSIF_VID:
                messagebox.showinfo("Port", "Choose the Link's own USB port: it is listed as "
                                    "\"(meter, OpenOWON Link)\". The meter itself is never flashed here.")
                return
            if not ask_confirm(root, f"Write {link_img.name} to the Link's ESP32-C3 on {device}?\n\n"
                               "• It replaces the Link's whole firmware and erases its Wi-Fi settings. "
                               "Afterwards you set Wi-Fi up again from the meter (Utility → WI-FI SETUP); "
                               "this window says how.\n"
                               "• The meter is not touched, and keeps running.\n"
                               "• Close any other program using this port first (another installer "
                               "window, a serial monitor, the live view elsewhere): two at once corrupt "
                               "the transfer.\n\n"
                               "Only updating? The page's ⚙ → Firmware keeps the Wi-Fi settings.",
                               "Flash Link"):
                return
            args = {"img": link_img}
        elif job == "live" and port_vid(device) == ESPRESSIF_VID:
            url = link_page_url(port_serial(device))
            if url is None:
                messagebox.showinfo("Live view", live_on_link_text(None))
            elif messagebox.askyesno("Live view", live_on_link_text(url) + "\n\nOpen the Link's page now?"):
                webbrowser.open(url)
            return
        state["busy"] = True
        bar.configure(value=0)
        attn_var.set("")
        if job == "live":
            threading.Thread(target=live_work, args=(device,), daemon=True).start()
            return
        threading.Thread(target=work, args=(job, device, args), daemon=True).start()

    def live_work(device):
        try:
            ok, why = live_check(device)
            if not ok:
                post("error", "live", why)
                return
            srv = make_live(device)
            post("live", srv, srv.start())
        except Exception as e:                            # noqa: BLE001
            post("error", "live", f"{type(e).__name__}: {e}")

    def work(job, device, args):
        import serial                                     # pyserial
        srv, state["live"] = state["live"], None          # one owner of the port at a time
        if srv:
            freed = srv.stop()
            post("live_stopped", True, freed)     # True: this job carries on
            if not freed:                          # never two owners of the port
                post("error", job, "the live view is still letting go of the meter's "
                                   "port: wait a few seconds and try again")
                return
        if job == "flash_link":                    # esptool opens the port itself
            try:
                flash_link(device, port_vid(device), args["img"], lambda t: post("log", t))
                post("done", job)
            except UpdateError as e:
                post("error", job, str(e))
            except Exception as e:                 # noqa: BLE001
                post("error", job, f"{type(e).__name__}: {e}")
            return
        try:
            try:
                port = serial.Serial(device, su.BAUD, timeout=0.05)
            except (OSError, serial.SerialException) as e:
                raise UpdateError(port_error_hint(e, device))
            with port:
                port.reset_input_buffer()
                ins = Installer(port, say=lambda t: post("log", t),
                                progress=lambda i, n: post("progress", i, n),
                                attention=lambda t: post("attention", t))
                if job == "identify":
                    kind, idn = ins.identify()
                    post("meter", describe_meter(kind, idn))
                elif job == "backup":
                    ins.backup(state["backup_dir"])
                    post("backup")
                else:
                    ins.install(**args)
            post("done", job)
        except (UpdateError, ValueError, OSError) as e:
            post("error", job, str(e))
        except Exception as e:                            # noqa: BLE001
            post("error", job, f"{type(e).__name__}: {e}")

    def pump():
        try:
            while True:
                kind, args = events.get_nowait()
                if kind == "log":
                    log(args[0])
                elif kind == "attention":
                    attn_var.set(args[0])
                    log(args[0])
                elif kind == "progress":
                    i, n = args
                    bar.configure(maximum=n, value=i)
                elif kind == "meter":
                    meter_var.set(f"Meter: {args[0]}")
                elif kind == "backup":
                    show_backup()
                elif kind == "live":
                    srv, url = args
                    state["live"], state["busy"] = srv, False
                    live_btn.configure(text="Stop live view")
                    meter_var.set("Meter: live view running")
                    log(f"Live view: {url} (opened in your browser; Stop live view, or any "
                        "other button, hands the port back)")
                    webbrowser.open(url)
                elif kind == "live_stopped":
                    another_job, freed = args
                    live_btn.configure(text="Live view")
                    if not another_job:
                        state["busy"] = False
                    log("Live view stopped: the meter's port is free" if freed else
                        "Live view is still closing the port; give it a few seconds")
                elif kind == "done":
                    state["busy"] = False
                    if args[0] in ("install", "restore"):
                        messagebox.showinfo("Done", "Installed. The meter is starting the new firmware.")
                    elif args[0] == "flash_link":
                        messagebox.showinfo("Done", "The Link is flashed and restarting.")
                elif kind == "error":
                    state["busy"] = False
                    attn_var.set("")
                    log(f"ERROR: {args[1]}")
                    hint = ("\n\nNothing is lost: the bootloader is untouched. Switch the "
                            "meter off and try again." if args[0] in ("install", "restore") else "")
                    messagebox.showerror("Stopped", args[1] + hint)
        except queue.Empty:
            pass
        root.after(100, pump)

    def closing():
        srv, state["live"] = state["live"], None
        if srv:                               # release the meter before going
            srv.stop()
            state["busy"] = False
        if state["busy"] and not messagebox.askyesno(
                "Busy", "An operation is running. Quit anyway? (An interrupted install "
                        "can be run again: the bootloader stays.)"):
            return
        root.destroy()

    root.protocol("WM_DELETE_WINDOW", closing)

    def callback_error(exc, val, tb):        # never fail silently (no console in the app)
        import traceback
        log("".join(traceback.format_exception(exc, val, tb)))
        messagebox.showerror("Something went wrong", f"{exc.__name__}: {val}\n\nDetails are in the log.")
    root.report_callback_exception = callback_error
    refresh()
    show_backup()
    b = bundled_openowon()
    if b:
        set_image(b, quiet=True)
    repo_stock = ROOT / "firmware" / STOCK_NAME       # running from a clone: it's there
    if not FROZEN and repo_stock.exists():
        set_stock(repo_stock, quiet=True)
    log("Back up first, then Install. For a first install over stock, and to restore "
        "stock, choose OWON's stock image too.")
    pump()
    if smoke_ms:
        root.after(smoke_ms, root.destroy)
    root.mainloop()
    if smoke_ms:
        print(f"bundled image: {state['image_name']}")
        print(f"stock image: {'chosen' if state['stock'] else 'none (the user chooses it)'}")
        print(f"live view: page {'found' if (web_dir() / 'index.html').is_file() else 'MISSING'}, "
              f"bridge {'found' if hasattr(bridge_module(), 'LiveServer') else 'MISSING'}")
        try:                                  # and it runs: serve the page on localhost, fetch it
            lb = bridge_module()
            m = lb.SimMeter()
            m.close = lambda: None
            srv = make_live(None, meter=m)
            page = urllib.request.urlopen(srv.start(), timeout=5).read()
            srv.stop()
            if b"OpenOWON Link" not in page:
                raise RuntimeError("wrong page")
            print("live view: served the page")
        except Exception as e:                # noqa: BLE001
            print(f"live view: FAILED {type(e).__name__}: {e}")
            sys.exit(3)                       # CI on Windows sees only the exit code
        print(f"link image: {link_img.name if link_img else 'none'}")
        try:
            import esptool
            print(f"esptool: {esptool.__version__}")
        except Exception as e:                # noqa: BLE001
            print(f"esptool: MISSING {type(e).__name__}: {e}")
            if FROZEN:
                sys.exit(4)                   # the packaged app must carry it
        print("installer window ok")


if __name__ == "__main__":
    run_gui(smoke_ms=3000 if "--smoke" in sys.argv[1:] else 0)
