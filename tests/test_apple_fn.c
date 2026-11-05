// Apple Fn translation (core/apple_fn.h).
#include <string.h>

#include "core/apple_fn.h"
#include "unity.h"

#define F8 0x41u
#define F5 0x3Eu
#define LEFT 0x50u
#define HOME 0x4Au
#define KEY_A 0x04u
#define PLAY_PAUSE 0xCDu

static apple_fn_t a;
static uint8_t keys[8];
static size_t n;

void setUp(void) {
    apple_fn_init(&a);
}

void tearDown(void) {
}

static uint16_t press(uint8_t mode, bool fn, const uint8_t *k, size_t count) {
    if (count > 0) memcpy(keys, k, count);
    n = count;
    return apple_fn_apply(&a, mode, fn, keys, &n, sizeof keys);
}

static void test_media_first(void) {
    const uint8_t k[] = {F8, KEY_A};
    TEST_ASSERT_EQUAL_HEX16(PLAY_PAUSE, press(APPLE_FN_MEDIA_FIRST, false, k, 2));
    TEST_ASSERT_EQUAL(1, n);
    TEST_ASSERT_EQUAL_HEX8(KEY_A, keys[0]);
    TEST_ASSERT_EQUAL_HEX16(0, press(APPLE_FN_MEDIA_FIRST, false, NULL, 0));
    // With Fn: the F-key itself.
    TEST_ASSERT_EQUAL_HEX16(0, press(APPLE_FN_MEDIA_FIRST, true, k, 1));
    TEST_ASSERT_EQUAL(1, n);
    TEST_ASSERT_EQUAL_HEX8(F8, keys[0]);
}

static void test_fkeys_first(void) {
    const uint8_t k[] = {F8};
    TEST_ASSERT_EQUAL_HEX16(0, press(APPLE_FN_FKEYS_FIRST, false, k, 1));
    TEST_ASSERT_EQUAL_HEX8(F8, keys[0]);
    press(APPLE_FN_FKEYS_FIRST, false, NULL, 0);
    TEST_ASSERT_EQUAL_HEX16(PLAY_PAUSE, press(APPLE_FN_FKEYS_FIRST, true, k, 1));
    TEST_ASSERT_EQUAL(0, n);
}

static void test_off_and_unmapped(void) {
    const uint8_t k[] = {F8};
    TEST_ASSERT_EQUAL_HEX16(0, press(APPLE_FN_OFF, false, k, 1));
    TEST_ASSERT_EQUAL_HEX8(F8, keys[0]);
    const uint8_t f5[] = {F5};
    TEST_ASSERT_EQUAL_HEX16(0, press(APPLE_FN_MEDIA_FIRST, false, f5, 1));
    TEST_ASSERT_EQUAL_HEX8(F5, keys[0]);
}

static void test_navigation(void) {
    const uint8_t k[] = {LEFT};
    press(APPLE_FN_MEDIA_FIRST, false, k, 1);
    TEST_ASSERT_EQUAL_HEX8(LEFT, keys[0]);
    press(APPLE_FN_MEDIA_FIRST, false, NULL, 0);
    press(APPLE_FN_MEDIA_FIRST, true, k, 1);
    TEST_ASSERT_EQUAL_HEX8(HOME, keys[0]);
}

// The decision is made on press: changing Fn while a key is held doesn't
// switch it (no stuck Home, no stray F-key).
static void test_decision_kept_while_held(void) {
    const uint8_t k[] = {LEFT};
    press(APPLE_FN_MEDIA_FIRST, true, k, 1);
    TEST_ASSERT_EQUAL_HEX8(HOME, keys[0]);
    press(APPLE_FN_MEDIA_FIRST, false, k, 1); // Fn released, Left still held
    TEST_ASSERT_EQUAL_HEX8(HOME, keys[0]);
    press(APPLE_FN_MEDIA_FIRST, false, NULL, 0);
    TEST_ASSERT_EQUAL(0, n);

    const uint8_t f[] = {F8};
    TEST_ASSERT_EQUAL_HEX16(PLAY_PAUSE, press(APPLE_FN_MEDIA_FIRST, false, f, 1));
    TEST_ASSERT_EQUAL_HEX16(PLAY_PAUSE, press(APPLE_FN_MEDIA_FIRST, true, f, 1));
    TEST_ASSERT_EQUAL(0, n);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_media_first);
    RUN_TEST(test_fkeys_first);
    RUN_TEST(test_off_and_unmapped);
    RUN_TEST(test_navigation);
    RUN_TEST(test_decision_kept_while_held);
    return UNITY_END();
}
