#include <string.h>

#include "core/bt_adv.h"
#include "unity.h"

void setUp(void) {
}

void tearDown(void) {
}

static void test_keyboard_advertisement(void) {
    // Flags, appearance keyboard, 16-bit UUIDs (Battery, HID), complete name.
    const uint8_t ad[] = {0x02, 0x01, 0x05, 0x03, 0x19, 0xC1, 0x03, 0x05, 0x03, 0x0F, 0x18,
                          0x12, 0x18, 0x08, 0x09, 'M',  'X',  ' ',  'K',  'e',  'y',  's'};
    bt_adv_t a = {0};
    TEST_ASSERT_TRUE(bt_adv_parse(ad, sizeof ad, &a));
    TEST_ASSERT_TRUE(a.has_hid_uuid);
    TEST_ASSERT_TRUE(a.has_appearance);
    TEST_ASSERT_EQUAL_HEX16(BT_APPEARANCE_KEYBOARD, a.appearance);
    TEST_ASSERT_EQUAL_STRING("MX Keys", a.name);
    TEST_ASSERT_TRUE(bt_adv_is_hid(&a));
    TEST_ASSERT_TRUE(a.has_flags);
    TEST_ASSERT_TRUE(bt_adv_is_discoverable(&a)); // 0x05: Limited Discoverable, no BR/EDR
}

static void test_discoverable_flags(void) {
    bt_adv_t a = {0};
    const uint8_t reconnect[] = {0x02, 0x01, 0x04, 0x03, 0x02, 0x12, 0x18}; // BR/EDR not supported only
    TEST_ASSERT_TRUE(bt_adv_parse(reconnect, sizeof reconnect, &a));
    TEST_ASSERT_FALSE(bt_adv_is_discoverable(&a));
    bt_adv_t b = {0};
    const uint8_t no_flags[] = {0x03, 0x02, 0x12, 0x18};
    TEST_ASSERT_TRUE(bt_adv_parse(no_flags, sizeof no_flags, &b));
    TEST_ASSERT_FALSE(bt_adv_is_discoverable(&b));
    bt_adv_t c = {0};
    const uint8_t general[] = {0x02, 0x01, 0x06};
    TEST_ASSERT_TRUE(bt_adv_parse(general, sizeof general, &c));
    TEST_ASSERT_TRUE(bt_adv_is_discoverable(&c));
}

static void test_name_from_scan_response_merges(void) {
    const uint8_t adv[] = {0x03, 0x02, 0x12, 0x18};       // incomplete UUID list: HID
    const uint8_t rsp[] = {0x05, 0x08, 'K', 'e', 'y', 'b', // shortened name
                           0x00, 0x00};                   // zero padding ends it
    bt_adv_t a = {0};
    TEST_ASSERT_TRUE(bt_adv_parse(adv, sizeof adv, &a));
    TEST_ASSERT_FALSE(a.has_name);
    TEST_ASSERT_TRUE(bt_adv_parse(rsp, sizeof rsp, &a));
    TEST_ASSERT_TRUE(a.has_hid_uuid);
    TEST_ASSERT_EQUAL_STRING("Keyb", a.name);
    const uint8_t full[] = {0x09, 0x09, 'K', 'e', 'y', 'b', 'o', 'a', 'r', 'd'};
    TEST_ASSERT_TRUE(bt_adv_parse(full, sizeof full, &a));
    TEST_ASSERT_EQUAL_STRING("Keyboard", a.name); // complete name replaces short
    TEST_ASSERT_TRUE(bt_adv_parse(rsp, sizeof rsp, &a));
    TEST_ASSERT_EQUAL_STRING("Keyboard", a.name); // ...but not the other way round
}

static void test_not_hid(void) {
    // Heart rate service, appearance "watch".
    const uint8_t ad[] = {0x03, 0x03, 0x0D, 0x18, 0x03, 0x19, 0xC0, 0x00};
    bt_adv_t a = {0};
    TEST_ASSERT_TRUE(bt_adv_parse(ad, sizeof ad, &a));
    TEST_ASSERT_FALSE(bt_adv_is_hid(&a));
}

static void test_hid_appearance_without_uuid(void) {
    const uint8_t ad[] = {0x03, 0x19, 0xC2, 0x03}; // mouse
    bt_adv_t a = {0};
    TEST_ASSERT_TRUE(bt_adv_parse(ad, sizeof ad, &a));
    TEST_ASSERT_FALSE(a.has_hid_uuid);
    TEST_ASSERT_TRUE(bt_adv_is_hid(&a));
    TEST_ASSERT_TRUE(bt_appearance_is_hid(0x03C4)); // gamepad
    TEST_ASSERT_FALSE(bt_appearance_is_hid(0x0400));
}

static void test_malformed_keeps_earlier_fields(void) {
    const uint8_t ad[] = {0x03, 0x03, 0x12, 0x18, 0x09, 0x09, 'x'}; // name runs past the end
    bt_adv_t a = {0};
    TEST_ASSERT_FALSE(bt_adv_parse(ad, sizeof ad, &a));
    TEST_ASSERT_TRUE(a.has_hid_uuid);
    TEST_ASSERT_FALSE(a.has_name);
    const uint8_t odd[] = {0x04, 0x03, 0x12, 0x18, 0x0F}; // odd UUID list length
    bt_adv_t b = {0};
    TEST_ASSERT_TRUE(bt_adv_parse(odd, sizeof odd, &b));
    TEST_ASSERT_TRUE(b.has_hid_uuid);
    const uint8_t short_app[] = {0x02, 0x19, 0xC1};
    bt_adv_t c = {0};
    TEST_ASSERT_TRUE(bt_adv_parse(short_app, sizeof short_app, &c));
    TEST_ASSERT_FALSE(c.has_appearance);
}

static void test_name_truncated_and_cut_at_nul(void) {
    uint8_t ad[2 + 40];
    ad[0] = 41;
    ad[1] = 0x09;
    memset(ad + 2, 'n', 40);
    bt_adv_t a = {0};
    TEST_ASSERT_TRUE(bt_adv_parse(ad, sizeof ad, &a));
    TEST_ASSERT_EQUAL_size_t(BOND_NAME_MAX, strlen(a.name));
    const uint8_t nul[] = {0x04, 0x09, 'a', 0, 'b'};
    bt_adv_t b = {0};
    TEST_ASSERT_TRUE(bt_adv_parse(nul, sizeof nul, &b));
    TEST_ASSERT_EQUAL_STRING("a", b.name);
    const uint8_t empty[] = {0x02, 0x09, 0};
    bt_adv_t c = {0};
    TEST_ASSERT_TRUE(bt_adv_parse(empty, sizeof empty, &c));
    TEST_ASSERT_FALSE(c.has_name);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_keyboard_advertisement);
    RUN_TEST(test_discoverable_flags);
    RUN_TEST(test_name_from_scan_response_merges);
    RUN_TEST(test_not_hid);
    RUN_TEST(test_hid_appearance_without_uuid);
    RUN_TEST(test_malformed_keeps_earlier_fields);
    RUN_TEST(test_name_truncated_and_cut_at_nul);
    return UNITY_END();
}
