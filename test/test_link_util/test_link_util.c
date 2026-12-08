/* esp32/lib/linkutil: the page's command allowlist, just-enough JSON, and
 * reading fields out of the meter's state line. */
#include <unity.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "linkutil.h"

void setUp(void) {}
void tearDown(void) {}

static void test_allowlist_takes_the_front_panel_commands(void)
{
    const char *ok[] = { "CONF:VOLT:DC", "conf:res 5000", "FUNC \"VOLT AC\"", "RANGE 3", "AUTO ON",
                         "RATE F", "CALC:FUNC NULL", "SYST:SETT backlight,40", "SYST:SETT:LIST?",
                         "SYST:KEY RUNSTOP", "SYST:BEEP:PLAY TEST", "SYST:DATE 2026,12,4",
                         "SYST:TIME 1,2,3", "TEMP:RTD:TYP PT100", "CONT:THRE 30", "LOG:STAR",
                         "LOG:DATA? 0,100", "MEAS?", "*IDN?", "SYST:STAT?", "FUNC2 FREQ",
                         "SYST:REM", "SYST:LOC", "*IDN?;MEAS?", "CAL:FACT:LIST?",
                         "SYSTEM:SETTING backlight,40", "SYSTem:KEY UP", "SYSTEM:BEEPER:PLAY",
                         "CONFIGURE:VOLTAGE:DC", "MEASURE?" };
    for (size_t i = 0; i < sizeof ok / sizeof ok[0]; i++) TEST_ASSERT_TRUE_MESSAGE(lu_allowed(ok[i]), ok[i]);
}

static void test_allowlist_refuses_anything_that_writes_the_factory_page(void)
{
    const char *no[] = { "DOWNLOAD", "download", "VERSION 4.9", "INT:START", "int:start", "MODEL XDM1041",
                         "PROduce", "DIAG:RESET", "DIAG:FILL 0", "HYREG?", "KEYRANDOM",
                         "CAL:USER:ZERO", "CAL:USER:CLE ALL", "SYST:LINK OFF", "SYST:LINK:WIFI \"x\"",
                         "MEAS?;DOWNLOAD", "*RST;INT:START", "", "start", "SYST:TERM ON",
                         "SYSTEM:LINK OFF", "system:terminal on", "SYSTem:LINK:QR 0,21,\"AA\"",
                         "SYSTEM:TERM ON", "SYSTEM:FOO", "SYSTEM:UPDATE" };
    for (size_t i = 0; i < sizeof no / sizeof no[0]; i++) TEST_ASSERT_FALSE_MESSAGE(lu_allowed(no[i]), no[i]);
}

/* What sigrok's scpi-dmm driver sends an OWON (cmdset_owon), and the saved
 * readings: all reachable over the SCPI port (TCP 5025). */
static void test_allowlist_takes_sigrok_and_saved_readings(void)
{
    const char *ok[] = { "SYST:REM", "SYST:LOC", "CONF:VOLT:DC", "FUNC?", "MEAS1?",
                         "SAVE:DATA?", "SAVE:COUN?", "SAVE:CAP?", "SAVE:TAKE", "SAVE:CLE",
                         "SAVE:TIME? 3", "save:data?" };
    for (size_t i = 0; i < sizeof ok / sizeof ok[0]; i++) TEST_ASSERT_TRUE_MESSAGE(lu_allowed(ok[i]), ok[i]);
}

/* The SCPI port's line splitter: CR, LF or CRLF ends a line; empty lines
 * vanish; an overlong line is dropped whole, up to its end. */
static char got[8][64];
static int ngot;
static void take(void *ctx, const char *line) { (void)ctx; if (ngot < 8) snprintf(got[ngot++], sizeof got[0], "%s", line); }

static void test_lines_split_on_any_line_end(void)
{
    lu_lines_t l; lu_lines_init(&l);
    ngot = 0;
    const char *in = "*IDN?\r\nMEAS1?\nFUNC?\r\r\nSYST:REM\n\n";
    lu_lines_feed(&l, (const uint8_t *)in, strlen(in), take, NULL);
    TEST_ASSERT_EQUAL_INT(4, ngot);
    TEST_ASSERT_EQUAL_STRING("*IDN?", got[0]);
    TEST_ASSERT_EQUAL_STRING("MEAS1?", got[1]);
    TEST_ASSERT_EQUAL_STRING("FUNC?", got[2]);
    TEST_ASSERT_EQUAL_STRING("SYST:REM", got[3]);
}

static void test_lines_join_across_reads(void)
{
    lu_lines_t l; lu_lines_init(&l);
    ngot = 0;
    lu_lines_feed(&l, (const uint8_t *)"ME", 2, take, NULL);
    TEST_ASSERT_EQUAL_INT(0, ngot);
    lu_lines_feed(&l, (const uint8_t *)"AS?\n", 4, take, NULL);
    TEST_ASSERT_EQUAL_INT(1, ngot);
    TEST_ASSERT_EQUAL_STRING("MEAS?", got[0]);
}

static void test_lines_drop_an_overlong_line_whole(void)
{
    lu_lines_t l; lu_lines_init(&l);
    ngot = 0;
    char big[LU_LINE_MAX + 50];
    memset(big, 'A', sizeof big);
    lu_lines_feed(&l, (const uint8_t *)big, sizeof big, take, NULL);
    lu_lines_feed(&l, (const uint8_t *)"AAAA\nMEAS?\n", 11, take, NULL);
    TEST_ASSERT_EQUAL_INT(1, ngot);                 /* the tail of the long one isn't a line */
    TEST_ASSERT_EQUAL_STRING("MEAS?", got[0]);
}

/* The page's Link update takes an ESP32 app image only: the full image
 * (bootloader first, for a USB flash at 0x0) would leave the C3 unbootable. */
static void test_esp_app_image(void)
{
    uint8_t app[64] = { 0xE9, 6, 2, 0x2F };
    app[32] = 0x32; app[33] = 0x54; app[34] = 0xCD; app[35] = 0xAB;
    TEST_ASSERT_TRUE(lu_esp_app_image(app, sizeof app));
    uint8_t full[64] = { 0xE9, 3, 2, 0x2F };          /* the bootloader's header, no app description */
    TEST_ASSERT_FALSE(lu_esp_app_image(full, sizeof full));
    uint8_t meter[64] = { 0x00, 0xC0, 0x00, 0x20 };
    TEST_ASSERT_FALSE(lu_esp_app_image(meter, sizeof meter));
    TEST_ASSERT_FALSE(lu_esp_app_image(app, 35));      /* too short to tell */
}

static void test_json_escape(void)
{
    char o[64];
    lu_json_esc(o, sizeof o, "a\"b\\c\n\x01" "d");
    TEST_ASSERT_EQUAL_STRING("a\\\"b\\\\c\\n\\u0001d", o);
    lu_json_esc(o, 8, "0123456789");                                  /* truncated, terminated */
    TEST_ASSERT_EQUAL_size_t(7, strlen(o));
}

static void test_json_fields(void)
{
    const char *j = "{\"t\":\"cmd\", \"id\": 42, \"scpi\":\"FUNC \\\"VOLT AC\\\"\",\"n\":-3,\"x\":\"a\\\\b\"}";
    char s[64];
    long v;
    TEST_ASSERT_TRUE(lu_json_str(j, "t", s, sizeof s));
    TEST_ASSERT_EQUAL_STRING("cmd", s);
    TEST_ASSERT_TRUE(lu_json_str(j, "scpi", s, sizeof s));
    TEST_ASSERT_EQUAL_STRING("FUNC \"VOLT AC\"", s);
    TEST_ASSERT_TRUE(lu_json_str(j, "x", s, sizeof s));
    TEST_ASSERT_EQUAL_STRING("a\\b", s);
    TEST_ASSERT_TRUE(lu_json_int(j, "id", &v));
    TEST_ASSERT_EQUAL_INT(42, v);
    TEST_ASSERT_TRUE(lu_json_int(j, "n", &v));
    TEST_ASSERT_EQUAL_INT(-3, v);
    TEST_ASSERT_FALSE(lu_json_str(j, "missing", s, sizeof s));
    TEST_ASSERT_FALSE(lu_json_int(j, "t", &v));                       /* a string, not a number */
    TEST_ASSERT_FALSE(lu_json_str("{\"t\":\"unterminated", "t", s, sizeof s));
}

static void test_state_fields(void)
{
    const char *st = "fn=VOLT AC;range=2;auto=1;baud=19200;wifi=0;setup=3;cfg=1a2b3c4d";
    char v[16];
    TEST_ASSERT_TRUE(lu_state_get(st, "fn", v, sizeof v));
    TEST_ASSERT_EQUAL_STRING("VOLT AC", v);
    TEST_ASSERT_TRUE(lu_state_get(st, "cfg", v, sizeof v));
    TEST_ASSERT_EQUAL_STRING("1a2b3c4d", v);
    TEST_ASSERT_EQUAL_INT(19200, lu_state_int(st, "baud", -1));
    TEST_ASSERT_EQUAL_INT(3, lu_state_int(st, "setup", -1));
    TEST_ASSERT_EQUAL_INT(-1, lu_state_int(st, "nope", -1));
    TEST_ASSERT_FALSE(lu_state_get(st, "ange", v, sizeof v));        /* whole keys only */
}

/* OpenOWON talking but sending no link records (something turned link mode
 * off: a Live view's SYST:LINK OFF through the C3's USB) is claimed again,
 * at most once per LU_RECLAIM_MS. */
void test_reclaim_when_records_stop(void)
{
    TEST_ASSERT_FALSE(lu_reclaim_due(10000, 9000, 0));         /* a record 1 s ago */
    TEST_ASSERT_TRUE(lu_reclaim_due(10000, 6000, 0));          /* none for 4 s */
    TEST_ASSERT_FALSE(lu_reclaim_due(10000, 6000, 8000));      /* claimed 2 s ago: wait */
    TEST_ASSERT_TRUE(lu_reclaim_due(12000, 6000, 8000));       /* and again */
    TEST_ASSERT_FALSE(lu_reclaim_due(5, 0xFFFFFF00u, 0));      /* across the wrap: 261 ms */
}

/* Transmit power: 0.25 dBm steps, 2..20 dBm; a trial yields its level n
 * times, then -1 (the glue goes back to the saved level). */
static void test_tx_power_clamp(void)
{
    TEST_ASSERT_EQUAL_INT(8, lu_txq_clamp(0));
    TEST_ASSERT_EQUAL_INT(8, lu_txq_clamp(-5));
    TEST_ASSERT_EQUAL_INT(20, lu_txq_clamp(20));
    TEST_ASSERT_EQUAL_INT(80, lu_txq_clamp(200));
}

static void test_tx_power_trial(void)
{
    lu_trial_t t = { 0 };
    TEST_ASSERT_FALSE(t.active);
    lu_trial_start(&t, 52, 3);
    TEST_ASSERT_TRUE(t.active);
    TEST_ASSERT_EQUAL_INT(52, lu_trial_next(&t));
    TEST_ASSERT_EQUAL_INT(52, lu_trial_next(&t));
    TEST_ASSERT_EQUAL_INT(52, lu_trial_next(&t));
    TEST_ASSERT_EQUAL_INT(-1, lu_trial_next(&t));
    TEST_ASSERT_FALSE(t.active);
    TEST_ASSERT_EQUAL_INT(-1, lu_trial_next(&t));            /* stays done */
    lu_trial_start(&t, 200, 0);                              /* clamped level, at least one join */
    TEST_ASSERT_EQUAL_INT(80, lu_trial_next(&t));
    TEST_ASSERT_EQUAL_INT(-1, lu_trial_next(&t));
    lu_trial_start(&t, 20, 99);                              /* at most LU_TRIAL_MAX joins */
    int n = 0;
    while (lu_trial_next(&t) >= 0) n++;
    TEST_ASSERT_EQUAL_INT(LU_TRIAL_MAX, n);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_allowlist_takes_the_front_panel_commands);
    RUN_TEST(test_allowlist_refuses_anything_that_writes_the_factory_page);
    RUN_TEST(test_allowlist_takes_sigrok_and_saved_readings);
    RUN_TEST(test_lines_split_on_any_line_end);
    RUN_TEST(test_lines_join_across_reads);
    RUN_TEST(test_lines_drop_an_overlong_line_whole);
    RUN_TEST(test_esp_app_image);
    RUN_TEST(test_json_escape);
    RUN_TEST(test_json_fields);
    RUN_TEST(test_state_fields);
    RUN_TEST(test_reclaim_when_records_stop);
    RUN_TEST(test_tx_power_clamp);
    RUN_TEST(test_tx_power_trial);
    return UNITY_END();
}
