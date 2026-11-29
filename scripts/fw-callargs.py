#!/usr/bin/env python3
"""
Recover the constant arguments of every call to a known function, straight
from the image: no Ghidra, no objdump. Used to compare stock builds for
hardware differences (pin map, panel commands) without decompiling each one.

    scripts/fw-callargs.py <image.bin> <symbols.sym> gpio      # GPIO_Init pin map
    scripts/fw-callargs.py <image.bin> <symbols.sym> lcd       # lcd_cmd / lcd_data stream
    scripts/fw-callargs.py <image.bin> <symbols.sym> call <name> [nargs]

How: a capstone linear sweep (Thumb), then a small forward emulation of
r0-r12 and the stack frame between function prologues: immediate moves,
PC-relative literal loads, register copies, simple ALU with immediates, and
stores/loads to [sp, #imm]. At each BL to the target, the argument registers
(and for GPIO_Init the 4-byte init struct r1 points at) are read out. Anything
the emulation cannot pin down prints as '?', never as a guess.

SPL GPIO_InitTypeDef is {uint16 pin; uint8 speed; uint8 mode}.

Needs capstone (`pip install capstone`). Reads only image files.
"""
import argparse, re, struct, sys

try:
    import capstone
    from capstone import arm as A
except ImportError:
    sys.exit("needs capstone: pip install capstone")

BASE = 0x08002800
MODE = {0x00: "AIN", 0x04: "IN_FLOAT", 0x28: "IPD", 0x48: "IPU",
        0x10: "OUT_PP", 0x14: "OUT_OD", 0x18: "AF_PP", 0x1C: "AF_OD"}
SPEED = {1: "10MHz", 2: "2MHz", 3: "50MHz"}
PORT = {0x40010800: "A", 0x40010C00: "B", 0x40011000: "C",
        0x40011400: "D", 0x40011800: "E"}


def load_syms(path):
    syms = {}
    for line in open(path):
        m = re.match(r"\s*(0x[0-9A-Fa-f]+)\s+(\S+)", line)
        if m:
            syms[m.group(2)] = int(m.group(1), 16) & ~1
    return syms


class Sweep:
    def __init__(self, img, base):
        self.img, self.base = img, base
        md = capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_THUMB)
        md.detail = True
        md.skipdata = True
        self.insns = list(md.disasm(img, base))

    def word(self, addr):
        o = addr - self.base
        if 0 <= o and o + 4 <= len(self.img):
            return struct.unpack_from("<I", self.img, o)[0]
        return None


def reg(i, op):
    return i.reg_name(op.reg) if op.type == A.ARM_OP_REG else None


def emulate(sw, targets, on_call):
    """Walk the sweep; call on_call(insn, target_name, regs, stack) at each BL."""
    regs, stack = {}, {}
    saved = {}            # branch target -> state at the branch
    dead = False          # previous instruction never falls through

    def merge(a, b):
        return {k: v for k, v in a.items() if b.get(k) == v}

    for i in sw.insns:
        if i.id == 0 or i.mnemonic.startswith("."):      # skipdata
            dead = True
            continue
        m, ops = i.mnemonic, i.operands
        if i.address in saved:
            r2, s2 = saved.pop(i.address)
            if dead:
                regs, stack = dict(r2), dict(s2)
            else:
                regs, stack = merge(regs, r2), merge(stack, s2)
        elif dead:
            regs, stack = {}, {}
        dead = False
        if m.startswith("push") and any(reg(i, o) == "lr" for o in ops):
            regs, stack = {}, {}                          # new function
            continue
        if (m.startswith("b") and m not in ("bl", "blx", "bic", "bics", "bfi", "bfc")
                and ops and ops[0].type == A.ARM_OP_IMM) or m in ("cbz", "cbnz"):
            t = ops[-1].imm
            if t > i.address:
                if t in saved:
                    saved[t] = (merge(saved[t][0], regs), merge(saved[t][1], stack))
                else:
                    saved[t] = (dict(regs), dict(stack))
            if m in ("b", "b.w"):
                dead = True
            continue
        names = [reg(i, o) for o in ops]
        if m == "bx" or (m.split(".")[0] in ("pop", "ldm") and "pc" in names):
            dead = True
            continue
        if m in ("bl", "blx") and ops and ops[0].type == A.ARM_OP_IMM:
            t = ops[0].imm & ~1
            if t in targets:
                on_call(i, targets[t], dict(regs), dict(stack))
            for r in ("r0", "r1", "r2", "r3", "r12"):
                regs.pop(r, None)
            continue
        if not ops:
            continue
        d = reg(i, ops[0])
        try:
            if m in ("movs", "mov", "mov.w", "movw") and len(ops) == 2:
                if ops[1].type == A.ARM_OP_IMM:
                    regs[d] = ops[1].imm & 0xFFFFFFFF
                elif ops[1].type == A.ARM_OP_REG:
                    s = reg(i, ops[1])
                    if s == "sp":
                        regs[d] = ("sp", 0)
                    elif s in regs:
                        regs[d] = regs[s]
                    else:
                        regs.pop(d, None)
                continue
            if m == "movt" and isinstance(regs.get(d), int):
                regs[d] = (regs[d] & 0xFFFF) | ((ops[1].imm & 0xFFFF) << 16)
                continue
            if m.startswith("ldr") and len(ops) == 2 and ops[1].type == A.ARM_OP_MEM:
                mem = ops[1].mem
                bn = i.reg_name(mem.base) if mem.base else None
                if bn == "pc":
                    a = ((i.address + 4) & ~3) + mem.disp
                    v = sw.word(a)
                    if m in ("ldrb", "ldrb.w"):
                        v = v & 0xFF if v is not None else None
                    elif m in ("ldrh", "ldrh.w"):
                        v = v & 0xFFFF if v is not None else None
                    if v is None:
                        regs.pop(d, None)
                    else:
                        regs[d] = v
                    continue
                if bn == "sp" and mem.index == 0:
                    n = {"ldrb": 1, "ldrh": 2}.get(m.split(".")[0], 4)
                    bs = [stack.get(mem.disp + k) for k in range(n)]
                    if None in bs:
                        regs.pop(d, None)
                    else:
                        regs[d] = int.from_bytes(bytes(bs), "little")
                    continue
                regs.pop(d, None)
                continue
            if m.startswith("str") and len(ops) == 2 and ops[1].type == A.ARM_OP_MEM:
                mem = ops[1].mem
                bn = i.reg_name(mem.base) if mem.base else None
                n = {"strb": 1, "strh": 2}.get(m.split(".")[0], 4)
                if bn == "sp" and mem.index == 0:
                    v = regs.get(d)
                    for k in range(n):
                        if isinstance(v, int):
                            stack[mem.disp + k] = (v >> (8 * k)) & 0xFF
                        else:
                            stack.pop(mem.disp + k, None)
                continue
            if m.startswith("strd") or m.startswith("stm") or m.startswith("pop"):
                continue
            if m in ("add", "adds", "add.w", "addw") and len(ops) == 3 \
                    and reg(i, ops[1]) == "sp" and ops[2].type == A.ARM_OP_IMM:
                regs[d] = ("sp", ops[2].imm)
                continue
            if m in ("add", "adds", "add.w", "sub", "subs", "sub.w", "orr", "orrs",
                     "orr.w", "lsl", "lsls", "lsl.w", "and", "ands", "bic", "bics",
                     "asr", "asrs", "asr.w", "lsr", "lsrs", "lsr.w") \
                    and ops[-1].type == A.ARM_OP_IMM:
                src = reg(i, ops[1]) if len(ops) == 3 else d
                v, k = regs.get(src), ops[-1].imm
                if isinstance(v, int):
                    op = m.split(".")[0]
                    op = op[:-1] if op.endswith("s") and op != "bics" else op
                    op = "bic" if op == "bics" else op
                    sv = v - (1 << 32) if v & 0x80000000 else v
                    v = {"add": v + k, "sub": v - k, "orr": v | k, "lsl": v << k,
                         "and": v & k, "bic": v & ~k, "lsr": v >> k,
                         "asr": sv >> k}[op] & 0xFFFFFFFF
                    regs[d] = v
                else:
                    regs.pop(d, None)
                continue
        except Exception:
            pass
        # Anything else writing a register makes it unknown.
        if d and d not in ("sp", "pc") and ops[0].access & capstone.CS_AC_WRITE:
            regs.pop(d, None)


def fmt(v):
    return "?" if not isinstance(v, int) else hex(v)


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("image")
    ap.add_argument("syms")
    ap.add_argument("what", choices=["gpio", "lcd", "call"])
    ap.add_argument("name", nargs="?")
    ap.add_argument("nargs", nargs="?", type=int, default=2)
    ap.add_argument("--base", type=lambda s: int(s, 0), default=BASE)
    ap.add_argument("--summary", action="store_true", help="gpio: per-pin modes")
    a = ap.parse_args()

    img = open(a.image, "rb").read()
    syms = load_syms(a.syms)
    sw = Sweep(img, a.base)

    if a.what == "gpio":
        rows = []

        def cb(i, name, regs, stack):
            port, p = regs.get("r0"), regs.get("r1")
            pins = speed = mode = "?"
            if isinstance(p, tuple):
                b = [stack.get(p[1] + k) for k in range(4)]
                if None not in b[:2]:
                    pin = b[0] | b[1] << 8
                    pins = ",".join(str(k) for k in range(16) if pin >> k & 1)
                if b[2] is not None:
                    speed = SPEED.get(b[2], str(b[2]))
                if b[3] is not None:
                    mode = MODE.get(b[3], hex(b[3]))
                    if b[3] & 0x10 == 0:
                        speed = "-"                   # inputs ignore speed
            rows.append((i.address, PORT.get(port, fmt(port)), pins, speed, mode))
        emulate(sw, {syms["stock_GPIO_Init"]: "GPIO_Init"}, cb)
        for r in rows:
            print("0x%08x  P%-2s pins %-20s %-6s %s" % r)
        if a.summary:
            pm = {}
            for _, port, pins, speed, mode in rows:
                for p in pins.split(","):
                    pm.setdefault("P%s%s" % (port, p), set()).add(mode)
            print("\nsummary:")
            key = lambda k: (k[1], int(k[2:]) if k[2:].isdigit() else 99)
            for k in sorted(pm, key=key):
                print("  %-5s %s" % (k, "/".join(sorted(pm[k]))))

    elif a.what == "lcd":
        t = {syms[n]: n.replace("stock_", "") for n in ("stock_lcd_cmd", "stock_lcd_data")
             if n in syms}

        def cb(i, name, regs, stack):
            print("0x%08x  %-9s %s" % (i.address, name, fmt(regs.get("r0"))))
        emulate(sw, t, cb)

    else:
        tgt = syms.get(a.name) or syms.get("stock_" + a.name)
        if tgt is None:
            sys.exit("no symbol %s" % a.name)

        def cb(i, name, regs, stack):
            print("0x%08x  %s(%s)" % (i.address, a.name,
                                      ", ".join(fmt(regs.get("r%d" % k)) for k in range(a.nargs))))
        emulate(sw, {tgt: a.name}, cb)


if __name__ == "__main__":
    main()
