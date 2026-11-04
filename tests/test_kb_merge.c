#include <string.h>

#include "core/kb_merge.h"
#include "unity.h"

static devices_t t;
static merged_t m;

void setUp(void) {
    devices_init(&t);
}

void tearDown(void) {
}

static device_t *dev(void) {
    return devices_get(&t, (uint8_t)devices_alloc(&t, DEV_KIND_VIRTUAL));
}

static void press(device_t *d, uint8_t mods, const uint8_t *keys, size_t n) {
    device_keyboard(d, mods, keys, n, false);
}

static void test_modifiers_and_keys_ored(void) {
    device_t *a = dev(), *b = dev();
    const uint8_t ka[] = {0x04}, kb[] = {0x05, 0x04};
    press(a, 0x02, ka, 1);
    press(b, 0x01, kb, 2);
    merge_devices(&t, &m);
    uint8_t boot[HID_BOOT_KBD_SIZE];
    merge_boot_report(&m, boot);
    const uint8_t want[] = {0x03, 0x00, 0x04, 0x05, 0, 0, 0, 0};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, boot, sizeof want);
}

static void test_boot_rollover_over_six(void) {
    device_t *a = dev(), *b = dev();
    const uint8_t ka[] = {0x04, 0x05, 0x06, 0x07}, kb[] = {0x08, 0x09, 0x0A};
    press(a, 0x00, ka, 4);
    press(b, 0x20, kb, 3);
    merge_devices(&t, &m);
    uint8_t boot[HID_BOOT_KBD_SIZE];
    merge_boot_report(&m, boot);
    const uint8_t want[] = {0x20, 0x00, 1, 1, 1, 1, 1, 1};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, boot, sizeof want);
}

static void test_boot_exactly_six(void) {
    device_t *a = dev();
    const uint8_t k[] = {0x04, 0x05, 0x06, 0x07, 0x08, 0x09};
    press(a, 0, k, 6);
    merge_devices(&t, &m);
    uint8_t boot[HID_BOOT_KBD_SIZE];
    merge_boot_report(&m, boot);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(k, boot + 2, 6);
}

static void test_nkro_bitmap_and_rollover_free(void) {
    device_t *a = dev();
    const uint8_t k[] = {0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x7F};
    press(a, 0x40, k, sizeof k);
    merge_devices(&t, &m);
    uint8_t nkro[HID_NKRO_SIZE - 1];
    TEST_ASSERT_TRUE(merge_nkro_report(&m, nkro));
    TEST_ASSERT_EQUAL_HEX8(0x40, nkro[0]);
    TEST_ASSERT_EQUAL_HEX8(0xF0, nkro[1]); // 0x04..0x07
    TEST_ASSERT_EQUAL_HEX8(0x07, nkro[2]); // 0x08..0x0A
    TEST_ASSERT_EQUAL_HEX8(0x80, nkro[16]); // 0x7F
}

static void test_nkro_flags_keys_above_7f(void) {
    device_t *a = dev();
    const uint8_t k[] = {0x04, 0x87}; // International1 (JIS ro)
    press(a, 0, k, 2);
    merge_devices(&t, &m);
    uint8_t nkro[HID_NKRO_SIZE - 1];
    TEST_ASSERT_FALSE(merge_nkro_report(&m, nkro));
    TEST_ASSERT_EQUAL_HEX8(0x10, nkro[1]); // 0x04 still sent
    uint8_t boot[HID_BOOT_KBD_SIZE];
    merge_boot_report(&m, boot); // boot reports carry it fine
    TEST_ASSERT_EQUAL_HEX8(0x04, boot[2]);
    TEST_ASSERT_EQUAL_HEX8(0x87, boot[3]);
}

static void test_suppressed_keys_excluded(void) {
    device_t *a = dev();
    const uint8_t k[] = {0x04};
    device_keyboard(a, 0x02, k, 1, true);
    merge_devices(&t, &m);
    TEST_ASSERT_EQUAL_UINT8(0, m.mods);
    uint8_t boot[HID_BOOT_KBD_SIZE];
    merge_boot_report(&m, boot);
    const uint8_t zero[HID_BOOT_KBD_SIZE] = {0};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(zero, boot, sizeof zero);
}

static void test_consumer_most_recent_press_wins(void) {
    device_t *a = dev(), *b = dev();
    device_consumer(&t, a, 0xE9, false);
    device_consumer(&t, b, 0xEA, false);
    merge_devices(&t, &m);
    TEST_ASSERT_EQUAL_UINT16(0xEA, m.consumer);
    device_consumer(&t, b, 0, false); // newest released: older still held
    merge_devices(&t, &m);
    TEST_ASSERT_EQUAL_UINT16(0xE9, m.consumer);
    device_consumer(&t, a, 0, false);
    merge_devices(&t, &m);
    TEST_ASSERT_EQUAL_UINT16(0, m.consumer);
}

static void test_mouse_buttons_ored(void) {
    device_t *a = dev(), *b = dev();
    a->mouse_buttons = 0x01;
    b->mouse_buttons = 0x04;
    merge_devices(&t, &m);
    TEST_ASSERT_EQUAL_HEX8(0x05, m.mouse_buttons);
}

static void test_empty_table(void) {
    merge_devices(&t, &m);
    merged_t zero;
    memset(&zero, 0, sizeof zero);
    TEST_ASSERT_EQUAL_MEMORY(&zero, &m, sizeof m);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_modifiers_and_keys_ored);
    RUN_TEST(test_boot_rollover_over_six);
    RUN_TEST(test_boot_exactly_six);
    RUN_TEST(test_nkro_bitmap_and_rollover_free);
    RUN_TEST(test_nkro_flags_keys_above_7f);
    RUN_TEST(test_suppressed_keys_excluded);
    RUN_TEST(test_consumer_most_recent_press_wins);
    RUN_TEST(test_mouse_buttons_ored);
    RUN_TEST(test_empty_table);
    return UNITY_END();
}
