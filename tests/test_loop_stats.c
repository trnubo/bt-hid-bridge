#include "core/loop_stats.h"
#include "unity.h"

void setUp(void) {
}

void tearDown(void) {
}

static void test_window(void) {
    loop_stats_t s;
    loop_stats_reset(&s, 1000);
    loop_stats_record(&s, 40);
    loop_stats_record(&s, 900);
    loop_stats_record(&s, 60);
    TEST_ASSERT_EQUAL_UINT32(3, s.loops);
    TEST_ASSERT_EQUAL_UINT32(900, s.max_us);
    TEST_ASSERT_EQUAL_UINT32(500, loop_stats_window_ms(&s, 1500));
    TEST_ASSERT_EQUAL_UINT8(0, loop_stats_busy_pct(&s, 1500)); // 1 ms busy of 500
    loop_stats_record(&s, 249000);
    TEST_ASSERT_EQUAL_UINT8(50, loop_stats_busy_pct(&s, 1500));
    loop_stats_record(&s, 900000);
    TEST_ASSERT_EQUAL_UINT8(100, loop_stats_busy_pct(&s, 1500)); // clamped
    TEST_ASSERT_EQUAL_UINT8(0, loop_stats_busy_pct(&s, 1000));   // empty window
    loop_stats_reset(&s, 1500);
    TEST_ASSERT_EQUAL_UINT32(0, s.loops);
    TEST_ASSERT_EQUAL_UINT32(0, s.max_us);
}

static void test_wraps_safely(void) {
    loop_stats_t s;
    loop_stats_reset(&s, UINT32_MAX - 10);
    TEST_ASSERT_EQUAL_UINT32(21, loop_stats_window_ms(&s, 10)); // ms counter wrapped
    s.loops = UINT32_MAX;
    loop_stats_record(&s, 1);
    TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, s.loops); // saturates
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_window);
    RUN_TEST(test_wraps_safely);
    return UNITY_END();
}
