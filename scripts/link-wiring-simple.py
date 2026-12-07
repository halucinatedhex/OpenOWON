#!/usr/bin/env python3
"""
The Link's wiring at a glance (docs/link-wiring-simple.svg): the meter's
5-wire cable to an ESP32-C3 Super Mini, top view, with one extra part, the
diode. The pin order is the Super Mini's component side, USB-C at the top
(left 5,6,7,8,9,10,20,21; right 5V,G,3.3,4,3,2,1,0), checked against the
owner's board on 2026-12-06. The detailed schematic is scripts/link-wiring.py.
    python3 scripts/link-wiring-simple.py docs/link-wiring-simple.svg
"""
import sys

W, H = 780, 560
INK, MUTED, BG = "#1f2328", "#6e7781", "#ffffff"
BOARD, PAD, SILK = "#1d2430", "#d4a72c", "#e6edf3"
C5V, CGND, CTX, CRX = "#cf222e", "#24292f", "#0969da", "#1a7f37"
out = []
add = out.append

def text(x, y, s, anchor="start", size=13, weight=400, fill=INK, family=None):
    f = f' font-family="{family}"' if family else ""
    add(f'<text x="{x}" y="{y}" text-anchor="{anchor}" font-size="{size}" font-weight="{weight}" fill="{fill}"{f}>{s}</text>')

def wire(pts, color, w=3, dash=None):
    d = " ".join(f"{x},{y}" for x, y in pts)
    da = f' stroke-dasharray="{dash}"' if dash else ""
    add(f'<polyline points="{d}" fill="none" stroke="{color}" stroke-width="{w}" stroke-linejoin="round" stroke-linecap="round"{da}/>')

# ---- the Super Mini, top view -------------------------------------------------
bx, by, bw, bh = 420, 130, 190, 300                 # board
pitch = 32
pin_y = [by + 42 + i * pitch for i in range(8)]
left_x, right_x = bx + 20, bx + bw - 20
left = ["5", "6", "7", "8", "9", "10", "20", "21"]
right = ["5V", "G", "3.3", "4", "3", "2", "1", "0"]
used = {("L", 1): CTX, ("L", 2): CRX, ("R", 0): C5V, ("R", 1): "#adbac7"}   # GND's ring light: the board is dark

add(f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {W} {H}" role="img" '
    'aria-label="Wiring of the OpenOWON Link: the meter\'s 5-wire cable to an ESP32-C3 Super Mini (top view, USB-C up). '
    'Meter TX to GPIO6, meter RX to GPIO7, meter GND to G, meter 5V through a Schottky diode to 5V. VDC is not connected." '
    'font-family="-apple-system, Segoe UI, Helvetica, Arial, sans-serif">')
add(f'<rect width="{W}" height="{H}" fill="{BG}"/>')

add(f'<rect x="{bx}" y="{by}" width="{bw}" height="{bh}" rx="10" fill="{BOARD}"/>')
# The USB-C receptacle: seen from the top its metal shell sits on the board,
# overhanging the top edge, between the two pin columns (as on the board).
ux, uw, uy, uh = bx + bw / 2 - 36, 72, by - 14, 92
add(f'<rect x="{ux}" y="{uy}" width="{uw}" height="{uh}" rx="9" fill="#d0d7de" stroke="#6e7781" stroke-width="1.5"/>')
add(f'<rect x="{ux + 5}" y="{uy + 5}" width="{uw - 10}" height="{uh - 10}" rx="6" fill="none" stroke="#afb8c1" stroke-width="1"/>')
add(f'<rect x="{ux + 14}" y="{uy + 2}" width="{uw - 28}" height="7" rx="3.5" fill="#57606a"/>')   # the opening, at the edge
text(ux + uw / 2, uy + uh - 12, "USB-C", "middle", 10, 600, "#57606a")
# the chip and the antenna, for orientation
add(f'<rect x="{bx + bw/2 - 26}" y="{by + 150}" width="52" height="52" rx="4" fill="#323c4a" transform="rotate(45 {bx + bw/2} {by + 176})"/>')
add(f'<rect x="{bx + bw/2 - 30}" y="{by + bh - 34}" width="60" height="16" rx="3" fill="#b42318" opacity=".85"/>')
for i in range(8):
    for side, x, names in (("L", left_x, left), ("R", right_x, right)):
        col = used.get((side, i))
        y = pin_y[i]
        add(f'<circle cx="{x}" cy="{y}" r="9" fill="{PAD}"/>')
        add(f'<circle cx="{x}" cy="{y}" r="4" fill="{BOARD}"/>')
        if col:
            add(f'<circle cx="{x}" cy="{y}" r="12.5" fill="none" stroke="{col}" stroke-width="3"/>')
        lx = x + 20 if side == "L" else x - 20
        text(lx, y + 4, names[i], "start" if side == "L" else "end", 12, 700 if col else 400, SILK if col else "#8c959f")
text(bx + bw / 2, by + bh + 26, "ESP32-C3 Super Mini", "middle", 13, 700)
text(bx + bw / 2, by + bh + 42, "top view: components up, USB-C at the top", "middle", 11, 400, MUTED)

# ---- the meter's cable ---------------------------------------------------------
cx, cw = 110, 60
rows = {"5V": pin_y[0] - 70, "TX": pin_y[1], "RX": pin_y[2], "GND": pin_y[4], "VDC": pin_y[6]}
top, bot = rows["5V"] - 26, rows["VDC"] + 26
add(f'<rect x="{cx}" y="{top}" width="{cw}" height="{bot - top}" rx="6" fill="#f6f8fa" stroke="{INK}" stroke-width="1.6"/>')
for name, y in rows.items():
    add(f'<rect x="{cx + cw - 16}" y="{y - 7}" width="14" height="14" rx="2" fill="{PAD}"/>')
    text(cx + 8, y + 4, name, "start", 12, 700)
text(cx + cw / 2, top - 30, "Meter cable", "middle", 13, 700)
text(cx + cw / 2, top - 14, "from CO2, 5 pins", "middle", 11, 400, MUTED)
text(cx + cw / 2, bot + 20, "plug order on the board:", "middle", 10.5, 400, MUTED)
text(cx + cw / 2, bot + 34, "VDC · GND · RX · TX · 5V", "middle", 10.5, 600, MUTED)

xo = cx + cw          # wires leave the connector here
# meter TX -> GPIO6 (the C3 receives on GPIO6)
wire([(xo, rows["TX"]), (left_x - 12, rows["TX"])], CTX)
text((xo + left_x) / 2, rows["TX"] - 8, "meter TX  →  GPIO6", "middle", 12, 600, CTX)
# GPIO7 -> meter RX
wire([(xo, rows["RX"]), (left_x - 12, rows["RX"])], CRX)
text((xo + left_x) / 2, rows["RX"] + 20, "meter RX  ←  GPIO7", "middle", 12, 600, CRX)
# 5V over the top through D1 to the 5V pin
ytop = rows["5V"]
xr = bx + bw + 46
dx0, dx1 = 250, 290    # diode body
wire([(xo, ytop), (dx0, ytop)], C5V)
add(f'<polygon points="{dx0},{ytop - 12} {dx0},{ytop + 12} {dx1 - 6},{ytop}" fill="{C5V}"/>')
add(f'<line x1="{dx1 - 4}" y1="{ytop - 13}" x2="{dx1 - 4}" y2="{ytop + 13}" stroke="{C5V}" stroke-width="4"/>')
wire([(dx1 - 4, ytop), (xr, ytop), (xr, pin_y[0]), (right_x + 12, pin_y[0])], C5V)
text((dx0 + dx1) / 2 - 3, ytop - 22, "Schottky diode", "middle", 12, 700, C5V)
text((dx0 + dx1) / 2 - 3, ytop + 30, "1N5819 or SS14, band toward the C3", "middle", 11, 400, MUTED)
# GND under the bottom to G
ybot = by + bh + 78
wire([(xo, rows["GND"]), (xo + 60, rows["GND"]), (xo + 60, ybot), (xr + 18, ybot), (xr + 18, pin_y[1]), (right_x + 12, pin_y[1])], CGND)
text((xo + 60 + xr + 18) / 2, ybot - 8, "GND  →  G", "middle", 12, 600, CGND)
# VDC: not connected (out of the cable's left side, clear of the wires)
wire([(cx, rows["VDC"]), (cx - 26, rows["VDC"])], MUTED, 2, "4 4")
text(cx - 32, rows["VDC"] - 2, "VDC:", "end", 12, 600, MUTED)
text(cx - 32, rows["VDC"] + 13, "not connected", "end", 11, 400, MUTED)

add("</svg>")
open(sys.argv[1], "w").write("\n".join(out) + "\n")
