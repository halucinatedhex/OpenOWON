/* See mupd.h. A port of scripts/serial-update.py's checks and Link class. */
#include "mupd.h"

#include <stdio.h>
#include <string.h>

#define SRAM_BASE   0x20000000u
#define SRAM_END    0x2000C000u           /* GD32F303CC: 48 KB */
#define ENTER_EVERY_MS   50u              /* `start` again */
#define DRAIN_MS        300u              /* late 7s to starts in flight */
#define IDN_TIMEOUT_MS 3000u
#define ENTER_TIMEOUT_MS 10000u
#define WAIT_TIMEOUT_MS 120000u
#define AREA_TIMEOUT_MS 30000u
#define PACK_TIMEOUT_MS 10000u
#define WIRE_PULSE_MS    50u

/* firmware/README.md: images known to be wrong for this meter, and the way back */
static const uint8_t V212[32] = {
    0x16, 0xe2, 0x70, 0x6a, 0x0f, 0x31, 0x60, 0xd5, 0xef, 0xd7, 0x42, 0x96, 0x9f, 0x1d, 0xef, 0xe2,
    0x13, 0x1c, 0x28, 0x86, 0xc7, 0x79, 0xf1, 0x7a, 0x99, 0x61, 0x11, 0x56, 0x8d, 0xa6, 0x72, 0x24 };
static const uint8_t V491[32] = {
    0x73, 0x54, 0x92, 0xf5, 0xb9, 0x0a, 0xc7, 0xde, 0xe6, 0x3b, 0xcb, 0x25, 0x5e, 0x43, 0xd6, 0x3a,
    0x28, 0x9a, 0xef, 0xd1, 0x7c, 0x0b, 0x88, 0x5c, 0x4a, 0x57, 0xbb, 0x71, 0x55, 0x76, 0xf0, 0x8b };

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

int mupd_check(const uint8_t *img, size_t len, bool restore, char *why, size_t cap)
{
    uint32_t limit = restore ? MUPD_STOCK_LIMIT : MUPD_OUR_LIMIT;
    if (len < 64) { snprintf(why, cap, "image is %u bytes: too small to be firmware", (unsigned)len); return -1; }
    uint8_t h[32];
    mupd_sha256(img, len, h);
    if (!memcmp(h, V212, 32)) {
        snprintf(why, cap, "this is OWON V2.1.2, built for the older STM32F103 board: not for this meter");
        return -1;
    }
    uint32_t end = MUPD_APP_BASE + (uint32_t)len, sp = le32(img), rst = le32(img + 4);
    if (!(sp > SRAM_BASE && sp <= SRAM_END && sp % 4 == 0)) {
        snprintf(why, cap, "initial SP 0x%08lX is not in SRAM: not a firmware image", (unsigned long)sp);
        return -1;
    }
    if (!((rst & 1u) && (rst & ~1u) >= MUPD_APP_BASE && (rst & ~1u) < end)) {
        snprintf(why, cap, "reset handler 0x%08lX is not a Thumb address inside the image: "
                 "not linked for the app slot at 0x08002800", (unsigned long)rst);
        return -1;
    }
    for (int i = 2; i < 16; i++) {
        uint32_t v = le32(img + 4 * i);
        if (v && !((v & 1u) && (v & ~1u) >= MUPD_APP_BASE && (v & ~1u) < end)) {
            snprintf(why, cap, "vector %d = 0x%08lX points outside the image", i, (unsigned long)v);
            return -1;
        }
    }
    size_t packs = (len + MUPD_PACK - 1) / MUPD_PACK;
    uint32_t reach = MUPD_APP_BASE + (uint32_t)(packs * MUPD_PACK);
    if (reach > limit) {
        snprintf(why, cap, "%u packs would write up to 0x%08lX, past 0x%08lX", (unsigned)packs,
                 (unsigned long)reach, (unsigned long)limit);
        return -1;
    }
    if (packs > 127) { snprintf(why, cap, "more than 127 packs"); return -1; }
    return (int)packs;
}

bool mupd_is_stock_way_back(const uint8_t *img, size_t len)
{
    uint8_t h[32];
    mupd_sha256(img, len, h);
    return !memcmp(h, V491, 32);
}

static uint32_t now(const mupd_t *u) { return u->io->now_ms(u->io->ctx); }
static void say(const mupd_t *u, const char *m) { if (u->io->log) u->io->log(u->io->ctx, m); }
static void put(const mupd_t *u, const void *b, size_t n) { u->io->write(u->io->ctx, b, n); }

static void fail(mupd_t *u, const char *msg)
{
    snprintf(u->err, sizeof u->err, "%s", msg);
    u->st = MUPD_FAILED;
    if (u->io && u->io->reset_line) u->io->reset_line(u->io->ctx, false);   /* never leave it held */
    say(u, msg);
}

/* An answer in words: a running application, not the bootloader (which
 * sends only 7s, after its power-on bytes 00 01 00). */
static bool text_in(const uint8_t *b, size_t n)
{
    for (size_t i = 0; i < n; i++) if (b[i] >= 0x20 && b[i] < 0x7F && b[i] != '7') return true;
    return false;
}
static bool has(const mupd_t *u, const char *s)
{
    size_t k = strlen(s);
    for (size_t i = 0; i + k <= u->rxn; i++) if (!memcmp(u->rx + i, s, k)) return true;
    return false;
}
static bool ack(const mupd_t *u) { return memchr(u->rx, '7', u->rxn) != NULL; }
static void clear(mupd_t *u) { u->rxn = 0; }
static void go(mupd_t *u, mupd_state_t st, uint32_t timeout)
{
    u->st = st;
    u->deadline = now(u) + timeout;
    clear(u);
}

static void send_pack(mupd_t *u, int i)
{
    static const uint8_t ff[64] = {
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
        0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
    size_t off = (size_t)i * MUPD_PACK, n = u->len - off < MUPD_PACK ? u->len - off : MUPD_PACK;
    put(u, u->img + off, n);
    for (size_t pad = MUPD_PACK - n; pad; ) {     /* erased flash */
        size_t k = pad < sizeof ff ? pad : sizeof ff;
        put(u, ff, k);
        pad -= k;
    }
}

int mupd_start(mupd_t *u, const mupd_io_t *io, const uint8_t *img, size_t len, bool restore,
               mupd_entry_t entry)
{
    memset(u, 0, sizeof *u);
    u->io = io;
    u->img = img;
    u->len = len;
    u->entry = entry;
    char why[160];
    int packs = mupd_check(img, len, restore, why, sizeof why);
    if (packs < 0) { fail(u, why); return -1; }
    u->npacks = packs;
    if (entry == MUPD_ENTRY_WIRE && !io->reset_line) { fail(u, "no reset wire fitted"); return -1; }
    switch (entry) {
    case MUPD_ENTRY_DIAG_RESET:
        go(u, MUPD_IDN, IDN_TIMEOUT_MS);
        put(u, "*IDN?\r\n", 7);
        break;
    case MUPD_ENTRY_WIRE:
        go(u, MUPD_WIRE, WIRE_PULSE_MS);
        io->reset_line(io->ctx, true);
        break;
    case MUPD_ENTRY_WAIT:
        go(u, MUPD_ENTER, WAIT_TIMEOUT_MS);
        say(u, "Switch the meter off and on again now.");
        break;
    }
    return 0;
}

void mupd_rx(mupd_t *u, const uint8_t *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (u->rxn == sizeof u->rx) {           /* keep the newest */
            memmove(u->rx, u->rx + sizeof u->rx / 2, sizeof u->rx / 2);
            u->rxn = sizeof u->rx / 2;
        }
        u->rx[u->rxn++] = b[i];
    }
}

void mupd_tick(mupd_t *u)
{
    if (!u->io || u->st == MUPD_IDLE || u->st == MUPD_DONE || u->st == MUPD_FAILED) return;
    uint32_t t = now(u);
    bool late = (int32_t)(t - u->deadline) >= 0;
    char m[96];
    switch (u->st) {
    case MUPD_IDN:
        if (has(u, "OpenOWON") || has(u, "XDM1241-OPEN")) {
            go(u, MUPD_RESET, IDN_TIMEOUT_MS);
            put(u, "DIAG:RESET\r\n", 12);
        } else if (late) {
            fail(u, "the meter didn't answer *IDN? as OpenOWON: use Recover (the reset wire)");
        }
        break;
    case MUPD_RESET:
        if (has(u, "OK\r\n")) {
            say(u, "OpenOWON answered: resetting it into the bootloader.");
            go(u, MUPD_ENTER, ENTER_TIMEOUT_MS);
            u->last_start = t - ENTER_EVERY_MS;
        } else if (late || has(u, "-113") || has(u, "ERR")) {
            fail(u, "this OpenOWON has no DIAG:RESET: use Recover (the reset wire)");
        }
        break;
    case MUPD_WIRE:
        if (late) {
            u->io->reset_line(u->io->ctx, false);
            go(u, MUPD_ENTER, ENTER_TIMEOUT_MS);
            u->last_start = t - ENTER_EVERY_MS;
        }
        break;
    case MUPD_ENTER:
        if (text_in(u->rx, u->rxn)) {           /* a running firmware: keep calling */
            if (!u->warned) { u->warned = true; say(u, "The meter's firmware answered, not the bootloader."); }
            clear(u);
        } else if (ack(u)) {
            u->st = MUPD_DRAIN;
            u->t = t + DRAIN_MS;
            break;
        }
        if (late) {
            fail(u, u->entry == MUPD_ENTRY_WAIT ? "the bootloader did not answer within 120 s"
                                                : "the bootloader did not answer within 10 s");
            break;
        }
        if (t - u->last_start >= ENTER_EVERY_MS) {
            put(u, "start", 5);
            u->last_start = t;
        }
        break;
    case MUPD_DRAIN:
        if (text_in(u->rx, u->rxn)) { u->st = MUPD_ENTER; clear(u); break; }
        if ((int32_t)(t - u->t) < 0) break;
        say(u, "Bootloader answered. Erasing the application area...");
        go(u, MUPD_AREA, AREA_TIMEOUT_MS);
        u->area_at = t;
        {
            const uint8_t area = MUPD_AREA_APP;   /* the only area this code can send */
            put(u, &area, 1);
        }
        break;
    case MUPD_AREA:
        if (ack(u)) {
            u->erase_ms = t - u->area_at;
            go(u, MUPD_COUNT, AREA_TIMEOUT_MS);
            const uint8_t count = (uint8_t)u->npacks;
            put(u, &count, 1);
        } else if (late) fail(u, "no acknowledgement to the area byte within 30 s");
        break;
    case MUPD_COUNT:
        if (ack(u)) {
            go(u, MUPD_PACKS, PACK_TIMEOUT_MS);
            send_pack(u, 0);
        } else if (late) fail(u, "no acknowledgement to the pack count within 30 s");
        break;
    case MUPD_PACKS:
        if (ack(u)) {
            u->pack++;
            if (u->pack < u->npacks) {
                go(u, MUPD_PACKS, PACK_TIMEOUT_MS);
                send_pack(u, u->pack);
            } else {
                const uint8_t exit = 0x14;
                put(u, &exit, 1);
                u->st = MUPD_DONE;
                say(u, "Done: the bootloader is starting the new firmware.");
            }
        } else if (late) {
            snprintf(m, sizeof m, "no acknowledgement to pack %d/%d within 10 s", u->pack + 1, u->npacks);
            fail(u, m);
        }
        break;
    default:
        break;
    }
}

mupd_state_t mupd_state(const mupd_t *u) { return u->st; }
const char *mupd_error(const mupd_t *u) { return u->err; }
