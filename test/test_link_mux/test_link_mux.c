/* esp32/lib/mux: one meter UART, two clients (the USB side and the ESP32).
 * Replies go to whoever asked, in order; USB traffic is never delayed. */
#include <unity.h>
#include <stdio.h>
#include <string.h>

#include "mux.h"

static uint8_t meter[16384], usb[16384];
static size_t nmeter, nusb;
static char rep[8][128];
static int rep_id[8], nrep;
static bool rep_to[8];
static uint32_t now;

static void to_meter(void *c, const uint8_t *b, size_t n) { (void)c; memcpy(meter + nmeter, b, n); nmeter += n; }
static void to_usb(void *c, const uint8_t *b, size_t n) { (void)c; memcpy(usb + nusb, b, n); nusb += n; }
static void reply(void *c, int id, const char *line, bool timeout)
{
    (void)c;
    snprintf(rep[nrep], sizeof rep[0], "%s", line ? line : "");
    rep_id[nrep] = id;
    rep_to[nrep++] = timeout;
}
static uint32_t now_ms(void *c) { (void)c; return now; }

static const mux_io_t io = { NULL, to_meter, to_usb, reply, now_ms };
static mux_t m;

void setUp(void)
{
    nmeter = nusb = 0;
    nrep = 0;
    now = 1000;
    mux_init(&m, &io);
}
void tearDown(void) {}

static void from_usb(const char *s) { mux_from_usb(&m, (const uint8_t *)s, strlen(s)); }
static void from_meter(const char *s) { mux_from_meter(&m, (const uint8_t *)s, strlen(s)); }
static void wait_ms(uint32_t ms) { now += ms; mux_tick(&m); }
#define METER_IS(s) do { TEST_ASSERT_EQUAL_size_t(strlen(s), nmeter); TEST_ASSERT_EQUAL_MEMORY(s, meter, nmeter); } while (0)
#define USB_IS(s)   do { TEST_ASSERT_EQUAL_size_t(strlen(s), nusb); TEST_ASSERT_EQUAL_MEMORY(s, usb, nusb); } while (0)

static void test_usb_query_gets_its_own_reply_while_c3_waits(void)
{
    int id = mux_send(&m, "*IDN?", MUX_LINE);
    wait_ms(30);
    METER_IS("*IDN?\n");
    from_usb("MEAS?\n");                            /* not held back */
    METER_IS("*IDN?\nMEAS?\n");
    from_meter("OWON,XDM1241,0,OpenOWON-0.1.1\r\n1.000000E+00\r\n");
    TEST_ASSERT_EQUAL_INT(1, nrep);
    TEST_ASSERT_EQUAL_INT(id, rep_id[0]);
    TEST_ASSERT_EQUAL_STRING("OWON,XDM1241,0,OpenOWON-0.1.1", rep[0]);
    USB_IS("1.000000E+00\r\n");
}

static void test_c3_waits_for_usb_reply(void)
{
    from_usb("MEAS?\n");
    mux_send(&m, "SYST:STAT?", MUX_LINE);
    wait_ms(30);
    METER_IS("MEAS?\n");                            /* the ESP32 waits its turn */
    from_meter("1.0E+00\r\n");
    USB_IS("1.0E+00\r\n");
    wait_ms(30);
    METER_IS("MEAS?\nSYST:STAT?\n");
}

static void test_c3_reply_not_forwarded(void)
{
    mux_send(&m, "SYST:STAT?", MUX_LINE);
    wait_ms(30);
    from_meter("fn=VOLT\r\n");
    TEST_ASSERT_EQUAL_size_t(0, nusb);
    TEST_ASSERT_EQUAL_STRING("fn=VOLT", rep[0]);
}

static void test_usb_set_without_reply_not_blocking(void)
{
    from_usb("CONF:VOLT 5\n");
    mux_send(&m, "SYST:STAT?", MUX_LINE);
    wait_ms(30);
    METER_IS("CONF:VOLT 5\nSYST:STAT?\n");
}

static void test_usb_partial_line_blocks_c3(void)
{
    from_usb("ME");
    mux_send(&m, "SYST:STAT?", MUX_LINE);
    wait_ms(500);
    METER_IS("ME");                                 /* forwarded at once, ESP32 waits */
    from_usb("AS?\n");
    from_meter("2.0E+00\r\n");
    wait_ms(30);
    METER_IS("MEAS?\nSYST:STAT?\n");
    USB_IS("2.0E+00\r\n");
}

static void test_terminal_echo_passes_immediately(void)
{
    from_meter("M");
    USB_IS("M");
}

static void test_queries_counted_outside_quotes(void)
{
    from_usb("*IDN?;MEAS?\n");                      /* two replies, both USB's */
    from_usb("SYST:LINK:WIFI \"a?b\"\n");           /* none */
    mux_send(&m, "SYST:STAT?", MUX_LINE);
    from_meter("ID\r\n");
    wait_ms(30);
    TEST_ASSERT_EQUAL_INT(0, nrep);
    from_meter("M\r\n");
    wait_ms(30);
    USB_IS("ID\r\nM\r\n");
    TEST_ASSERT_NOT_NULL(strstr((const char *)meter, "SYST:STAT?\n"));
}

static void test_start_enters_raw_and_times_out(void)
{
    from_usb("sta");
    TEST_ASSERT_FALSE(mux_raw(&m));
    from_usb("rt");
    TEST_ASSERT_TRUE(mux_raw(&m));
    mux_send(&m, "SYST:STAT?", MUX_LINE);
    wait_ms(100);
    METER_IS("start");                              /* paused in raw mode */
    from_meter("7");
    USB_IS("7");
    wait_ms(4000);
    TEST_ASSERT_TRUE(mux_raw(&m));
    wait_ms(1100);
    TEST_ASSERT_FALSE(mux_raw(&m));
}

/* After an install, OpenOWON boots and prints its status line every second.
 * Raw mode must end once the installer has been quiet, or the C3 never
 * reclaims the meter (bench, 2026-12-06: usb_busy stuck after an install). */
static void test_raw_ends_when_the_installer_is_quiet_however_chatty_the_meter(void)
{
    from_usb("start");
    TEST_ASSERT_TRUE(mux_raw(&m));
    for (int s = 0; s < 6; s++) { from_meter("t=11s steps=1818\n"); wait_ms(1000); }
    TEST_ASSERT_FALSE(mux_raw(&m));
}

/* The installer is the one talking while the bootloader erases (~2.7 s of
 * silence from both): raw holds through it. */
static void test_raw_holds_while_the_installer_talks(void)
{
    from_usb("start");
    for (int i = 0; i < 100; i++) { wait_ms(100); from_usb("x"); }
    TEST_ASSERT_TRUE(mux_raw(&m));
    wait_ms(3000);                                  /* the erase */
    TEST_ASSERT_TRUE(mux_raw(&m));
}

static void test_raw_passes_bootloader_bytes_both_ways(void)
{
    from_usb("start");
    static uint8_t pack[10240];
    for (size_t i = 0; i < sizeof pack; i++) pack[i] = (uint8_t)(i * 13);
    uint8_t hdr[2] = { 0x05, 0x11 };
    mux_from_usb(&m, hdr, 2);
    mux_from_usb(&m, pack, sizeof pack);
    TEST_ASSERT_EQUAL_size_t(5 + 2 + sizeof pack, nmeter);
    TEST_ASSERT_EQUAL_MEMORY(pack, meter + 7, sizeof pack);
    uint8_t back[4] = { 0x00, 0x01, 0x1e, '7' };      /* even an RS byte */
    mux_from_meter(&m, back, 4);
    TEST_ASSERT_EQUAL_size_t(4, nusb);
    TEST_ASSERT_EQUAL_MEMORY(back, usb, 4);
}

/* Only an installer's `start` switches to raw: a Ctrl-C or a backspace
 * from someone typing in terminal mode must not (review). */
static void test_control_chars_dont_enter_raw(void)
{
    uint8_t b[3] = { 0x03, 0x08, 0x7f };
    mux_from_usb(&m, b, 3);
    TEST_ASSERT_FALSE(mux_raw(&m));
    from_usb("xstartx");
    TEST_ASSERT_TRUE(mux_raw(&m));
}

/* ---- marked queries (review I2): the reply ends at MARK <id> ---------------- */

static void test_unanswered_c3_query_doesnt_take_usb_reply(void)
{
    int id = mux_send(&m, "BOGUS?", MUX_MARKED);
    wait_ms(30);
    char want[64];
    snprintf(want, sizeof want, "BOGUS?;SYST:LINK:MARK? %d\n", id);
    METER_IS(want);
    from_usb("*IDN?\n");
    char mark[32];
    snprintf(mark, sizeof mark, "MARK %d\r\n", id);
    from_meter(mark);                                 /* BOGUS? said nothing */
    from_meter("OWON,XDM1241\r\n");
    TEST_ASSERT_EQUAL_INT(1, nrep);
    TEST_ASSERT_EQUAL_STRING("", rep[0]);
    TEST_ASSERT_FALSE(rep_to[0]);
    USB_IS("OWON,XDM1241\r\n");
}

static void test_multi_query_c3_line_collected(void)
{
    int id = mux_send(&m, "MEAS?;RANGE?", MUX_MARKED);
    wait_ms(30);
    char r[64];
    snprintf(r, sizeof r, "1.0\r\n5 V\r\nMARK %d\r\n", id);
    from_meter(r);
    TEST_ASSERT_EQUAL_INT(1, nrep);
    TEST_ASSERT_EQUAL_STRING("1.0\n5 V", rep[0]);
    TEST_ASSERT_EQUAL_size_t(0, nusb);
}

static void test_long_usb_reply_keeps_its_owner(void)
{
    from_usb("LOG:DATA?\n");
    mux_send(&m, "SYST:STAT?", MUX_MARKED);
    for (int i = 0; i < 8; i++) { from_meter("1.0E+00,"); wait_ms(500); }   /* 4 s, still coming */
    METER_IS("LOG:DATA?\n");
    from_meter("2.0E+00\r\n");
    wait_ms(30);
    TEST_ASSERT_EQUAL_INT(0, nrep);
    TEST_ASSERT_EQUAL_size_t(8 * 8 + 9, nusb);       /* every byte to USB */
    TEST_ASSERT_NOT_NULL(strstr((const char *)meter, "SYST:STAT?;SYST:LINK:MARK?"));
}

static void test_late_reply_after_timeout_swallowed(void)
{
    int id = mux_send(&m, "SYST:STAT?", MUX_MARKED);
    wait_ms(30);
    wait_ms(1100);
    TEST_ASSERT_EQUAL_INT(1, nrep);
    TEST_ASSERT_TRUE(rep_to[0]);
    char r[64];
    snprintf(r, sizeof r, "fn=VOLT\r\nMARK %d\r\n", id);
    from_meter(r);                                    /* late: not for USB */
    TEST_ASSERT_EQUAL_size_t(0, nusb);
    from_meter("unsolicited\r\n");
    USB_IS("unsolicited\r\n");
}

/* A marked query whose MARK never comes (bench, 2026-12-07: the Link stuck,
 * USB got nothing) while the meter prints its status line every second:
 * the line must not keep the query alive. Within its 1 s + MUX_LATE_MS the
 * C3 is free to probe again and the meter's lines reach USB again. */
static void test_unanswered_marked_query_expires_however_chatty_the_meter(void)
{
    mux_send(&m, "SYST:SETT:LIST?", MUX_MARKED);
    wait_ms(30);
    for (int i = 0; i < 20; i++) { from_meter("t=101s steps=1971\r\n"); wait_ms(1000); }
    TEST_ASSERT_EQUAL_INT(1, nrep);
    TEST_ASSERT_TRUE(rep_to[0]);
    nmeter = nusb = 0;
    mux_send(&m, "*IDN?", MUX_LINE);
    wait_ms(30);
    METER_IS("*IDN?\n");
    from_meter("OWON,XDM1241,0,OpenOWON-0.2.0\r\n");
    TEST_ASSERT_EQUAL_INT(2, nrep);
    TEST_ASSERT_FALSE(rep_to[1]);
    from_meter("t=121s steps=1971\r\n");
    USB_IS("t=121s steps=1971\r\n");
}

static void test_c3_timeout_reported(void)
{
    int id = mux_send(&m, "SYST:STAT?", MUX_LINE);
    wait_ms(30);
    wait_ms(1000);
    TEST_ASSERT_EQUAL_INT(1, nrep);
    TEST_ASSERT_EQUAL_INT(id, rep_id[0]);
    TEST_ASSERT_TRUE(rep_to[0]);
    mux_send(&m, "*IDN?", MUX_LINE);
    wait_ms(30);
    METER_IS("SYST:STAT?\n*IDN?\n");
}

static void test_unanswered_usb_query_expires(void)
{
    from_usb("BOGUS?\n");
    mux_send(&m, "*IDN?", MUX_LINE);
    wait_ms(1500);
    METER_IS("BOGUS?\n");
    wait_ms(600);
    METER_IS("BOGUS?\n*IDN?\n");
}

static void test_hold_drops_usb_and_pauses(void)
{
    mux_hold(&m, true);
    from_usb("MEAS?\n");
    mux_send(&m, "*IDN?", MUX_LINE);
    wait_ms(100);
    TEST_ASSERT_EQUAL_size_t(0, nmeter);
    mux_hold(&m, false);
    wait_ms(30);
    METER_IS("*IDN?\n");
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_usb_query_gets_its_own_reply_while_c3_waits);
    RUN_TEST(test_c3_waits_for_usb_reply);
    RUN_TEST(test_c3_reply_not_forwarded);
    RUN_TEST(test_usb_set_without_reply_not_blocking);
    RUN_TEST(test_usb_partial_line_blocks_c3);
    RUN_TEST(test_terminal_echo_passes_immediately);
    RUN_TEST(test_queries_counted_outside_quotes);
    RUN_TEST(test_start_enters_raw_and_times_out);
    RUN_TEST(test_raw_passes_bootloader_bytes_both_ways);
    RUN_TEST(test_raw_ends_when_the_installer_is_quiet_however_chatty_the_meter);
    RUN_TEST(test_raw_holds_while_the_installer_talks);
    RUN_TEST(test_control_chars_dont_enter_raw);
    RUN_TEST(test_unanswered_c3_query_doesnt_take_usb_reply);
    RUN_TEST(test_multi_query_c3_line_collected);
    RUN_TEST(test_long_usb_reply_keeps_its_owner);
    RUN_TEST(test_late_reply_after_timeout_swallowed);
    RUN_TEST(test_unanswered_marked_query_expires_however_chatty_the_meter);
    RUN_TEST(test_c3_timeout_reported);
    RUN_TEST(test_unanswered_usb_query_expires);
    RUN_TEST(test_hold_drops_usb_and_pauses);
    return UNITY_END();
}
