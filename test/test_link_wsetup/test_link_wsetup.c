/* esp32/lib/wsetup: Wi-Fi setup logic (names, saved networks, falling back
 * to setup mode) and the QR codes the ESP32 sends the meter's Wi-Fi page. */
#include <unity.h>
#include <stdio.h>
#include <string.h>

#include "qrcodegen.h"
#include "wsetup.h"

void setUp(void) {}
void tearDown(void) {}

/* ---- names and codes --------------------------------------------------------- */

static void test_node_name_rules(void)
{
    TEST_ASSERT_TRUE(ws_node_name_ok("bench-meter"));
    TEST_ASSERT_TRUE(ws_node_name_ok("a"));
    TEST_ASSERT_TRUE(ws_node_name_ok("openowon-a3f2"));
    TEST_ASSERT_TRUE(ws_node_name_ok("abcdefghijklmnopqrstuvwx"));       /* 24 */
    TEST_ASSERT_FALSE(ws_node_name_ok("abcdefghijklmnopqrstuvwxy"));     /* 25 */
    TEST_ASSERT_FALSE(ws_node_name_ok(""));
    TEST_ASSERT_FALSE(ws_node_name_ok("-bench"));
    TEST_ASSERT_FALSE(ws_node_name_ok("bench-"));
    TEST_ASSERT_FALSE(ws_node_name_ok("Bench"));
    TEST_ASSERT_FALSE(ws_node_name_ok("bench meter"));
    TEST_ASSERT_FALSE(ws_node_name_ok("bench.local"));
    TEST_ASSERT_FALSE(ws_node_name_ok("m\xc3\xa9ter"));                  /* UTF-8 */
}

static void test_default_name_from_mac(void)
{
    const uint8_t mac[6] = { 0x24, 0x0a, 0xc4, 0x11, 0xa3, 0xf2 };
    char n[WS_NAME_MAX + 1];
    ws_default_name(n, mac);
    TEST_ASSERT_EQUAL_STRING("openowon-a3f2", n);
    TEST_ASSERT_TRUE(ws_node_name_ok(n));
}

static void test_setup_network_name_and_password(void)
{
    char s[33];
    ws_ap_ssid(s, "bench-meter");
    TEST_ASSERT_EQUAL_STRING("OpenOWON-Setup-bench-meter", s);
    ws_ap_ssid(s, "abcdefghijklmnopqrstuvwx");                          /* cut to 32 */
    TEST_ASSERT_EQUAL_size_t(32, strlen(s));
    TEST_ASSERT_EQUAL_STRING("openowon", WS_AP_PASS);                 /* owner, 2026-12-08: simple, fixed */
    TEST_ASSERT_EQUAL_size_t(WS_AP_PASS_LEN, strlen(WS_AP_PASS));
    TEST_ASSERT_TRUE(strlen(WS_AP_PASS) >= 8);                           /* WPA2's minimum */
}

static void test_wifi_qr_escapes(void)
{
    char o[160];
    ws_qr_text(o, sizeof o, "OpenOWON-Setup-m", WS_AP_PASS);
    TEST_ASSERT_EQUAL_STRING("WIFI:T:WPA;S:OpenOWON-Setup-m;P:openowon;;", o);
    ws_qr_text(o, sizeof o, "ab;c", "p\"w\\");
    TEST_ASSERT_EQUAL_STRING("WIFI:T:WPA;S:ab\\;c;P:p\\\"w\\\\;;", o);
    ws_qr_text(o, sizeof o, "a:b,c", "");
    TEST_ASSERT_EQUAL_STRING("WIFI:T:nopass;S:a\\:b\\,c;;", o);
}

/* The bitmap the meter draws (SYST:LINK:QR): bit y*size+x, LSB first. */
static void test_qr_bits_match_the_encoder(void)
{
    char text[160];
    ws_qr_text(text, sizeof text, "OpenOWON-Setup-abcdefghijklmnopqrstuvwx", "k7pq29xxmn");
    uint8_t bits[WS_QR_BYTES];
    int n = ws_qr_bits(text, bits);
    TEST_ASSERT_TRUE(n >= 21 && n <= WS_QR_MAX);
    static uint8_t qr[qrcodegen_BUFFER_LEN_MAX], tmp[qrcodegen_BUFFER_LEN_MAX];
    TEST_ASSERT_TRUE(qrcodegen_encodeText(text, tmp, qr, qrcodegen_Ecc_LOW, 1, 6, qrcodegen_Mask_AUTO, true));
    TEST_ASSERT_EQUAL_INT(qrcodegen_getSize(qr), n);
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            int i = y * n + x;
            TEST_ASSERT_EQUAL_INT(qrcodegen_getModule(qr, x, y), bits[i >> 3] >> (i & 7) & 1);
        }
    char big[400];
    memset(big, 'x', 300);
    big[300] = 0;
    TEST_ASSERT_EQUAL_INT(0, ws_qr_bits(big, bits));                   /* too long for version 6 */
}

static void test_qr_command_fits_the_meter(void)
{
    uint8_t bits[WS_QR_BYTES];
    memset(bits, 0xA5, sizeof bits);
    char cmd[WS_QR_CMD_MAX];
    size_t n = ws_qr_command(cmd, sizeof cmd, 1, bits, 41);
    TEST_ASSERT_TRUE(n > 0 && n < 320);                                  /* SCPI_LINE_MAX on the meter */
    TEST_ASSERT_EQUAL_STRING_LEN("SYST:LINK:QR 1,41,\"", cmd, 19);
    TEST_ASSERT_EQUAL_CHAR('"', cmd[n - 1]);
    TEST_ASSERT_EQUAL_size_t(19 + 284 + 1, n);                          /* 211 bytes -> 284 base64 */
    uint8_t three[3] = { 'M', 'a', 'n' };
    char b[8];
    ws_base64(three, 3, b);
    TEST_ASSERT_EQUAL_STRING("TWFu", b);
    ws_base64(three, 1, b);
    TEST_ASSERT_EQUAL_STRING("TQ==", b);
}

/* ---- saved networks ------------------------------------------------------------ */

static void test_list_add_replace_and_cap_5(void)
{
    ws_list_t l = { 0 };
    char s[8];
    for (int i = 0; i < 6; i++) { snprintf(s, sizeof s, "n%d", i); ws_list_add(&l, s, "pw"); }
    TEST_ASSERT_EQUAL_UINT8(WS_NNETS, l.count);
    TEST_ASSERT_EQUAL_STRING("n5", l.n[0].ssid);                       /* newest first */
    TEST_ASSERT_EQUAL_STRING("n1", l.n[4].ssid);                       /* n0 dropped */
    ws_list_add(&l, "n3", "new");                                       /* again: replaced, to the front */
    TEST_ASSERT_EQUAL_UINT8(WS_NNETS, l.count);
    TEST_ASSERT_EQUAL_STRING("n3", l.n[0].ssid);
    TEST_ASSERT_EQUAL_STRING("new", l.n[0].pass);
    ws_list_forget(&l, "n5");
    TEST_ASSERT_EQUAL_UINT8(4, l.count);
    ws_list_move(&l, 0, 3);
    TEST_ASSERT_EQUAL_STRING("n3", l.n[3].ssid);
    TEST_ASSERT_EQUAL_INT(-1, ws_list_add(&l, "", "x"));               /* no SSID */
}

static void test_pick_strongest_saved(void)
{
    ws_list_t l = { 0 };
    ws_list_add(&l, "home", "a");
    ws_list_add(&l, "work", "b");
    ws_seen_t seen[3] = { { "cafe", -30 }, { "home", -70 }, { "work", -55 } };
    TEST_ASSERT_EQUAL_INT(0, ws_pick(&l, seen, 3));                    /* work: index 0, stronger */
    seen[2].rssi = -80;
    TEST_ASSERT_EQUAL_INT(1, ws_pick(&l, seen, 3));
    TEST_ASSERT_EQUAL_INT(-1, ws_pick(&l, seen, 1));
}

/* ---- falling back to setup mode ------------------------------------------------- */

static ws_fsm_t f;

static void test_boot_no_network_enters_setup_after_20s(void)
{
    unsigned a = ws_init(&f, true, true, 0);
    TEST_ASSERT_EQUAL_INT(WS_CONNECTING, f.mode);
    TEST_ASSERT_TRUE(a & WS_A_TRY_STA);
    TEST_ASSERT_FALSE(ws_tick(&f, 19000) & WS_A_START_AP);
    a = ws_tick(&f, 20000);
    TEST_ASSERT_TRUE(a & WS_A_START_AP);
    TEST_ASSERT_EQUAL_INT(WS_SETUP, f.mode);
}

/* A first attempt that fails (the router still holding the old connection
 * just after a restart: seen on the bench, 2026-12-04) is retried within
 * seconds, not after the 30 s retry period; a slow attempt that hasn't
 * failed is never cut short. */
static void test_failed_attempt_while_connecting_retries_quickly(void)
{
    ws_init(&f, true, true, 0);
    TEST_ASSERT_FALSE(ws_tick(&f, 10000) & WS_A_TRY_STA);              /* still trying: leave it */
    TEST_ASSERT_EQUAL_UINT(0, ws_ev_disconnected(&f, 11000));         /* that attempt failed */
    TEST_ASSERT_FALSE(ws_tick(&f, 11000 + WS_QUICK_RETRY_MS - 1) & WS_A_TRY_STA);
    TEST_ASSERT_TRUE(ws_tick(&f, 11000 + WS_QUICK_RETRY_MS) & WS_A_TRY_STA);
    TEST_ASSERT_FALSE(ws_tick(&f, 11000 + 2 * WS_QUICK_RETRY_MS) & WS_A_TRY_STA);   /* once per failure */
    TEST_ASSERT_EQUAL_INT(WS_CONNECTING, f.mode);
}

static void test_boot_with_nothing_saved_starts_in_setup(void)
{
    unsigned a = ws_init(&f, true, false, 0);
    TEST_ASSERT_EQUAL_INT(WS_SETUP, f.mode);
    TEST_ASSERT_TRUE(a & WS_A_START_AP);
    TEST_ASSERT_FALSE(ws_tick(&f, 60000) & WS_A_TRY_STA);              /* nothing to retry */
}

static void test_drop_enters_setup_after_120s(void)
{
    ws_init(&f, true, true, 0);
    ws_ev_connected(&f, 1000);
    TEST_ASSERT_EQUAL_INT(WS_CONNECTED, f.mode);
    ws_ev_disconnected(&f, 5000);
    TEST_ASSERT_EQUAL_INT(WS_CONNECTING, f.mode);
    TEST_ASSERT_FALSE(ws_tick(&f, 5000 + 119000) & WS_A_START_AP);
    TEST_ASSERT_TRUE(ws_tick(&f, 5000 + 120000) & WS_A_START_AP);
    TEST_ASSERT_EQUAL_INT(WS_SETUP, f.mode);
}

static void test_setup_retries_and_closes_on_reconnect(void)
{
    ws_init(&f, true, true, 0);
    ws_tick(&f, 20000);
    TEST_ASSERT_EQUAL_INT(WS_SETUP, f.mode);
    TEST_ASSERT_TRUE(ws_tick(&f, 50000) & WS_A_TRY_STA);               /* every 30 s */
    TEST_ASSERT_FALSE(ws_tick(&f, 60000) & WS_A_TRY_STA);
    unsigned a = ws_ev_connected(&f, 61000);
    TEST_ASSERT_TRUE(a & WS_A_STOP_AP);
    TEST_ASSERT_EQUAL_INT(WS_CONNECTED, f.mode);
}

static void test_setup_stays_while_page_active(void)
{
    ws_init(&f, true, true, 0);
    ws_tick(&f, 20000);
    ws_ev_page_active(&f, 30000);
    unsigned a = ws_ev_connected(&f, 31000);
    TEST_ASSERT_FALSE(a & WS_A_STOP_AP);
    TEST_ASSERT_EQUAL_INT(WS_SETUP, f.mode);
    TEST_ASSERT_TRUE(f.sta_up);
    TEST_ASSERT_FALSE(ws_tick(&f, 80000) & WS_A_STOP_AP);              /* page used 50 s ago */
    a = ws_tick(&f, 91000);                                             /* idle 61 s */
    TEST_ASSERT_TRUE(a & WS_A_STOP_AP);
    TEST_ASSERT_EQUAL_INT(WS_CONNECTED, f.mode);
}

static void test_failed_join_keeps_setup_and_list(void)
{
    ws_list_t l = { 0 };
    ws_list_add(&l, "home", "a");
    ws_init(&f, true, true, 0);
    ws_tick(&f, 20000);
    unsigned a = ws_join_result(&f, &l, "cafe", "wrong", false, 25000);
    TEST_ASSERT_FALSE(a & WS_A_STOP_AP);
    TEST_ASSERT_EQUAL_INT(WS_SETUP, f.mode);
    TEST_ASSERT_EQUAL_UINT8(1, l.count);
    TEST_ASSERT_EQUAL_STRING("home", l.n[0].ssid);
    ws_join_result(&f, &l, "cafe", "right", true, 26000);
    TEST_ASSERT_EQUAL_UINT8(2, l.count);
    TEST_ASSERT_EQUAL_STRING("cafe", l.n[0].ssid);
    TEST_ASSERT_TRUE(f.sta_up);
}

static void test_manual_setup_request(void)
{
    ws_init(&f, true, true, 0);
    ws_ev_connected(&f, 1000);
    unsigned a = ws_ev_setup_request(&f, 2000);
    TEST_ASSERT_TRUE(a & WS_A_START_AP);
    TEST_ASSERT_EQUAL_INT(WS_SETUP, f.mode);
    TEST_ASSERT_TRUE(f.sta_up);                                         /* still on the network too */
}

static void test_wifi_off_and_on(void)
{
    ws_init(&f, true, true, 0);
    ws_ev_connected(&f, 1000);
    unsigned a = ws_ev_wifi_on(&f, false, 2000);
    TEST_ASSERT_TRUE(a & WS_A_STOP_STA);
    TEST_ASSERT_EQUAL_INT(WS_OFF, f.mode);
    TEST_ASSERT_EQUAL_UINT(0, ws_tick(&f, 100000));
    a = ws_ev_wifi_on(&f, true, 100000);
    TEST_ASSERT_TRUE(a & WS_A_TRY_STA);
    TEST_ASSERT_EQUAL_INT(WS_CONNECTING, f.mode);
}

/* Review I5: a join drops the current station; a failed one must leave a
 * way back (the saved networks, then setup mode), never nothing. */
static void test_failed_join_while_connected_retries_then_setup(void)
{
    ws_list_t l = { 0 };
    ws_list_add(&l, "home", "a");
    ws_init(&f, true, true, 0);
    ws_ev_connected(&f, 1000);
    ws_join_start(&f, 2000);                          /* the glue disconnects to try it */
    TEST_ASSERT_FALSE(f.sta_up);
    unsigned a = ws_join_result(&f, &l, "cafe", "wrong", false, 3000);
    TEST_ASSERT_TRUE(a & WS_A_TRY_STA);               /* back to the saved ones */
    TEST_ASSERT_EQUAL_INT(WS_CONNECTING, f.mode);
    TEST_ASSERT_TRUE(ws_tick(&f, 3000 + WS_BOOT_MS) & WS_A_START_AP);   /* and if that fails, setup */
}

static void test_failed_join_in_setup_keeps_ap_after_page_idle(void)
{
    ws_list_t l = { 0 };
    ws_init(&f, true, false, 0);                      /* setup mode, nothing saved */
    ws_ev_page_active(&f, 1000);
    ws_join_start(&f, 1000);
    ws_join_result(&f, &l, "cafe", "wrong", false, 2000);
    TEST_ASSERT_FALSE(ws_tick(&f, 120000) & WS_A_STOP_AP);   /* nothing connected: stay */
    TEST_ASSERT_EQUAL_INT(WS_SETUP, f.mode);
    TEST_ASSERT_TRUE(f.ap);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_node_name_rules);
    RUN_TEST(test_default_name_from_mac);
    RUN_TEST(test_setup_network_name_and_password);
    RUN_TEST(test_wifi_qr_escapes);
    RUN_TEST(test_qr_bits_match_the_encoder);
    RUN_TEST(test_qr_command_fits_the_meter);
    RUN_TEST(test_list_add_replace_and_cap_5);
    RUN_TEST(test_pick_strongest_saved);
    RUN_TEST(test_boot_no_network_enters_setup_after_20s);
    RUN_TEST(test_failed_attempt_while_connecting_retries_quickly);
    RUN_TEST(test_boot_with_nothing_saved_starts_in_setup);
    RUN_TEST(test_drop_enters_setup_after_120s);
    RUN_TEST(test_setup_retries_and_closes_on_reconnect);
    RUN_TEST(test_setup_stays_while_page_active);
    RUN_TEST(test_failed_join_keeps_setup_and_list);
    RUN_TEST(test_manual_setup_request);
    RUN_TEST(test_wifi_off_and_on);
    RUN_TEST(test_failed_join_while_connected_retries_then_setup);
    RUN_TEST(test_failed_join_in_setup_keeps_ap_after_page_idle);
    return UNITY_END();
}
