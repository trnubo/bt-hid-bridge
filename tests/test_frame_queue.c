#include <string.h>

#include "core/frame_queue.h"
#include "unity.h"

static frame_queue_t q;

void setUp(void) {
    fq_init(&q);
}

void tearDown(void) {
}

static proto_frame_t response(uint8_t seq) {
    return (proto_frame_t){.type = PROTO_TYPE_RESPONSE, .cmd = 1, .seq = seq};
}

static void test_empty(void) {
    TEST_ASSERT_NULL(fq_peek(&q));
    TEST_ASSERT_EQUAL_size_t(0, fq_count(&q));
    fq_pop(&q); // harmless
    TEST_ASSERT_EQUAL_size_t(0, fq_count(&q));
}

static void test_fifo_order_and_encoding(void) {
    proto_frame_t a = response(1), b = response(2);
    a.len = 1;
    a.payload[0] = 0x55;
    TEST_ASSERT_TRUE(fq_push_response(&q, &a));
    TEST_ASSERT_TRUE(fq_push_response(&q, &b));
    const uint8_t *f = fq_peek(&q);
    TEST_ASSERT_EQUAL_UINT8(PROTO_TYPE_RESPONSE, f[0]);
    TEST_ASSERT_EQUAL_UINT8(1, f[2]);
    TEST_ASSERT_EQUAL_UINT8(1, f[4]);
    TEST_ASSERT_EQUAL_UINT8(0x55, f[5]);
    fq_pop(&q);
    TEST_ASSERT_EQUAL_UINT8(2, fq_peek(&q)[2]);
}

static void test_events_leave_room_for_responses(void) {
    const uint8_t p[] = {1};
    size_t pushed = 0;
    while (fq_push_event(&q, PROTO_EVT_LOG, p, sizeof p)) pushed++;
    TEST_ASSERT_EQUAL_size_t(FQ_SLOTS - FQ_RESPONSE_RESERVE - FQ_EVENT_RESERVE, pushed);
    TEST_ASSERT_EQUAL_UINT32(1, q.dropped);
    // Other events still fit after a log burst (e.g. PAIRING_PASSKEY)...
    for (size_t i = 0; i < FQ_EVENT_RESERVE; i++) {
        TEST_ASSERT_TRUE(fq_push_event(&q, PROTO_EVT_PAIRING_PASSKEY, p, sizeof p));
    }
    TEST_ASSERT_FALSE(fq_push_event(&q, PROTO_EVT_DEVICE_STATE, p, sizeof p));
    // ...and responses after that.
    proto_frame_t r = response(9);
    TEST_ASSERT_TRUE(fq_push_response(&q, &r));
    TEST_ASSERT_TRUE(fq_push_response(&q, &r));
    TEST_ASSERT_FALSE(fq_push_response(&q, &r));
    TEST_ASSERT_EQUAL_UINT32(3, q.dropped);
}

static void test_event_seq_increments_even_on_drop(void) {
    const uint8_t p[] = {1};
    for (size_t i = 0; i < FQ_SLOTS; i++) (void)fq_push_event(&q, PROTO_EVT_LOG, p, 1);
    // Some queued, the rest dropped; seq counted every one, so the next
    // queued event gets seq FQ_SLOTS.
    while (fq_count(&q) > 0) fq_pop(&q);
    TEST_ASSERT_TRUE(fq_push_event(&q, PROTO_EVT_LOG, p, 1));
    const uint8_t *f = fq_peek(&q);
    TEST_ASSERT_EQUAL_UINT8(PROTO_TYPE_EVENT, f[0]);
    TEST_ASSERT_EQUAL_UINT8(PROTO_EVT_LOG, f[1]);
    TEST_ASSERT_EQUAL_UINT8((uint8_t)FQ_SLOTS, f[2]);
}

static void test_wraparound(void) {
    const uint8_t p[] = {0};
    for (int round = 0; round < 3 * (int)FQ_SLOTS; round++) {
        TEST_ASSERT_TRUE(fq_push_event(&q, PROTO_EVT_LOG, p, 1));
        TEST_ASSERT_EQUAL_UINT8((uint8_t)round, fq_peek(&q)[2]);
        fq_pop(&q);
    }
    TEST_ASSERT_EQUAL_size_t(0, fq_count(&q));
}

static void test_oversized_event_payload_clamped(void) {
    uint8_t big[100];
    memset(big, 0x11, sizeof big);
    TEST_ASSERT_TRUE(fq_push_event(&q, PROTO_EVT_LOG, big, sizeof big));
    TEST_ASSERT_EQUAL_UINT8(PROTO_PAYLOAD_MAX, fq_peek(&q)[4]);
}

static void test_clear(void) {
    proto_frame_t r = response(1);
    fq_push_response(&q, &r);
    fq_clear(&q);
    TEST_ASSERT_NULL(fq_peek(&q));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_empty);
    RUN_TEST(test_fifo_order_and_encoding);
    RUN_TEST(test_events_leave_room_for_responses);
    RUN_TEST(test_event_seq_increments_even_on_drop);
    RUN_TEST(test_wraparound);
    RUN_TEST(test_oversized_event_payload_clamped);
    RUN_TEST(test_clear);
    return UNITY_END();
}
