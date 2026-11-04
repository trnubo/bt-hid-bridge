#include <string.h>

#include "core/log_stream.h"
#include "core/proto_payload.h"
#include "unity.h"

static frame_queue_t q;

void setUp(void) {
    fq_init(&q);
    log_stream_set_enabled(true);
}

void tearDown(void) {
    log_stream_set_enabled(false);
}

static void test_disabled_is_noop(void) {
    log_stream_set_enabled(false);
    log_stream_push(&q, LOG_LEVEL_INFO, "x", 1);
    TEST_ASSERT_EQUAL_size_t(0, fq_count(&q));
    TEST_ASSERT_FALSE(log_stream_enabled());
}

static void test_short_line_one_event(void) {
    log_stream_push(&q, LOG_LEVEL_WARN, "hello", 5);
    TEST_ASSERT_EQUAL_size_t(1, fq_count(&q));
    const uint8_t *f = fq_peek(&q);
    TEST_ASSERT_EQUAL_UINT8(PROTO_TYPE_EVENT, f[0]);
    TEST_ASSERT_EQUAL_UINT8(PROTO_EVT_LOG, f[1]);
    TEST_ASSERT_EQUAL_UINT8(7, f[4]);
    TEST_ASSERT_EQUAL_UINT8(LOG_LEVEL_WARN, f[5]);
    TEST_ASSERT_EQUAL_UINT8(0, f[6]);
    TEST_ASSERT_EQUAL_MEMORY("hello", f + 7, 5);
}

static void test_long_line_split_with_more_flag(void) {
    char line[LOG_LINE_MAX];
    for (size_t i = 0; i < sizeof line; i++) line[i] = (char)('a' + i % 26);
    log_stream_push(&q, LOG_LEVEL_INFO, line, sizeof line); // 120 = 57 + 57 + 6
    TEST_ASSERT_EQUAL_size_t(3, fq_count(&q));

    char rebuilt[sizeof line];
    size_t got = 0;
    for (int i = 0; i < 3; i++) {
        const uint8_t *f = fq_peek(&q);
        size_t text = (size_t)f[4] - 2u;
        TEST_ASSERT_EQUAL_UINT8(i < 2 ? PROTO_LOG_FLAG_MORE : 0, f[6]);
        memcpy(rebuilt + got, f + 7, text);
        got += text;
        fq_pop(&q);
    }
    TEST_ASSERT_EQUAL_size_t(sizeof line, got);
    TEST_ASSERT_EQUAL_MEMORY(line, rebuilt, sizeof line);
}

static void test_exact_chunk_boundary(void) {
    char line[PROTO_LOG_TEXT_MAX];
    memset(line, 'z', sizeof line);
    log_stream_push(&q, LOG_LEVEL_INFO, line, sizeof line);
    TEST_ASSERT_EQUAL_size_t(1, fq_count(&q));
    TEST_ASSERT_EQUAL_UINT8(0, fq_peek(&q)[6]);
}

static void test_empty_line_still_sent(void) {
    log_stream_push(&q, LOG_LEVEL_INFO, "", 0);
    TEST_ASSERT_EQUAL_size_t(1, fq_count(&q));
    TEST_ASSERT_EQUAL_UINT8(2, fq_peek(&q)[4]);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_disabled_is_noop);
    RUN_TEST(test_short_line_one_event);
    RUN_TEST(test_long_line_split_with_more_flag);
    RUN_TEST(test_exact_chunk_boundary);
    RUN_TEST(test_empty_line_still_sent);
    return UNITY_END();
}
