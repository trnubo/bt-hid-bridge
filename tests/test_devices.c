#include "core/devices.h"
#include "unity.h"

static devices_t t;

void setUp(void) {
    devices_init(&t);
}

void tearDown(void) {
}

static device_t *one(void) {
    return devices_get(&t, (uint8_t)devices_alloc(&t, DEV_KIND_VIRTUAL));
}

static void test_alloc_until_full_then_free(void) {
    for (int i = 0; i < BRIDGE_MAX_DEVICES; i++) {
        TEST_ASSERT_EQUAL_INT(i, devices_alloc(&t, DEV_KIND_VIRTUAL));
    }
    TEST_ASSERT_EQUAL_INT(-1, devices_alloc(&t, DEV_KIND_CLASSIC));
    TEST_ASSERT_EQUAL_size_t(BRIDGE_MAX_DEVICES, devices_count(&t));
    TEST_ASSERT_TRUE(devices_free(&t, 1));
    TEST_ASSERT_FALSE(devices_free(&t, 1));
    TEST_ASSERT_NULL(devices_get(&t, 1));
    TEST_ASSERT_EQUAL_INT(1, devices_alloc(&t, DEV_KIND_BLE));
    TEST_ASSERT_EQUAL(DEV_KIND_BLE, devices_get(&t, 1)->kind);
}

static void test_get_out_of_range(void) {
    TEST_ASSERT_NULL(devices_get(&t, 0));
    TEST_ASSERT_NULL(devices_get(&t, 255));
    TEST_ASSERT_FALSE(devices_free(&t, 200));
}

static void test_realloc_starts_clean(void) {
    device_t *d = one();
    const uint8_t k[] = {0x04};
    device_keyboard(d, 0x02, k, 1, false);
    d->leds = 3;
    devices_free(&t, 0);
    d = one();
    TEST_ASSERT_EQUAL_UINT8(0, d->mods);
    TEST_ASSERT_FALSE(device_key(d, 0x04));
    TEST_ASSERT_EQUAL_UINT8(0, d->leds);
}

static void test_keyboard_press_release(void) {
    device_t *d = one();
    const uint8_t ab[] = {0x04, 0x05, 0x00, 0x00, 0x00, 0x00};
    TEST_ASSERT_TRUE(device_keyboard(d, 0x02, ab, 6, false));
    TEST_ASSERT_TRUE(device_key(d, 0x04));
    TEST_ASSERT_TRUE(device_key(d, 0x05));
    TEST_ASSERT_FALSE(device_key(d, 0x00));
    TEST_ASSERT_EQUAL_UINT8(0x02, device_mods(d));
    TEST_ASSERT_FALSE(device_keyboard(d, 0x02, ab, 6, false)); // repeat: no new press
    const uint8_t b[] = {0x05};
    TEST_ASSERT_FALSE(device_keyboard(d, 0x00, b, 1, false)); // only releases
    TEST_ASSERT_FALSE(device_key(d, 0x04));
    TEST_ASSERT_EQUAL_UINT8(0, device_mods(d));
}

static void test_modifier_usages_in_array(void) {
    device_t *d = one();
    const uint8_t k[] = {0xE1, 0xE7, 0x04};
    device_keyboard(d, 0x00, k, 3, false);
    TEST_ASSERT_EQUAL_UINT8(0x82, device_mods(d));
    TEST_ASSERT_FALSE(device_key(d, 0xE1));
}

static void test_error_rollover_keeps_previous_keys(void) {
    device_t *d = one();
    const uint8_t ab[] = {0x04, 0x05};
    device_keyboard(d, 0, ab, 2, false);
    const uint8_t ro[] = {0x01, 0x01, 0x01, 0x01, 0x01, 0x01};
    device_keyboard(d, 0x01, ro, 6, false);
    TEST_ASSERT_FALSE(device_key(d, 0x01));
    TEST_ASSERT_TRUE(device_key(d, 0x04));
    TEST_ASSERT_TRUE(device_key(d, 0x05));
    TEST_ASSERT_EQUAL_UINT8(0x01, device_mods(d)); // modifiers still update
    const uint8_t post_fail[] = {0x02};
    device_keyboard(d, 0, post_fail, 1, false);
    TEST_ASSERT_TRUE(device_key(d, 0x04));
}

static void test_suppressed_press_hidden_until_released(void) {
    device_t *d = one();
    const uint8_t a[] = {0x04};
    TEST_ASSERT_TRUE(device_keyboard(d, 0x02, a, 1, true)); // pressed while suspended
    TEST_ASSERT_FALSE(device_key(d, 0x04));
    TEST_ASSERT_EQUAL_UINT8(0, device_mods(d));
    const uint8_t ab[] = {0x04, 0x05};
    device_keyboard(d, 0x02, ab, 2, false); // after resume: B is new, A still held
    TEST_ASSERT_FALSE(device_key(d, 0x04));
    TEST_ASSERT_TRUE(device_key(d, 0x05));
    TEST_ASSERT_EQUAL_UINT8(0, device_mods(d));
    device_keyboard(d, 0x00, NULL, 0, false); // release all
    device_keyboard(d, 0x02, a, 1, false);    // a fresh press counts
    TEST_ASSERT_TRUE(device_key(d, 0x04));
    TEST_ASSERT_EQUAL_UINT8(0x02, device_mods(d));
}

static void test_held_key_not_suppressed_by_suspend(void) {
    device_t *d = one();
    const uint8_t a[] = {0x04};
    device_keyboard(d, 0, a, 1, false);
    device_keyboard(d, 0, a, 1, true); // same report while suspended: no new press
    TEST_ASSERT_TRUE(device_key(d, 0x04));
}

static void test_consumer_press_release_and_suppress(void) {
    device_t *d = one();
    TEST_ASSERT_TRUE(device_consumer(&t, d, 0xE9, false));
    TEST_ASSERT_EQUAL_UINT16(0xE9, d->consumer);
    TEST_ASSERT_FALSE(device_consumer(&t, d, 0xE9, false));
    TEST_ASSERT_FALSE(device_consumer(&t, d, 0, false));
    TEST_ASSERT_EQUAL_UINT16(0, d->consumer);

    TEST_ASSERT_TRUE(device_consumer(&t, d, 0xCD, true)); // suspended press
    TEST_ASSERT_EQUAL_UINT16(0, d->consumer);
    TEST_ASSERT_FALSE(device_consumer(&t, d, 0xCD, false)); // repeated while held
    TEST_ASSERT_EQUAL_UINT16(0, d->consumer);
    device_consumer(&t, d, 0, false);
    TEST_ASSERT_TRUE(device_consumer(&t, d, 0xCD, false));
    TEST_ASSERT_EQUAL_UINT16(0xCD, d->consumer);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_alloc_until_full_then_free);
    RUN_TEST(test_get_out_of_range);
    RUN_TEST(test_realloc_starts_clean);
    RUN_TEST(test_keyboard_press_release);
    RUN_TEST(test_modifier_usages_in_array);
    RUN_TEST(test_error_rollover_keeps_previous_keys);
    RUN_TEST(test_suppressed_press_hidden_until_released);
    RUN_TEST(test_held_key_not_suppressed_by_suspend);
    RUN_TEST(test_consumer_press_release_and_suppress);
    return UNITY_END();
}
