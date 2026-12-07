#!/usr/bin/env python3
"""
OpenOWON Link schematic (docs/link-wiring.svg): the ESP32-C3 replaces the
meter's USB board.

    python3 scripts/link-wiring.py page.svg docs/link-wiring.svg

The original 5-wire cable from the main board's CO2 plugs into an XH header
next to the C3. The C3's own USB-C goes out through the case hole, so the
computer talks to the C3, which bridges to the meter. Writes two variants:
theme-following (for a page) and fixed colours (for the repo).
"""
import sys

W, H = 980, 560
out = []


def add(s):
    out.append(s)


def wire(*pts, acc=False, w=1.8):
    d = " ".join(f"{x},{y}" for x, y in pts)
    add(f'<polyline points="{d}" fill="none" stroke="{ACC if acc else INK}" stroke-width="{w}"/>')


def dot(x, y, acc=False):
    add(f'<circle cx="{x}" cy="{y}" r="4" fill="{ACC if acc else INK}"/>')


def text(x, y, s, anchor="start", size=13, weight=400, acc=False, muted=False):
    fill = ACC if acc else (MUTED if muted else INK)
    add(f'<text x="{x}" y="{y}" text-anchor="{anchor}" font-size="{size}" font-weight="{weight}" fill="{fill}">{s}</text>')


def diode_right(x0, x1, y, name, val):
    """Anode at x0, cathode at x1: current flows left to right."""
    cx = (x0 + x1) / 2
    wire((x0, y), (cx - 10, y))
    add(f'<polygon points="{cx-10},{y-10} {cx-10},{y+10} {cx+8},{y}" fill="none" stroke="{INK}" stroke-width="1.8"/>')
    add(f'<line x1="{cx+8}" y1="{y-10}" x2="{cx+8}" y2="{y+10}" stroke="{INK}" stroke-width="2.4"/>')
    wire((cx + 8, y), (x1, y))
    text(cx, y - 18, name, "middle", 12, 600)
    text(cx, y + 28, val, "middle", 11, muted=True)


def build(ink, acc, muted, bg):
    global INK, ACC, MUTED
    INK, ACC, MUTED = ink, acc, muted
    out.clear()
    add(f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {W} {H}" role="img" '
        'aria-label="OpenOWON Link schematic: the ESP32-C3 replaces the meter\'s USB board. The original cable from the '
        'main board\'s CO2 plugs into J1. The C3 runs from the meter\'s 5V through Schottky diode D1; GND is shared; the '
        'GD32\'s TX goes straight to GPIO6 and GPIO7 straight to the GD32\'s RX; VDC is not connected. GPIO10 goes to the '
        'reset pin of debug header CO5. The C3\'s own USB-C goes out through the case hole to the computer." '
        'font-family="ui-sans-serif, system-ui, -apple-system, Segoe UI, Helvetica, Arial, sans-serif">')
    if bg:
        add(f'<rect width="{W}" height="{H}" fill="{bg}"/>')

    # J1: the header the original cable plugs into (pins keep CO2's labels)
    ys = {"VDC": 120, "GND": 190, "RX": 260, "TX": 330, "5V": 420}
    jx0, jx1, jin = 20, 200, 222
    add(f'<rect x="{jx0}" y="{ys["VDC"]-30}" width="{jx1-jx0}" height="{ys["5V"]-ys["VDC"]+60}" rx="4" fill="none" stroke="{INK}" stroke-width="1.8"/>')
    text(jx0, ys["VDC"] - 44, "J1  XH 5-pin header", "start", 13, 700)
    text(jx0, ys["VDC"] - 62, "the original cable from CO2 plugs in here", "start", 11, muted=True)
    for i, (name, y) in enumerate(ys.items(), 1):
        wire((jx1, y), (jin, y))
        text(jx0 + 12, y + 4, f'<tspan font-weight="700">{i}</tspan>  {name}', "start", 13)

    # U1
    ux0, ux1, uy0, uy1 = 470, 690, 230, 470
    add(f'<rect x="{ux0}" y="{uy0}" width="{ux1-ux0}" height="{uy1-uy0}" rx="6" fill="none" stroke="{INK}" stroke-width="2.2"/>')
    text((ux0 + ux1) / 2, 372, "U1", "middle", 15, 700)
    text((ux0 + ux1) / 2, 392, "ESP32-C3 Super Mini", "middle", 13, 600)
    text(ux0 + 10, ys["RX"] + 4, "GPIO7", "start", 12, 600); text(ux0 + 10, ys["RX"] + 19, "U1 TX", "start", 11, muted=True)
    text(ux0 + 10, ys["TX"] + 4, "GPIO6", "start", 12, 600); text(ux0 + 10, ys["TX"] + 19, "U1 RX", "start", 11, muted=True)
    text(ux0 + 10, ys["5V"] + 4, "5V", "start", 12, 600)
    text(560, uy0 + 18, "GND", "middle", 12, 600)
    text(630, uy1 - 10, "GPIO10", "middle", 12, 600)

    # VDC: not connected
    xm = 262
    wire((jin, ys["VDC"]), (xm, ys["VDC"]))
    add(f'<path d="M{xm-7},{ys["VDC"]-7} L{xm+7},{ys["VDC"]+7} M{xm-7},{ys["VDC"]+7} L{xm+7},{ys["VDC"]-7}" stroke="{INK}" stroke-width="2.2"/>')
    text(xm + 16, ys["VDC"] + 4, "not connected (it powered the old USB board)", "start", 12, muted=True)

    # GND: J1 to the C3
    wire((jin, ys["GND"]), (560, ys["GND"]), (560, uy0))

    # the serial lines, direct
    wire((jin, ys["RX"]), (ux0, ys["RX"]))
    text(345, ys["RX"] - 10, "to the GD32's RX (PA10)", "middle", 11, muted=True)
    text(345, ys["RX"] + 20, "its own pull-up holds it idle", "middle", 11, muted=True)
    wire((jin, ys["TX"]), (ux0, ys["TX"]))
    text(345, ys["TX"] - 10, "from the GD32's TX (PA9), 2.85 V", "middle", 11, muted=True)

    # 5V through D1
    text(290, ys["5V"] - 10, "4.5 V, off with the meter", "middle", 11, muted=True)
    diode_right(jin + 120, ux0, ys["5V"], "D1", "1N5819 / SS14")
    wire((jin, ys["5V"]), (jin + 120, ys["5V"]))

    # USB-C out through the case hole
    px0, py0 = ux1, 296
    add(f'<rect x="{px0}" y="{py0}" width="44" height="48" rx="8" fill="none" stroke="{ACC}" stroke-width="2.2"/>')
    text(px0 + 22, py0 + 29, "USB-C", "middle", 10, 700, acc=True)
    wire((px0 + 44, py0 + 24), (W - 36, py0 + 24), acc=True, w=2.4)
    add(f'<polygon points="{W-36},{py0+16} {W-20},{py0+24} {W-36},{py0+32}" fill="{ACC}"/>')
    text(W - 20, py0 + 8, "computer", "end", 12, 700, acc=True)
    text(px0 + 58, py0 + 50, "through the case hole", "start", 12, 700, acc=True)
    text(px0 + 58, py0 + 68, "meter data, bridged by the C3,", "start", 11, muted=True)
    text(px0 + 58, py0 + 84, "and the C3's own updates", "start", 11, muted=True)

    # GPIO10 -> CO5 RST
    wire((630, uy1), (630, 515), (760, 515))
    add(f'<rect x="760" y="501" width="100" height="28" rx="4" fill="none" stroke="{INK}" stroke-width="1.8"/>')
    text(810, 520, "CO5 RST", "middle", 12, 600)
    text(810, 493, "J2  one wire", "middle", 12, 700)
    text(640, 500, "open drain", "start", 11, muted=True)

    add('</svg>')
    return "\n".join(out)


if __name__ == "__main__":
    page_svg = build("currentColor", "var(--accent)", "var(--muted)", None)
    repo_svg = build("#1b1f24", "#1d4ed8", "#5b6270", "#ffffff")
    open(sys.argv[1], "w").write(page_svg)
    open(sys.argv[2], "w").write(repo_svg)
