/* esp32/lib/mupd: the ESP32's meter installer, against simulated meters.
 * A port of scripts/test_serial_update.py's SimBootloader and friends, on
 * virtual time. The simulated bootloader fails the test outright if area 2
 * (calibration) is ever sent. */
#include <unity.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mupd.h"

/* ---- virtual time --------------------------------------------------------- */

static uint32_t now;

/* ---- a simulated meter: our firmware, a running firmware, the bootloader -- */

typedef enum { M_OFF, M_OURS, M_RUNNING, M_BOOT, M_AREA, M_COUNT, M_DATA, M_EXIT, M_APP, M_DEAD } mstate_t;

static struct {
    mstate_t st;
    uint32_t wakes_at;           /* M_OFF until then; UINT32_MAX: never by itself */
    bool     knows_reset;        /* M_OURS: answers DIAG:RESET */
    const char *status;          /* M_RUNNING: what it says to `start` */
    int      drop_ack;           /* -1 none, 0 area, 1 count, n>=2: pack n-1 */
    uint32_t erase_ms;
    uint32_t latency_ms;         /* output reaches the ESP32 this much later */
    int      die_after_pack;     /* stop answering after this pack (power cut) */
    uint8_t  area;
    int      count, packs;
    uint8_t  img[200000];
    size_t   got;
    bool     exited, area2;
    char     line[64];
    size_t   ln;
    /* output queue with release times */
    uint8_t  out[4096];
    uint32_t out_at[4096];
    size_t   on;
    uint32_t held_until;         /* the area ack after the erase */
} mt;

static void emit(const char *s, size_t n)
{
    for (size_t i = 0; i < n && mt.on < sizeof mt.out; i++) {
        mt.out[mt.on] = (uint8_t)s[i];
        mt.out_at[mt.on++] = now + mt.latency_ms;
    }
}
static void ack(int step) { if (step != mt.drop_ack) emit("7", 1); }

static void boot_wake(void)
{
    mt.st = M_BOOT;
    emit("\x00\x01\x00", 3);                  /* the factory bytes at power-on */
}

static void meter_write(void *ctx, const uint8_t *b, size_t n)
{
    (void)ctx;
    if (mt.st == M_OFF && now >= mt.wakes_at) boot_wake();
    if (mt.st == M_DEAD || mt.st == M_OFF) return;
    if (mt.st == M_OURS) {
        for (size_t i = 0; i < n; i++) {
            char c = (char)b[i];
            if (c == '\n') {
                mt.line[mt.ln] = 0;
                if (mt.ln && mt.line[mt.ln - 1] == '\r') mt.line[mt.ln - 1] = 0;
                if (!strcmp(mt.line, "*IDN?")) { const char *r = "OWON,XDM1241,0,OpenOWON-0.1.1\r\n"; emit(r, strlen(r)); }
                else if (!strcmp(mt.line, "DIAG:RESET")) {
                    if (mt.knows_reset) { emit("OK\r\n", 4); boot_wake(); }
                    else { const char *r = "-113\r\n"; emit(r, strlen(r)); }
                }
                mt.ln = 0;
            } else if (mt.ln < sizeof mt.line - 1) mt.line[mt.ln++] = c;
        }
        return;
    }
    if (mt.st == M_RUNNING) {
        if (n == 5 && !memcmp(b, "start", 5)) emit(mt.status, strlen(mt.status));
        return;
    }
    if (mt.st == M_BOOT) {
        if (n == 5 && !memcmp(b, "start", 5)) { mt.st = M_AREA; ack(-2); }
        return;
    }
    if (mt.st == M_AREA) {
        if (n == 5 && !memcmp(b, "start", 5)) { ack(-2); return; }   /* a start in flight */
        TEST_ASSERT_EQUAL_size_t_MESSAGE(1, n, "area must be one byte");
        if (b[0] == 0x02) { mt.area2 = true; TEST_FAIL_MESSAGE("AREA 2 SENT: this would rewrite calibration"); }
        mt.area = b[0];
        mt.st = M_COUNT;
        if (mt.drop_ack != 0) mt.held_until = now + mt.erase_ms;
        return;
    }
    if (mt.st == M_COUNT) {
        TEST_ASSERT_EQUAL_size_t(1, n);
        mt.count = b[0];
        mt.st = M_DATA;
        ack(1);
        return;
    }
    if (mt.st == M_DATA) {
        for (size_t i = 0; i < n; i++) {
            mt.img[mt.got++] = b[i];
            if (mt.got % MUPD_PACK == 0) {
                mt.packs++;
                if (mt.die_after_pack && mt.packs == mt.die_after_pack) { mt.st = M_DEAD; return; }
                ack(mt.packs + 1);
                if (mt.packs == mt.count) mt.st = M_EXIT;
            }
        }
        return;
    }
    if (mt.st == M_EXIT) {
        TEST_ASSERT_EQUAL_HEX8(0x14, b[0]);
        mt.exited = true;
        mt.st = M_APP;
    }
}

static bool pulsed;
static void reset_line(void *ctx, bool low)
{
    (void)ctx;
    if (low) { pulsed = true; return; }
    if (!pulsed) return;
    mt.on = 0;                                /* a reset: whatever it was, the bootloader runs */
    mt.st = M_OFF;
    mt.wakes_at = now;
    boot_wake();
}
static uint32_t now_ms(void *ctx) { (void)ctx; return now; }
static char logbuf[4096];
static void logf_(void *ctx, const char *s) { (void)ctx; strncat(logbuf, s, sizeof logbuf - strlen(logbuf) - 2); strcat(logbuf, "\n"); }

static const mupd_io_t io = { NULL, meter_write, now_ms, reset_line, logf_ };
static const mupd_io_t io_nowire = { NULL, meter_write, now_ms, NULL, logf_ };
static mupd_t u;

void setUp(void)
{
    memset(&mt, 0, sizeof mt);
    mt.drop_ack = -1;
    mt.wakes_at = UINT32_MAX;
    mt.st = M_OFF;
    mt.status = "t=287s steps=4705 step_max=3ms\n";
    now = 0;
    pulsed = false;
    logbuf[0] = 0;
}
void tearDown(void) {}

/* Deliver released output, tick, advance 10 ms, until done or limit. */
static mupd_state_t run_until_done(uint32_t limit_ms)
{
    for (uint32_t t = 0; t < limit_ms; t += 10) {
        if (mt.held_until && now >= mt.held_until) { mt.held_until = 0; emit("7", 1); }
        size_t k = 0;
        while (k < mt.on && mt.out_at[k] <= now) k++;
        if (k) {
            mupd_rx(&u, mt.out, k);
            memmove(mt.out, mt.out + k, mt.on - k);
            memmove(mt.out_at, mt.out_at + k, (mt.on - k) * sizeof mt.out_at[0]);
            mt.on -= k;
        }
        mupd_tick(&u);
        if (mupd_state(&u) == MUPD_DONE || mupd_state(&u) == MUPD_FAILED) break;
        now += 10;
    }
    return mupd_state(&u);
}

/* A plausible app image linked at 0x08002800 (as test_serial_update.py's). */
static uint8_t *image(size_t size)
{
    static uint8_t img[200000];
    for (size_t i = 0; i < size; i++) img[i] = (uint8_t)(i * 7);
    uint32_t sp = 0x2000C000u, rst = (0x08002800u + 0x400u) | 1u, other = (0x08002800u + 0x500u) | 1u;
    memcpy(img, &sp, 4);
    memcpy(img + 4, &rst, 4);
    for (int i = 2; i < 16; i++) {
        uint32_t v = (i == 7 || i == 8 || i == 9 || i == 10 || i == 13) ? 0 : other;
        memcpy(img + 4 * i, &v, 4);
    }
    return img;
}

static void assert_installed(const uint8_t *img, size_t len)
{
    size_t packs = (len + MUPD_PACK - 1) / MUPD_PACK;
    TEST_ASSERT_TRUE(mt.exited);
    TEST_ASSERT_EQUAL_HEX8(0x05, mt.area);
    TEST_ASSERT_EQUAL_INT((int)packs, mt.count);
    TEST_ASSERT_EQUAL_size_t(packs * MUPD_PACK, mt.got);
    TEST_ASSERT_EQUAL_MEMORY(img, mt.img, len);
    for (size_t i = len; i < mt.got; i++) TEST_ASSERT_EQUAL_HEX8(0xFF, mt.img[i]);
    TEST_ASSERT_FALSE(mt.area2);
}

/* ---- installs --------------------------------------------------------------- */

static void test_full_install_via_diag_reset(void)
{
    mt.st = M_OURS;
    mt.knows_reset = true;
    const uint8_t *img = image(78212);
    TEST_ASSERT_EQUAL_INT(0, mupd_start(&u, &io, img, 78212, false, MUPD_ENTRY_DIAG_RESET));
    TEST_ASSERT_EQUAL_INT(MUPD_DONE, run_until_done(60000));
    assert_installed(img, 78212);
    TEST_ASSERT_FALSE(pulsed);                 /* no wire needed */
}

static void test_install_via_wire(void)
{
    mt.st = M_RUNNING;                         /* stock, or anything running */
    const uint8_t *img = image(30000);
    TEST_ASSERT_EQUAL_INT(0, mupd_start(&u, &io, img, 30000, false, MUPD_ENTRY_WIRE));
    TEST_ASSERT_EQUAL_INT(MUPD_DONE, run_until_done(60000));
    TEST_ASSERT_TRUE(pulsed);
    assert_installed(img, 30000);
}

static void test_wire_entry_needs_the_wire(void)
{
    const uint8_t *img = image(30000);
    TEST_ASSERT_EQUAL_INT(-1, mupd_start(&u, &io_nowire, img, 30000, false, MUPD_ENTRY_WIRE));
    TEST_ASSERT_EQUAL_INT(MUPD_FAILED, mupd_state(&u));
}

static void test_diag_reset_refused_by_stock(void)
{
    mt.st = M_RUNNING;                         /* says nothing to *IDN? */
    const uint8_t *img = image(30000);
    mupd_start(&u, &io, img, 30000, false, MUPD_ENTRY_DIAG_RESET);
    TEST_ASSERT_EQUAL_INT(MUPD_FAILED, run_until_done(20000));
    TEST_ASSERT_NOT_NULL(strstr(mupd_error(&u), "OpenOWON"));
    TEST_ASSERT_EQUAL_size_t(0, mt.got);
}

static void test_power_on_noise_is_not_an_ack(void)
{
    mt.wakes_at = 2000;
    const uint8_t *img = image(20000);
    mupd_start(&u, &io, img, 20000, false, MUPD_ENTRY_WAIT);
    TEST_ASSERT_EQUAL_INT(MUPD_DONE, run_until_done(60000));
    assert_installed(img, 20000);
}

static void test_status_line_with_7_not_bootloader(void)
{
    mt.st = M_RUNNING;                         /* our status line, a 7 in it */
    const uint8_t *img = image(20000);
    mupd_start(&u, &io, img, 20000, false, MUPD_ENTRY_WAIT);
    run_until_done(3000);
    TEST_ASSERT_EQUAL_INT(MUPD_ENTER, mupd_state(&u));   /* still calling */
    TEST_ASSERT_EQUAL_size_t(0, mt.got);
    mt.st = M_OFF;                             /* the owner power-cycles it */
    mt.wakes_at = now;
    TEST_ASSERT_EQUAL_INT(MUPD_DONE, run_until_done(60000));
    assert_installed(img, 20000);
}

static void test_late_acks_drained_and_erase_timed(void)
{
    mt.st = M_OURS;
    mt.knows_reset = true;
    mt.latency_ms = 120;                       /* several `start`s in flight */
    mt.erase_ms = 2550;
    const uint8_t *img = image(20000);
    mupd_start(&u, &io, img, 20000, false, MUPD_ENTRY_DIAG_RESET);
    TEST_ASSERT_EQUAL_INT(MUPD_DONE, run_until_done(60000));
    assert_installed(img, 20000);
    TEST_ASSERT_UINT32_WITHIN(400, 2550 + 120, u.erase_ms);   /* the area's own ack, not a late one */
}

static void test_missing_ack_stops(void)
{
    mt.st = M_OURS;
    mt.knows_reset = true;
    mt.drop_ack = 3;                           /* pack 2 */
    const uint8_t *img = image(40000);
    mupd_start(&u, &io, img, 40000, false, MUPD_ENTRY_DIAG_RESET);
    TEST_ASSERT_EQUAL_INT(MUPD_FAILED, run_until_done(60000));
    TEST_ASSERT_NOT_NULL(strstr(mupd_error(&u), "pack 2/4"));
}

static void test_recover_after_interrupted_install(void)
{
    mt.st = M_OURS;
    mt.knows_reset = true;
    mt.die_after_pack = 3;                     /* the meter loses power mid-write */
    const uint8_t *img = image(60000);
    mupd_start(&u, &io, img, 60000, false, MUPD_ENTRY_DIAG_RESET);
    TEST_ASSERT_EQUAL_INT(MUPD_FAILED, run_until_done(60000));
    /* Power back: the app area is erased, nothing answers *IDN?. "Recover"
     * pulses the reset wire and installs again: area 5, never another. */
    memset(&mt, 0, sizeof mt);
    mt.drop_ack = -1;
    mt.wakes_at = UINT32_MAX;
    mt.st = M_DEAD;
    pulsed = false;
    mupd_start(&u, &io, img, 60000, false, MUPD_ENTRY_WIRE);
    TEST_ASSERT_EQUAL_INT(MUPD_DONE, run_until_done(60000));
    assert_installed(img, 60000);
}

static void test_never_answers_times_out(void)
{
    mt.st = M_DEAD;
    const uint8_t *img = image(20000);
    mupd_start(&u, &io, img, 20000, false, MUPD_ENTRY_WAIT);
    TEST_ASSERT_EQUAL_INT(MUPD_FAILED, run_until_done(200000));
    TEST_ASSERT_NOT_NULL(strstr(mupd_error(&u), "bootloader"));
}

/* ---- image checks ------------------------------------------------------------ */

static void test_refuse_linked_at_flash_base(void)
{
    uint8_t *img = image(20000);
    uint32_t rst = 0x08000401u;
    memcpy(img + 4, &rst, 4);
    char why[128];
    TEST_ASSERT_EQUAL_INT(-1, mupd_check(img, 20000, false, why, sizeof why));
    TEST_ASSERT_NOT_NULL(strstr(why, "reset handler"));
    TEST_ASSERT_EQUAL_INT(-1, mupd_check(img, 32, false, why, sizeof why));
    uint8_t junk[1000] = { 0 };
    TEST_ASSERT_EQUAL_INT(-1, mupd_check(junk, sizeof junk, false, why, sizeof why));
}

static void test_refuse_past_our_log(void)
{
    char why[128];
    /* 0x08030000 - 0x08002800 = 186,368 = 18.2 packs: 18 fit, 19 don't */
    TEST_ASSERT_EQUAL_INT(18, mupd_check(image(18 * MUPD_PACK), 18 * MUPD_PACK, false, why, sizeof why));
    TEST_ASSERT_EQUAL_INT(-1, mupd_check(image(18 * MUPD_PACK + 1), 18 * MUPD_PACK + 1, false, why, sizeof why));
    TEST_ASSERT_NOT_NULL(strstr(why, "0x08030000"));
}

static void test_restore_limit(void)
{
    char why[128];
    /* stock may reach its own log at 0x0803D800: 23.2 packs, 23 fit */
    TEST_ASSERT_EQUAL_INT(23, mupd_check(image(23 * MUPD_PACK), 23 * MUPD_PACK, true, why, sizeof why));
    TEST_ASSERT_EQUAL_INT(-1, mupd_check(image(23 * MUPD_PACK + 1), 23 * MUPD_PACK + 1, true, why, sizeof why));
}

static uint8_t *load(const char *path, size_t *n)
{
    static uint8_t buf[300000];
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    *n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    return buf;
}

static void test_refuse_v212(void)
{
    size_t n;
    uint8_t *img = load("firmware/XDM1041_OS_V2.1.2_20210525.bin", &n);
    TEST_ASSERT_NOT_NULL_MESSAGE(img, "run from the repository root");
    char why[200];
    TEST_ASSERT_EQUAL_INT(-1, mupd_check(img, n, true, why, sizeof why));
    TEST_ASSERT_NOT_NULL(strstr(why, "V2.1.2"));
}

static void test_stock_way_back_hash(void)
{
    uint8_t d[32];
    mupd_sha256((const uint8_t *)"abc", 3, d);
    static const uint8_t abc[32] = {
        0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea, 0x41, 0x41, 0x40, 0xde, 0x5d, 0xae, 0x22, 0x23,
        0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c, 0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad };
    TEST_ASSERT_EQUAL_HEX8_ARRAY(abc, d, 32);
    size_t n;
    uint8_t *img = load("firmware/XDM1041_OS_V4.9.1_20260111.bin", &n);
    TEST_ASSERT_NOT_NULL(img);
    TEST_ASSERT_TRUE(mupd_is_stock_way_back(img, n));
    char why[128];
    TEST_ASSERT_EQUAL_INT(17, mupd_check(img, n, true, why, sizeof why));
    img[100] ^= 1;
    TEST_ASSERT_FALSE(mupd_is_stock_way_back(img, n));
}

/* The only area byte in the source is 0x05: no code path can build 2. */
static void test_area_2_unreachable(void)
{
    FILE *f = fopen("esp32/lib/mupd/mupd.c", "r");
    TEST_ASSERT_NOT_NULL_MESSAGE(f, "run from the repository root");
    char line[512];
    int areas = 0;
    while (fgets(line, sizeof line, f)) {
        if (strstr(line, "MUPD_AREA_APP")) areas++;
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "0x02"), line);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "area_byte"), line);
    }
    fclose(f);
    TEST_ASSERT_TRUE(areas >= 1);
    TEST_ASSERT_EQUAL_HEX8(0x05, MUPD_AREA_APP);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_full_install_via_diag_reset);
    RUN_TEST(test_install_via_wire);
    RUN_TEST(test_wire_entry_needs_the_wire);
    RUN_TEST(test_diag_reset_refused_by_stock);
    RUN_TEST(test_power_on_noise_is_not_an_ack);
    RUN_TEST(test_status_line_with_7_not_bootloader);
    RUN_TEST(test_late_acks_drained_and_erase_timed);
    RUN_TEST(test_missing_ack_stops);
    RUN_TEST(test_recover_after_interrupted_install);
    RUN_TEST(test_never_answers_times_out);
    RUN_TEST(test_refuse_linked_at_flash_base);
    RUN_TEST(test_refuse_past_our_log);
    RUN_TEST(test_restore_limit);
    RUN_TEST(test_refuse_v212);
    RUN_TEST(test_stock_way_back_hash);
    RUN_TEST(test_area_2_unreachable);
    return UNITY_END();
}
