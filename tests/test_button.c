// BOOTSEL button hold-and-release controls and the status LED patterns (M7).
#include "core/button.h"
#include "core/led_pattern.h"
#include "unity.h"

static button_t b;

void setUp(void) {
    button_init(&b, 0);
}

void tearDown(void) {
}

// Presses at `at`, holds for `ms`, returns the action on release.
static button_action_t hold(uint32_t at, uint32_t ms) {
    button_action_t a = BUTTON_ACTION_NONE;
    for (uint32_t t = at; t <= at + ms; t += 10u) {
        a = button_update(&b, true, t);
        TEST_ASSERT_EQUAL(BUTTON_ACTION_NONE, a);
    }
    for (uint32_t t = at + ms + 10u; t <= at + ms + 10u + BUTTON_DEBOUNCE_MS + 10u; t += 10u) {
        button_action_t r = button_update(&b, false, t);
        if (r != BUTTON_ACTION_NONE) a = r;
    }
    return a;
}

static void test_short_press_is_a_press(void) {
    TEST_ASSERT_EQUAL(BUTTON_ACTION_PRESS, hold(100, 300)); // confirms presence, if asked
    TEST_ASSERT_EQUAL(BUTTON_ACTION_PRESS, hold(1000, BUTTON_PAIR_MS - 100u));
}

static void test_thresholds(void) {
    TEST_ASSERT_EQUAL(BUTTON_ACTION_PAIR, hold(100, BUTTON_PAIR_MS + 100u));
    TEST_ASSERT_EQUAL(BUTTON_ACTION_PAIR, hold(20000, BUTTON_FORGET_MS - 100u));
    TEST_ASSERT_EQUAL(BUTTON_ACTION_FORGET_ALL, hold(60000, BUTTON_FORGET_MS + 100u));
    TEST_ASSERT_EQUAL(BUTTON_ACTION_FORGET_ALL, hold(100000, BUTTON_CANCEL_MS - 100u));
    TEST_ASSERT_EQUAL(BUTTON_ACTION_NONE, hold(200000, BUTTON_CANCEL_MS + 100u));
}

static void test_bounce_ignored(void) {
    // Chatter shorter than the debounce time neither presses nor releases.
    button_update(&b, true, 0);
    button_update(&b, false, 10);
    button_update(&b, true, 20);
    button_update(&b, false, 30);
    for (uint32_t t = 40; t < 200; t += 10) button_update(&b, false, t);
    TEST_ASSERT_EQUAL(BUTTON_UP, button_state(&b, 200));
    button_update(&b, true, 1000);
    for (uint32_t t = 1010; t < 1000 + BUTTON_PAIR_MS + 200u; t += 10) button_update(&b, true, t);
    // A bounce in the middle of a long hold doesn't release it.
    button_update(&b, false, 7000);
    TEST_ASSERT_EQUAL(BUTTON_ACTION_NONE, button_update(&b, true, 7020));
    TEST_ASSERT_EQUAL(BUTTON_ARMED_PAIR, button_state(&b, 7020));
}

static void test_state_changes_reported_once(void) {
    button_state_t s;
    button_update(&b, true, 0);
    button_update(&b, true, BUTTON_DEBOUNCE_MS);
    TEST_ASSERT_TRUE(button_state_changed(&b, BUTTON_DEBOUNCE_MS, &s));
    TEST_ASSERT_EQUAL(BUTTON_HELD, s);
    TEST_ASSERT_FALSE(button_state_changed(&b, 100, &s));
    TEST_ASSERT_TRUE(button_state_changed(&b, BUTTON_PAIR_MS, &s));
    TEST_ASSERT_EQUAL(BUTTON_ARMED_PAIR, s);
    TEST_ASSERT_TRUE(button_state_changed(&b, BUTTON_FORGET_MS, &s));
    TEST_ASSERT_EQUAL(BUTTON_ARMED_FORGET, s);
    TEST_ASSERT_TRUE(button_state_changed(&b, BUTTON_CANCEL_MS, &s));
    TEST_ASSERT_EQUAL(BUTTON_CANCELLED, s);
}

static void test_led_modes(void) {
    TEST_ASSERT_EQUAL(LED_HEARTBEAT, led_mode(BUTTON_UP, false, false, 0, 5000));
    TEST_ASSERT_EQUAL(LED_PAIRING, led_mode(BUTTON_UP, false, true, 0, 5000));
    TEST_ASSERT_EQUAL(LED_CONFIRM, led_mode(BUTTON_UP, false, true, 6000, 5000));
    TEST_ASSERT_EQUAL(LED_PAIRING, led_mode(BUTTON_UP, false, true, 6000, 6000)); // expired
    TEST_ASSERT_EQUAL(LED_HELD, led_mode(BUTTON_HELD, false, true, 6000, 5000));
    TEST_ASSERT_EQUAL(LED_ARMED_PAIR, led_mode(BUTTON_ARMED_PAIR, false, false, 0, 5000));
    TEST_ASSERT_EQUAL(LED_ARMED_FORGET, led_mode(BUTTON_ARMED_FORGET, false, false, 0, 5000));
    TEST_ASSERT_EQUAL(LED_OFF, led_mode(BUTTON_CANCELLED, false, false, 0, 5000));
    TEST_ASSERT_EQUAL(LED_PRESENCE, led_mode(BUTTON_UP, true, true, 6000, 5000));
    TEST_ASSERT_EQUAL(LED_HELD, led_mode(BUTTON_HELD, true, false, 0, 5000)); // the press itself
    TEST_ASSERT_TRUE(led_pattern_on(LED_PRESENCE, 5050));
    TEST_ASSERT_FALSE(led_pattern_on(LED_PRESENCE, 5150));
    TEST_ASSERT_TRUE(led_pattern_on(LED_PRESENCE, 5250));
    TEST_ASSERT_FALSE(led_pattern_on(LED_PRESENCE, 5500));
}

static unsigned on_ms(led_mode_t m, uint32_t from, uint32_t ms) {
    unsigned n = 0;
    for (uint32_t t = from; t < from + ms; t++) n += led_pattern_on(m, t);
    return n;
}

static void test_led_patterns(void) {
    TEST_ASSERT_EQUAL(1000, on_ms(LED_HELD, 0, 1000));
    TEST_ASSERT_EQUAL(0, on_ms(LED_OFF, 0, 1000));
    TEST_ASSERT_EQUAL(100, on_ms(LED_HEARTBEAT, 0, 1000));
    TEST_ASSERT_EQUAL(500, on_ms(LED_PAIRING, 0, 1000));
    TEST_ASSERT_EQUAL(500, on_ms(LED_ARMED_PAIR, 0, 1000)); // 2 Hz
    TEST_ASSERT_EQUAL(8 * 62, on_ms(LED_ARMED_FORGET, 0, 1000)); // 8 Hz
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_short_press_is_a_press);
    RUN_TEST(test_thresholds);
    RUN_TEST(test_bounce_ignored);
    RUN_TEST(test_state_changes_reported_once);
    RUN_TEST(test_led_modes);
    RUN_TEST(test_led_patterns);
    return UNITY_END();
}
