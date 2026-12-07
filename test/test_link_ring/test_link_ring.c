/* esp32/lib/ring: the readings backlog and the WebSocket frame that carries
 * readings to the page. The frame vector here is repeated in the page's
 * tests (esp32/web/test), so both ends agree byte for byte. */
#include <unity.h>
#include <string.h>

#include "ring.h"

void setUp(void) {}
void tearDown(void) {}

static void test_ring_overwrites_oldest(void)
{
    rg_item_t mem[4];
    rg_t r;
    rg_init(&r, mem, 4);
    for (uint32_t i = 0; i < 6; i++) { rg_item_t it = { i, (float)i, 0, 0 }; rg_push(&r, &it); }
    TEST_ASSERT_EQUAL_UINT32(4, rg_count(&r));
    rg_item_t o;
    TEST_ASSERT_TRUE(rg_at(&r, 0, &o));
    TEST_ASSERT_EQUAL_UINT32(2, o.seq);
    TEST_ASSERT_TRUE(rg_at(&r, 3, &o));
    TEST_ASSERT_EQUAL_UINT32(5, o.seq);
    TEST_ASSERT_FALSE(rg_at(&r, 4, &o));
}

static const uint8_t vec[] = {
    0x01, 0x64, 0x00, 0x00, 0x00, 0x03, 0x00,
    0x00, 0x00, 0xC0, 0x3F,  0x00, 0x00, 0x00, 0x00,  0x10, 0x00,
    0x00, 0x00, 0x10, 0xC0,  0x00, 0x00, 0x48, 0x42,  0x11, 0x01,
    0x00, 0x00, 0x40, 0x40,  0x00, 0x00, 0x00, 0x00,  0x00, 0xFF,
};

static void test_frame_layout_bytes(void)
{
    rg_item_t it[3] = { { 100, 1.5f, 0.0f, 0x10 }, { 101, -2.25f, 50.0f, 0x11 }, { 400, 3.0f, 0.0f, 0x00 } };
    uint8_t out[64];
    size_t n = rg_frame(it, 3, out, sizeof out);
    TEST_ASSERT_EQUAL_size_t(sizeof vec, n);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(vec, out, sizeof vec);
}

static void test_frame_seq_gap(void)
{
    rg_item_t it[2] = { { 7, 1, 0, 0 }, { 7 + 1000, 2, 0, 0 } };
    uint8_t out[64];
    TEST_ASSERT_EQUAL_size_t(7 + 20, rg_frame(it, 2, out, sizeof out));
    TEST_ASSERT_EQUAL_HEX8(0xFF, out[7 + 19]);             /* 255: a gap of 255 or more */
    TEST_ASSERT_EQUAL_size_t(0, rg_frame(it, 2, out, 20));  /* too small: nothing */
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_ring_overwrites_oldest);
    RUN_TEST(test_frame_layout_bytes);
    RUN_TEST(test_frame_seq_gap);
    return UNITY_END();
}
