/* esp32/lib/linkproto: splitting the meter's link stream (records) from
 * everything else (replies, bootloader bytes), byte-exact. */
#include <unity.h>
#include <stdio.h>
#include <string.h>

#include "linkproto.h"

static char evlog[4096];
static uint8_t passed[1024];
static size_t npassed;
static lp_reading_t last_r;
static int nr;

static void ev(const char *s) { strncat(evlog, s, sizeof evlog - strlen(evlog) - 1); }
static void on_reading(void *c, const lp_reading_t *r)
{
    (void)c;
    char b[160];
    snprintf(b, sizeof b, "R%lu/%s/%d/%lx/%g/%d/%g|", (unsigned long)r->seq, r->fn, r->range,
             (unsigned long)r->flags, r->value, r->has_sec, r->sec);
    ev(b);
    last_r = *r;
    nr++;
}
static void on_display(void *c, const char *const f[4])
{
    (void)c;
    char b[160];
    snprintf(b, sizeof b, "D%s/%s/%s/%s|", f[0], f[1], f[2], f[3]);
    ev(b);
}
static void on_state(void *c, const char *t) { (void)c; ev("S"); ev(t); ev("|"); }
static void on_pass(void *c, const uint8_t *b, size_t n)
{
    (void)c;
    memcpy(passed + npassed, b, n);
    npassed += n;
}
static void on_line(void *c, const char *l) { (void)c; ev("L"); ev(l); ev("|"); }

static const lp_cb_t cb = { NULL, on_reading, on_display, on_state, on_pass, on_line };
static lp_t p;

void setUp(void)
{
    evlog[0] = 0;
    npassed = 0;
    nr = 0;
    lp_init(&p, &cb);
}
void tearDown(void) {}

static void feed(const char *s, size_t n) { lp_feed(&p, (const uint8_t *)s, n); }

static const char stream[] =
    "\x1eR,1,VOLT,2,10,1.2345000E+00\r\n"
    "OK\r\n"
    "\x1eS,fn=VOLT;range=2\r\n"
    "\x1e" "D,1.2345,V,5 V,AUTO\r\n"
    "\x1eR,2,VOLT AC,1,11,2.0000000E-01,5.0002000E+01\r\n";

static void test_record_split_everywhere(void)
{
    size_t n = sizeof stream - 1;
    feed(stream, n);
    char whole[4096];
    snprintf(whole, sizeof whole, "%s", evlog);
    TEST_ASSERT_EQUAL_size_t(4, npassed);
    for (size_t k = 1; k < n; k++) {
        setUp();
        feed(stream, k);
        feed(stream + k, n - k);
        TEST_ASSERT_EQUAL_STRING(whole, evlog);
        TEST_ASSERT_EQUAL_size_t(4, npassed);
        TEST_ASSERT_EQUAL_MEMORY("OK\r\n", passed, 4);
    }
}

static void test_reply_between_records_passes_through(void)
{
    feed(stream, sizeof stream - 1);
    TEST_ASSERT_EQUAL_MEMORY("OK\r\n", passed, 4);
    TEST_ASSERT_NOT_NULL(strstr(evlog, "LOK|"));
    TEST_ASSERT_NOT_NULL(strstr(evlog, "Sfn=VOLT;range=2|"));
    TEST_ASSERT_NOT_NULL(strstr(evlog, "D1.2345/V/5 V/AUTO|"));
}

static void test_binary_passes_untouched(void)
{
    uint8_t b[256];
    size_t n = 0;
    for (int i = 0; i < 256; i++) if (i != 0x1e) b[n++] = (uint8_t)i;
    lp_feed(&p, b, n);
    TEST_ASSERT_EQUAL_size_t(n, npassed);
    TEST_ASSERT_EQUAL_MEMORY(b, passed, n);
    TEST_ASSERT_EQUAL_INT(0, nr);
}

static void test_record_inside_a_line_keeps_the_line(void)
{
    feed("AB", 2);
    feed("\x1eS,x=1\r\n", 8);
    feed("C\r\n", 3);
    TEST_ASSERT_EQUAL_MEMORY("ABC\r\n", passed, 5);
    TEST_ASSERT_NOT_NULL(strstr(evlog, "LABC|"));
}

static void test_overlong_record_dropped(void)
{
    char b[400];
    int n = snprintf(b, sizeof b, "\x1eR,");
    while (n < 320) b[n++] = 'x';
    n += snprintf(b + n, sizeof b - (size_t)n, "\r\n\x1eR,2,RES,0,10,1.0E+03\r\n");
    feed(b, (size_t)n);
    TEST_ASSERT_EQUAL_INT(1, nr);
    TEST_ASSERT_EQUAL_UINT32(2, last_r.seq);
    TEST_ASSERT_EQUAL_UINT32(1, p.bad);
    TEST_ASSERT_EQUAL_size_t(0, npassed);
}

static void test_parse_R_with_and_without_sec(void)
{
    feed(stream, sizeof stream - 1);
    TEST_ASSERT_EQUAL_INT(2, nr);
    TEST_ASSERT_EQUAL_STRING("VOLT AC", last_r.fn);
    TEST_ASSERT_EQUAL_INT(1, last_r.range);
    TEST_ASSERT_EQUAL_HEX32(0x11, last_r.flags);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 0.2, last_r.value);
    TEST_ASSERT_TRUE(last_r.has_sec);
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, 50.002, last_r.sec);
    setUp();
    feed("\x1eR,7,VOLT,2,0,1.5E+00\r\n", 23);
    TEST_ASSERT_FALSE(last_r.has_sec);
    feed("\x1eR,bad\r\n", 8);                           /* malformed: counted, ignored */
    TEST_ASSERT_EQUAL_INT(1, nr);
    TEST_ASSERT_EQUAL_UINT32(1, p.bad);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_record_split_everywhere);
    RUN_TEST(test_reply_between_records_passes_through);
    RUN_TEST(test_binary_passes_untouched);
    RUN_TEST(test_record_inside_a_line_keeps_the_line);
    RUN_TEST(test_overlong_record_dropped);
    RUN_TEST(test_parse_R_with_and_without_sec);
    return UNITY_END();
}
