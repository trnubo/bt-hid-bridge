#include <string.h>

#include "core/log.h"
#include "unity.h"

static char s_last[LOG_LINE_MAX + 8];
static size_t s_last_len;
static log_level_t s_last_level;
static int s_calls;
static uint32_t s_now;

static void sink(log_level_t level, const char *line, size_t len) {
    s_calls++;
    s_last_level = level;
    s_last_len = len;
    memcpy(s_last, line, len);
    s_last[len] = '\0';
}

static uint32_t fake_clock(void) {
    return s_now;
}

void setUp(void) {
    s_calls = 0;
    s_last_len = 0;
    s_last[0] = '\0';
    s_now = 0;
    log_init(sink, fake_clock);
}

void tearDown(void) {
}

static void test_formats_timestamp_and_level(void) {
    s_now = 12345;
    LOG_WARN("hello %d", 42);
    TEST_ASSERT_EQUAL_INT(1, s_calls);
    TEST_ASSERT_EQUAL_STRING("12.345 W hello 42", s_last);
    TEST_ASSERT_EQUAL_size_t(strlen("12.345 W hello 42"), s_last_len);
    TEST_ASSERT_EQUAL(LOG_LEVEL_WARN, s_last_level);
}

static void test_default_level_filters_debug(void) {
    LOG_DEBUG("hidden");
    TEST_ASSERT_EQUAL_INT(0, s_calls);
    LOG_INFO("shown");
    TEST_ASSERT_EQUAL_INT(1, s_calls);
}

static void test_set_level(void) {
    log_set_level(LOG_LEVEL_DEBUG);
    LOG_DEBUG("now shown");
    TEST_ASSERT_EQUAL_INT(1, s_calls);
    log_set_level(LOG_LEVEL_ERROR);
    LOG_WARN("hidden");
    TEST_ASSERT_EQUAL_INT(1, s_calls);
    TEST_ASSERT_EQUAL(LOG_LEVEL_ERROR, log_get_level());
}

static void test_long_line_truncated_and_counted(void) {
    char big[300];
    memset(big, 'x', sizeof big - 1);
    big[sizeof big - 1] = '\0';
    LOG_ERROR("%s", big);
    TEST_ASSERT_EQUAL_size_t(LOG_LINE_MAX, s_last_len);
    TEST_ASSERT_EQUAL_size_t(LOG_LINE_MAX, strlen(s_last));
    TEST_ASSERT_EQUAL_UINT32(1, log_counters()->truncated);
    TEST_ASSERT_EQUAL_UINT32(1, log_counters()->lines);
}

static void test_no_sink_counts_drop(void) {
    log_init(NULL, NULL);
    LOG_ERROR("lost");
    TEST_ASSERT_EQUAL_UINT32(1, log_counters()->dropped);
    TEST_ASSERT_EQUAL_UINT32(0, log_counters()->lines);
}

static void test_no_clock_uses_zero(void) {
    log_init(sink, NULL);
    LOG_INFO("x");
    TEST_ASSERT_EQUAL_STRING("0.000 I x", s_last);
}

static void test_invalid_level_ignored(void) {
    log_write(LOG_LEVEL_NONE, "nope");
    log_write((log_level_t)99, "nope");
    TEST_ASSERT_EQUAL_INT(0, s_calls);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_formats_timestamp_and_level);
    RUN_TEST(test_default_level_filters_debug);
    RUN_TEST(test_set_level);
    RUN_TEST(test_long_line_truncated_and_counted);
    RUN_TEST(test_no_sink_counts_drop);
    RUN_TEST(test_no_clock_uses_zero);
    RUN_TEST(test_invalid_level_ignored);
    return UNITY_END();
}
