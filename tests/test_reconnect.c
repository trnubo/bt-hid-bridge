#include <string.h>

#include "core/reconnect.h"
#include "unity.h"

static reconnect_t r;
static const uint8_t A[6] = {1, 2, 3, 4, 5, 6};
static const uint8_t B[6] = {6, 5, 4, 3, 2, 1};

void setUp(void) {
    reconnect_init(&r);
}

void tearDown(void) {
}

static void test_grace_then_page(void) {
    uint8_t a[6];
    reconnect_want(&r, A, 1000);
    TEST_ASSERT_FALSE(reconnect_due(&r, 1000 + RECONNECT_GRACE_MS - 1, true, a));
    TEST_ASSERT_TRUE(reconnect_due(&r, 1000 + RECONNECT_GRACE_MS, true, a));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(A, a, 6);
    TEST_ASSERT_FALSE(reconnect_due(&r, 1000 + RECONNECT_GRACE_MS, true, a)); // busy
}

static void test_device_comes_back_by_itself(void) {
    uint8_t a[6];
    reconnect_want(&r, A, 0);
    reconnect_cancel(&r, A); // it paged us during the grace period
    TEST_ASSERT_FALSE(reconnect_due(&r, RECONNECT_GRACE_MS * 2, true, a));
    TEST_ASSERT_FALSE(reconnect_active(&r, A));
}

static void test_backoff_doubles_and_caps(void) {
    uint8_t a[6];
    uint32_t t = RECONNECT_GRACE_MS;
    reconnect_want(&r, A, 0);
    uint32_t expect = RECONNECT_BACKOFF_MIN_MS;
    for (int i = 0; i < 10; i++) {
        TEST_ASSERT_TRUE(reconnect_due(&r, t, true, a));
        reconnect_result(&r, A, false, t);
        TEST_ASSERT_FALSE(reconnect_due(&r, t + expect - 1, true, a));
        t += expect;
        expect = expect * 2 > RECONNECT_BACKOFF_MAX_MS ? RECONNECT_BACKOFF_MAX_MS : expect * 2;
    }
    TEST_ASSERT_EQUAL_UINT32(RECONNECT_BACKOFF_MAX_MS, r.e[0].backoff_ms);
}

static void test_success_stops(void) {
    uint8_t a[6];
    reconnect_want(&r, A, 0);
    TEST_ASSERT_TRUE(reconnect_due(&r, RECONNECT_GRACE_MS, true, a));
    reconnect_result(&r, A, true, RECONNECT_GRACE_MS + 500);
    TEST_ASSERT_FALSE(reconnect_active(&r, A));
    TEST_ASSERT_FALSE(r.busy);
}

static void test_gives_up_after_window(void) {
    uint8_t a[6];
    reconnect_want(&r, A, 0);
    TEST_ASSERT_FALSE(reconnect_due(&r, RECONNECT_WINDOW_MS, true, a));
    TEST_ASSERT_FALSE(reconnect_active(&r, A));
}

static void test_deferred_while_cannot_page(void) {
    uint8_t a[6];
    reconnect_want(&r, A, 0);
    TEST_ASSERT_FALSE(reconnect_due(&r, RECONNECT_GRACE_MS, false, a)); // e.g. pairing
    TEST_ASSERT_FALSE(r.busy);
    TEST_ASSERT_TRUE(reconnect_due(&r, RECONNECT_GRACE_MS + 10, true, a));
}

static void test_one_at_a_time_longest_waiting_first(void) {
    uint8_t a[6];
    reconnect_want(&r, B, 100);
    reconnect_want(&r, A, 0);
    TEST_ASSERT_TRUE(reconnect_due(&r, 10000, true, a));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(A, a, 6);
    TEST_ASSERT_FALSE(reconnect_due(&r, 10000, true, a));
    reconnect_result(&r, A, false, 10000);
    TEST_ASSERT_TRUE(reconnect_due(&r, 10000, true, a));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(B, a, 6);
}

static void test_lost_result_times_out(void) {
    uint8_t a[6];
    reconnect_want(&r, A, 0);
    TEST_ASSERT_TRUE(reconnect_due(&r, RECONNECT_GRACE_MS, true, a));
    uint32_t t = RECONNECT_GRACE_MS + RECONNECT_ATTEMPT_MAX_MS;
    TEST_ASSERT_FALSE(reconnect_due(&r, t - 1, true, a));
    // Overdue: counted as a failure, backoff applies before the next page.
    TEST_ASSERT_FALSE(reconnect_due(&r, t, true, a));
    TEST_ASSERT_FALSE(r.busy);
    TEST_ASSERT_TRUE(reconnect_due(&r, t + RECONNECT_BACKOFF_MIN_MS, true, a));
}

static void test_cancel_while_busy_frees(void) {
    uint8_t a[6];
    reconnect_want(&r, A, 0);
    reconnect_want(&r, B, 0);
    TEST_ASSERT_TRUE(reconnect_due(&r, RECONNECT_GRACE_MS, true, a));
    reconnect_cancel(&r, a); // forgotten, or it connected to us meanwhile
    TEST_ASSERT_TRUE(reconnect_due(&r, RECONNECT_GRACE_MS, true, a));
}

static void test_want_again_restarts_window(void) {
    uint8_t a[6];
    reconnect_want(&r, A, 0);
    reconnect_want(&r, A, RECONNECT_WINDOW_MS - 1000); // new link loss
    TEST_ASSERT_FALSE(reconnect_due(&r, RECONNECT_WINDOW_MS, true, a)); // grace again
    TEST_ASSERT_TRUE(reconnect_active(&r, A));
    TEST_ASSERT_EQUAL_UINT8(1, (uint8_t)(r.e[0].active + r.e[1].active)); // one entry
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_grace_then_page);
    RUN_TEST(test_device_comes_back_by_itself);
    RUN_TEST(test_backoff_doubles_and_caps);
    RUN_TEST(test_success_stops);
    RUN_TEST(test_gives_up_after_window);
    RUN_TEST(test_deferred_while_cannot_page);
    RUN_TEST(test_one_at_a_time_longest_waiting_first);
    RUN_TEST(test_lost_result_times_out);
    RUN_TEST(test_cancel_while_busy_frees);
    RUN_TEST(test_want_again_restarts_window);
    return UNITY_END();
}
