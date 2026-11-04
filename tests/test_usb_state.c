#include "core/hid_reports.h"
#include "core/usb_state.h"
#include "unity.h"

static usb_state_t u;

void setUp(void) {
    usb_state_init(&u);
}

void tearDown(void) {
}

static void test_init_defaults(void) {
    TEST_ASSERT_FALSE(u.mounted);
    TEST_ASSERT_FALSE(u.suspended);
    TEST_ASSERT_EQUAL_UINT8(USB_PROTOCOL_REPORT, u.protocol[0]);
    TEST_ASSERT_EQUAL_UINT8(USB_PROTOCOL_REPORT, u.protocol[1]);
    TEST_ASSERT_EQUAL_UINT8(0, u.leds);
}

static void test_set_protocol(void) {
    TEST_ASSERT_TRUE(usb_state_on_set_protocol(&u, HID_ITF_KEYBOARD, USB_PROTOCOL_BOOT));
    TEST_ASSERT_EQUAL_UINT8(USB_PROTOCOL_BOOT, u.protocol[0]);
    TEST_ASSERT_EQUAL_UINT8(USB_PROTOCOL_REPORT, u.protocol[1]);
    TEST_ASSERT_FALSE(usb_state_on_set_protocol(&u, HID_ITF_KEYBOARD, 2));
    TEST_ASSERT_FALSE(usb_state_on_set_protocol(&u, HID_ITF_CONFIG, USB_PROTOCOL_BOOT));
    TEST_ASSERT_EQUAL_UINT8(USB_PROTOCOL_BOOT, u.protocol[0]);
}

static void test_mount_resets_protocol(void) {
    usb_state_on_mount(&u);
    usb_state_on_set_protocol(&u, HID_ITF_KEYBOARD, USB_PROTOCOL_BOOT);
    usb_state_on_mount(&u); // re-enumeration
    TEST_ASSERT_EQUAL_UINT8(USB_PROTOCOL_REPORT, u.protocol[0]);
    usb_state_on_set_protocol(&u, HID_ITF_KEYBOARD, USB_PROTOCOL_BOOT);
    usb_state_on_unmount(&u);
    TEST_ASSERT_FALSE(u.mounted);
    TEST_ASSERT_EQUAL_UINT8(USB_PROTOCOL_REPORT, u.protocol[0]);
}

static void test_suspend_resume(void) {
    usb_state_on_mount(&u);
    usb_state_on_suspend(&u, true);
    TEST_ASSERT_TRUE(u.suspended);
    TEST_ASSERT_TRUE(u.remote_wakeup_en);
    usb_state_on_resume(&u);
    TEST_ASSERT_FALSE(u.suspended);
    usb_state_on_suspend(&u, false);
    TEST_ASSERT_FALSE(u.remote_wakeup_en);
    usb_state_on_mount(&u);
    TEST_ASSERT_FALSE(u.suspended);
    TEST_ASSERT_FALSE(u.remote_wakeup_en);
}

static void test_led_reports_from_both_interfaces(void) {
    const uint8_t caps[] = {0x02}, num_caps[] = {0x03};
    TEST_ASSERT_TRUE(usb_state_on_led_report(&u, HID_ITF_KEYBOARD, 0, caps, 1));
    TEST_ASSERT_EQUAL_UINT8(0x02, u.leds);
    TEST_ASSERT_FALSE(usb_state_on_led_report(&u, HID_ITF_EXTENDED, HID_REPORT_ID_KEYBOARD,
                                              caps, 1)); // unchanged
    TEST_ASSERT_TRUE(usb_state_on_led_report(&u, HID_ITF_EXTENDED, HID_REPORT_ID_KEYBOARD,
                                             num_caps, 1));
    TEST_ASSERT_EQUAL_UINT8(0x03, u.leds);
}

static void test_led_report_rejects_bad_input(void) {
    const uint8_t v[] = {0x01};
    TEST_ASSERT_FALSE(usb_state_on_led_report(&u, HID_ITF_KEYBOARD, 0, v, 0));
    TEST_ASSERT_FALSE(usb_state_on_led_report(&u, HID_ITF_KEYBOARD, 1, v, 1));
    TEST_ASSERT_FALSE(usb_state_on_led_report(&u, HID_ITF_EXTENDED, 0, v, 1));
    TEST_ASSERT_FALSE(usb_state_on_led_report(&u, HID_ITF_EXTENDED, HID_REPORT_ID_MOUSE, v, 1));
    TEST_ASSERT_FALSE(usb_state_on_led_report(&u, HID_ITF_CONFIG, 0, v, 1));
    TEST_ASSERT_EQUAL_UINT8(0, u.leds);
}

static void test_led_reserved_bits_masked(void) {
    const uint8_t v[] = {0xFF};
    TEST_ASSERT_TRUE(usb_state_on_led_report(&u, HID_ITF_KEYBOARD, 0, v, 1));
    TEST_ASSERT_EQUAL_UINT8(USB_LED_MASK, u.leds);
}

static void test_leds_survive_remount(void) {
    const uint8_t caps[] = {0x02};
    usb_state_on_led_report(&u, HID_ITF_KEYBOARD, 0, caps, 1);
    usb_state_on_mount(&u);
    TEST_ASSERT_EQUAL_UINT8(0x02, u.leds);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_init_defaults);
    RUN_TEST(test_set_protocol);
    RUN_TEST(test_mount_resets_protocol);
    RUN_TEST(test_suspend_resume);
    RUN_TEST(test_led_reports_from_both_interfaces);
    RUN_TEST(test_led_report_rejects_bad_input);
    RUN_TEST(test_led_reserved_bits_masked);
    RUN_TEST(test_leds_survive_remount);
    return UNITY_END();
}
