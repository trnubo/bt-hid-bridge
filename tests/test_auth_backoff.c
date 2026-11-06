// Backoff after failed authentication (core/auth_backoff.h, SEC-7, G12).
#include "core/auth_backoff.h"
#include "unity.h"

static auth_backoff_t b;
static const uint8_t A[6] = {0xDC, 0x2C, 0x26, 0xA1, 0xB2, 0xC3};
static const uint8_t B[6] = {0x70, 0xF0, 0x87, 0x03, 0x26, 0xD0};

void setUp(void) {
    auth_backoff_init(&b);
}

void tearDown(void) {
}

static void test_nothing_blocked_at_start(void) {
    TEST_ASSERT_FALSE(auth_backoff_blocked(&b, A, 0));
    TEST_ASSERT_FALSE(auth_backoff_blocked(&b, A, 123456));
}

static void test_doubles_per_failure(void) {
    uint32_t t = 1000;
    TEST_ASSERT_EQUAL_UINT32(2000, auth_backoff_failed(&b, A, t));
    TEST_ASSERT_TRUE(auth_backoff_blocked(&b, A, t + 1999));
    TEST_ASSERT_FALSE(auth_backoff_blocked(&b, A, t + 2000));
    TEST_ASSERT_FALSE(auth_backoff_blocked(&b, B, t + 1)); // others unaffected
    t += 2000;
    TEST_ASSERT_EQUAL_UINT32(4000, auth_backoff_failed(&b, A, t));
    t += 4000;
    TEST_ASSERT_EQUAL_UINT32(8000, auth_backoff_failed(&b, A, t));
}

static void test_capped(void) {
    uint32_t t = 0, wait = 0;
    for (int i = 0; i < 20; i++) {
        t += 61000; // keep under the global cap: one failure a minute
        wait = auth_backoff_failed(&b, A, t);
    }
    TEST_ASSERT_EQUAL_UINT32(AUTH_BACKOFF_MAX_MS, wait);
}

static void test_success_resets(void) {
    auth_backoff_failed(&b, A, 0);
    auth_backoff_failed(&b, A, 5000);
    auth_backoff_succeeded(&b, A);
    TEST_ASSERT_FALSE(auth_backoff_blocked(&b, A, 5001));
    TEST_ASSERT_EQUAL_UINT32(2000, auth_backoff_failed(&b, A, 6000));
}

static void test_same_attempt_counts_once(void) {
    TEST_ASSERT_EQUAL_UINT32(2000, auth_backoff_failed(&b, A, 0));
    // The authentication the refused pairing was for fails right after it.
    TEST_ASSERT_EQUAL_UINT32(1500, auth_backoff_failed(&b, A, 500));
    TEST_ASSERT_EQUAL_UINT32(4000, auth_backoff_failed(&b, A, 3000)); // the next attempt
}

static void test_global_cap(void) {
    uint8_t addr[6] = {1, 2, 3, 4, 5, 0};
    for (uint8_t i = 0; i < AUTH_GLOBAL_MAX; i++) {
        addr[5] = i;
        auth_backoff_failed(&b, addr, 1000u + i * 100u);
    }
    // Everyone waits for the rest of the minute, even addresses that never failed.
    TEST_ASSERT_TRUE(auth_backoff_blocked(&b, B, 5000));
    TEST_ASSERT_TRUE(auth_backoff_blocked(&b, B, 1000 + AUTH_GLOBAL_WINDOW_MS - 1));
    TEST_ASSERT_FALSE(auth_backoff_blocked(&b, B, 1000 + AUTH_GLOBAL_WINDOW_MS));
}

static void test_below_global_cap(void) {
    uint8_t addr[6] = {1, 2, 3, 4, 5, 0};
    for (uint8_t i = 0; i + 1u < AUTH_GLOBAL_MAX; i++) {
        addr[5] = i;
        auth_backoff_failed(&b, addr, 1000u + i * 100u);
    }
    TEST_ASSERT_FALSE(auth_backoff_blocked(&b, B, 5000));
}

static void test_table_full_reuses_oldest(void) {
    uint8_t addr[6] = {9, 9, 9, 9, 9, 0};
    for (uint8_t i = 0; i < AUTH_BACKOFF_SLOTS + 1u; i++) {
        addr[5] = i;
        auth_backoff_failed(&b, addr, 61000u * (i + 1u)); // under the global cap
    }
    addr[5] = 0; // the oldest was replaced
    TEST_ASSERT_FALSE(auth_backoff_blocked(&b, addr, 61000u * (AUTH_BACKOFF_SLOTS + 1u)));
    addr[5] = (uint8_t)AUTH_BACKOFF_SLOTS; // the newest is still blocked
    TEST_ASSERT_TRUE(auth_backoff_blocked(&b, addr, 61000u * (AUTH_BACKOFF_SLOTS + 1u) + 1u));
}

static void test_wraparound(void) {
    uint32_t t = 0xFFFFF000u;
    auth_backoff_failed(&b, A, t);
    TEST_ASSERT_TRUE(auth_backoff_blocked(&b, A, t + 1000u)); // wraps past zero
    TEST_ASSERT_FALSE(auth_backoff_blocked(&b, A, t + 2000u));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_nothing_blocked_at_start);
    RUN_TEST(test_doubles_per_failure);
    RUN_TEST(test_capped);
    RUN_TEST(test_success_resets);
    RUN_TEST(test_same_attempt_counts_once);
    RUN_TEST(test_global_cap);
    RUN_TEST(test_below_global_cap);
    RUN_TEST(test_table_full_reuses_oldest);
    RUN_TEST(test_wraparound);
    return UNITY_END();
}
