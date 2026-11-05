// Battery levels (core/battery.h): percent conversion, age, last-known table.
#include "core/battery.h"
#include "unity.h"

void setUp(void) {
}

void tearDown(void) {
}

static void test_percent(void) {
    TEST_ASSERT_EQUAL(51, battery_percent(51, 0, 255, true)); // state of charge: percent already
    TEST_ASSERT_EQUAL(100, battery_percent(255, 0, 255, true)); // clamped
    TEST_ASSERT_EQUAL(50, battery_percent(128, 0, 255, false));
    TEST_ASSERT_EQUAL(100, battery_percent(100, 0, 100, false));
    TEST_ASSERT_EQUAL(0, battery_percent(-5, 0, 100, false));
    TEST_ASSERT_EQUAL(40, battery_percent(40, 5, 5, false)); // no range: as is
}

static void test_update_and_age(void) {
    battery_t b;
    battery_init(&b);
    TEST_ASSERT_EQUAL(BATTERY_UNKNOWN, b.level);
    TEST_ASSERT_EQUAL(BATTERY_AGE_UNKNOWN, battery_age_s(&b, 1000));
    TEST_ASSERT_TRUE(battery_update(&b, 80, false, 1000));
    TEST_ASSERT_FALSE(battery_update(&b, 80, false, 61000));
    TEST_ASSERT_EQUAL(0, battery_age_s(&b, 61000));
    TEST_ASSERT_EQUAL(90, battery_age_s(&b, 151000));
    TEST_ASSERT_TRUE(battery_update(&b, 80, true, 2000));
    TEST_ASSERT_TRUE(battery_update(&b, 200, true, 2000));
    TEST_ASSERT_EQUAL(100, b.level);
    TEST_ASSERT_EQUAL(BATTERY_AGE_UNKNOWN - 1u, battery_age_s(&b, 2000u + 70000000u)); // saturates
}

static void test_table(void) {
    battery_table_t t;
    battery_table_init(&t);
    const uint8_t a[6] = {1, 2, 3, 4, 5, 6};
    battery_t b;
    battery_init(&b);
    battery_table_store(&t, a, &b); // unknown: not stored
    TEST_ASSERT_NULL(battery_table_get(&t, a));
    battery_update(&b, 42, false, 100);
    battery_table_store(&t, a, &b);
    TEST_ASSERT_EQUAL(42, battery_table_get(&t, a)->level);
    battery_update(&b, 41, false, 200);
    battery_table_store(&t, a, &b);
    TEST_ASSERT_EQUAL(41, battery_table_get(&t, a)->level);
    // Full: oldest slots are replaced in turn, nothing overflows.
    for (uint8_t i = 0; i < 3u * BONDS_MAX; i++) {
        const uint8_t x[6] = {9, 9, 9, 9, 9, i};
        battery_table_store(&t, x, &b);
    }
    battery_table_forget(&t, a);
    TEST_ASSERT_NULL(battery_table_get(&t, a));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_percent);
    RUN_TEST(test_update_and_age);
    RUN_TEST(test_table);
    return UNITY_END();
}
