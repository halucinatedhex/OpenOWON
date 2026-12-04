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
  - you type INSTALL before anything is written.
"""
import hashlib
import importlib.util
import queue
import re
import struct  # noqa: F401  (bundled for serial-update.py)
import sys
import threading
import time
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
        got = self._collect(timeout, lambda g: su.ours(g) or
                            any(b"," in ln for ln in g.split(b"\n")[:-1]))
        line = next((ln.strip() for ln in got.split(b"\n") if b"," in ln), b"")
        text = line.decode("ascii", "replace")
        if su.ours(got):
            return "openowon", text
        return ("stock", text) if line else ("none", "")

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


def ask_phrase(parent, message, phrase):
    """A modal prompt: True only if `phrase` is typed and OK pressed. Our own
    rather than tkinter.simpledialog, which fails on Tk 9 under macOS
    (it calls ::tk::unsupported::MacWindowStyle, gone in Tk 9)."""
    import tkinter as tk
    from tkinter import ttk
    d = tk.Toplevel(parent)
    d.title("Confirm")
    if parent.winfo_viewable():
        d.transient(parent)
    result = {"ok": False}
    body = ttk.Frame(d, padding=12)
    body.pack(fill="both", expand=True)
    ttk.Label(body, text=f"{message}\n\nType {phrase} to continue:", wraplength=380,
              justify="left").pack(anchor="w")
    d.entry = ttk.Entry(body, width=24)
    d.entry.pack(anchor="w", pady=8)
    row = ttk.Frame(body)
    row.pack(anchor="e")

    def ok(*_):
        result["ok"] = d.entry.get().strip() == phrase
        d.destroy()

    def cancel(*_):
        d.destroy()
    d.ok = ttk.Button(row, text="OK", command=ok, default="active")
    d.cancel = ttk.Button(row, text="Cancel", command=cancel)
    d.cancel.pack(side="right", padx=4)
    d.ok.pack(side="right")
    d.bind("<Return>", ok)
    d.bind("<Escape>", cancel)
    d.protocol("WM_DELETE_WINDOW", cancel)
    d.update_idletasks()
    if parent.winfo_viewable():
        x = parent.winfo_rootx() + (parent.winfo_width() - d.winfo_reqwidth()) // 2
        y = parent.winfo_rooty() + 80
        d.geometry(f"+{max(x, 0)}+{max(y, 0)}")
    d.deiconify()
    d.lift()
    d.entry.focus_set()
    # No grab_set: on macOS (Tk 9) a grabbed dialog ignored clicks on OK
    # while typing still reached it (owner, 2026-12-04). The window's own
    # buttons are held off by the caller instead.
    d.wait_window()
    return result["ok"]


def list_ports():
    """[(device, label)], CH340s (the meter's USB chip) first."""
    from serial.tools import list_ports as lp
    ports = list(lp.comports())
    ports.sort(key=lambda p: (p.vid != CH340_VID, p.device))
    return [(p.device, f"{p.device}  {p.description}" +
             ("  (meter?)" if p.vid == CH340_VID else "")) for p in ports]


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
    state = {"busy": False, "image": None, "image_name": None, "stock": None,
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
    ttk.Button(frm, text="Check meter", command=lambda: start("identify")).grid(row=1, column=2, **pad)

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

    attn_var = tk.StringVar()
    ttk.Label(frm, textvariable=attn_var, font=("", 14, "bold"), foreground="#b45309").grid(row=11, column=0, columnspan=3, sticky="w", **pad)
    bar = ttk.Progressbar(frm, maximum=1, value=0)
    bar.grid(row=12, column=0, columnspan=3, sticky="ew", **pad)
    logbox = tk.Text(frm, height=10, state="disabled", wrap="word")
    logbox.grid(row=13, column=0, columnspan=3, sticky="nsew", **pad)
    frm.rowconfigure(13, weight=1)

    def log(text):
        logbox.configure(state="normal")
        logbox.insert("end", text + "\n")
        logbox.see("end")
        logbox.configure(state="disabled")

    def confirm(what):
        state["busy"] = True                   # the other buttons wait for the prompt
        try:
            return ask_phrase(root, f"{what}\n\nThe bootloader erases the meter's application "
                                "first: OpenOWON's settings and recordings go with it. "
                                "Calibration is never written.", "INSTALL")
        finally:
            state["busy"] = False

    def start(job):
        if state["busy"]:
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
            if not confirm(f"Install {state['image_name']}?"):
                return
            args = {"img": state["image"], "calibration": find_backup(state["backup_dir"]),
                    "way_back": state["stock"]}
        elif job == "restore":
            if state["stock"] is None:
                messagebox.showinfo("Stock image", "Choose the stock image first "
                                    "(XDM1041_OS_V4.9.1_20260111.bin; docs/install.md says where to get it).")
                return
            if not confirm("Put OWON's stock firmware back?"):
                return
            args = {"img": state["stock"], "restore": True}
        state["busy"] = True
        bar.configure(value=0)
        attn_var.set("")
        threading.Thread(target=work, args=(job, device, args), daemon=True).start()

    def work(job, device, args):
        import serial                                     # pyserial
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
                elif kind == "done":
                    state["busy"] = False
                    if args[0] in ("install", "restore"):
                        messagebox.showinfo("Done", "Installed. The meter is starting the new firmware.")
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
        print("installer window ok")


if __name__ == "__main__":
    run_gui(smoke_ms=3000 if "--smoke" in sys.argv[1:] else 0)
