// Report-protocol devices into the hub (core/hid_dev.h): state across
// report IDs, Apple Fn, mice, LED output reports.
#include <string.h>

#include "core/hid_dev.h"
#include "hid_fixtures.h"
#include "unity.h"

static hub_t h;
static settings_t settings;
static hid_dev_t dev;
static uint8_t slot;

void setUp(void) {
    settings_defaults(&settings);
    hub_init(&h, &settings, NULL);
    hub_usb_mount(&h);
    slot = (uint8_t)hub_connect(&h, DEV_KIND_CLASSIC);
    hid_dev_init(&dev);
    hid_desc_parse(&dev.layout, 0, k_composite, sizeof k_composite);
}

void tearDown(void) {
}

static device_t *d(void) {
    return devices_get(&h.devices, slot);
}

static bool report(uint8_t id, const uint8_t *body, size_t len) {
    return hid_dev_report(&dev, &h, slot, 0, id, body, len, 0) == HID_DEV_INPUT;
}

static void test_keyboard_reports_are_ored(void) {
    const uint8_t kb_a[9] = {0x00, 0x00, 0x04};
    TEST_ASSERT_TRUE(report(1, kb_a, sizeof kb_a));
    uint8_t nkro[16] = {0x02};
    nkro[1 + 0x05 / 8] |= 1u << (0x05 % 8);
    TEST_ASSERT_TRUE(report(4, nkro, sizeof nkro));
    TEST_ASSERT_TRUE(device_key(d(), 0x04));
    TEST_ASSERT_TRUE(device_key(d(), 0x05));
    TEST_ASSERT_EQUAL_HEX8(0x02, device_mods(d()));
    const uint8_t nkro_empty[16] = {0};
    report(4, nkro_empty, sizeof nkro_empty);
    TEST_ASSERT_TRUE(device_key(d(), 0x04)); // still held in report 1
    TEST_ASSERT_FALSE(device_key(d(), 0x05));
    TEST_ASSERT_EQUAL_HEX8(0x00, device_mods(d()));
    TEST_ASSERT_EQUAL(3, h.counters.reports_in);
}

static void test_rollover_keeps_keys(void) {
    const uint8_t kb_a[9] = {0x00, 0x00, 0x04};
    report(1, kb_a, sizeof kb_a);
    const uint8_t ro[9] = {0x02, 0x00, 1, 1, 1, 1, 1, 1};
    report(1, ro, sizeof ro);
    TEST_ASSERT_TRUE(device_key(d(), 0x04));
    TEST_ASSERT_EQUAL_HEX8(0x02, device_mods(d()));
}

static void test_consumer_and_keyboard_independent(void) {
    const uint8_t vol[] = {0xE9, 0x00};
    report(2, vol, sizeof vol);
    TEST_ASSERT_EQUAL_HEX16(0xE9, d()->consumer);
    // Without Apple Fn translation a keyboard report leaves consumer alone;
    // this layout has Fn, so check with a layout without it.
    hid_dev_init(&dev);
    hid_desc_parse(&dev.layout, 0, k_boot_kbd, sizeof k_boot_kbd);
    const uint8_t kb[8] = {0x00, 0x00, 0x04};
    report(0, kb, sizeof kb);
    TEST_ASSERT_EQUAL_HEX16(0xE9, d()->consumer);
}

static void test_consumer_reports_combined(void) {
    const uint8_t bits_mute[] = {0x08};
    report(5, bits_mute, sizeof bits_mute);
    TEST_ASSERT_EQUAL_HEX16(0xE2, d()->consumer);
    const uint8_t arr_none[] = {0x00, 0x00};
    report(2, arr_none, sizeof arr_none); // other report released: mute still held
    TEST_ASSERT_EQUAL_HEX16(0xE2, d()->consumer);
    const uint8_t bits_none[] = {0x00};
    report(5, bits_none, sizeof bits_none);
    TEST_ASSERT_EQUAL_HEX16(0, d()->consumer);
}

static void test_apple_fn_media(void) {
    const uint8_t f8[9] = {0x00, 0x00, 0x41};
    report(1, f8, sizeof f8);
    TEST_ASSERT_EQUAL_HEX16(0xCD, d()->consumer);
    TEST_ASSERT_FALSE(device_key(d(), 0x41));
    const uint8_t up[9] = {0};
    report(1, up, sizeof up);
    TEST_ASSERT_EQUAL_HEX16(0, d()->consumer);

    const uint8_t fn_f8[9] = {0x00, 0x00, 0x41, 0, 0, 0, 0, 0, 0x01};
    report(1, fn_f8, sizeof fn_f8);
    TEST_ASSERT_EQUAL_HEX16(0, d()->consumer);
    TEST_ASSERT_TRUE(device_key(d(), 0x41));

    settings.apple_fn_mode = APPLE_FN_OFF;
    report(1, up, sizeof up);
    report(1, f8, sizeof f8);
    TEST_ASSERT_TRUE(device_key(d(), 0x41));
    TEST_ASSERT_EQUAL_HEX16(0, d()->consumer);
}

static void test_mouse_to_usb(void) {
    const uint8_t m[] = {0x01, 0xFF, 0x5F, 0x00, 0xFF, 0x02};
    TEST_ASSERT_TRUE(report(3, m, sizeof m));
    TEST_ASSERT_EQUAL_HEX8(0x01, d()->mouse_buttons);
    hid_report_t r;
    bool found = false;
    while (hub_next_report(&h, 1, &r)) {
        hub_report_sent(&h, &r);
        if (r.report_id == 3) {
            found = true;
            const uint8_t want[] = {0x01, 0xFF, 0xFF, 0x05, 0x00, 0xFF, 0x02};
            TEST_ASSERT_EQUAL_HEX8_ARRAY(want, r.data, sizeof want);
        }
    }
    TEST_ASSERT_TRUE(found);
}

// Dell Mouse: buttons in report 1, motion in report 2. Motion must not
// release a held button (M6: drag-select stopped after a few ms).
static void test_split_buttons_and_motion(void) {
    hid_dev_init(&dev);
    TEST_ASSERT_EQUAL(HID_DESC_OK, hid_desc_parse(&dev.layout, 0, k_dell_mouse, sizeof k_dell_mouse));
    TEST_ASSERT_TRUE(hid_layout_usable(&dev.layout));
    const uint8_t press[] = {0x01, 0x00, 0x00};
    TEST_ASSERT_TRUE(report(1, press, sizeof press));
    const uint8_t move[] = {0x0d, 0x00, 0xff}; // dx 13, dy -16
    TEST_ASSERT_TRUE(report(2, move, sizeof move));
    TEST_ASSERT_EQUAL_HEX8(0x01, d()->mouse_buttons);
    const uint8_t release[] = {0x00, 0x00, 0x00};
    report(1, release, sizeof release);
    TEST_ASSERT_EQUAL_HEX8(0x00, d()->mouse_buttons);
    const uint8_t vendor[] = {0x08, 0x00, 0x64};
    TEST_ASSERT_FALSE(report(0x11, vendor, sizeof vendor));
}

static void test_unknown_report_ignored(void) {
    const uint8_t x[] = {0x00};
    TEST_ASSERT_FALSE(report(9, x, sizeof x));
    TEST_ASSERT_EQUAL(1, h.counters.reports_ignored);
    TEST_ASSERT_EQUAL(0, h.counters.reports_in);
}

// Apple battery report: status only, not counted as input; announced once
// per change.
static void test_battery_report(void) {
    hid_dev_init(&dev);
    hid_desc_parse(&dev.layout, 0, k_magic_keyboard, sizeof k_magic_keyboard);
    const uint8_t b[] = {0x00, 0x33};
    TEST_ASSERT_EQUAL(HID_DEV_STATUS, hid_dev_report(&dev, &h, slot, 0, 0x90, b, sizeof b, 5000));
    TEST_ASSERT_EQUAL(51, dev.battery.level);
    TEST_ASSERT_EQUAL(5000, dev.battery.at_ms);
    TEST_ASSERT_TRUE(dev.battery_dirty);
    TEST_ASSERT_EQUAL(0, h.counters.reports_in);
    TEST_ASSERT_EQUAL(0, h.counters.reports_ignored);
    dev.battery_dirty = false;
    hid_dev_report(&dev, &h, slot, 0, 0x90, b, sizeof b, 9000);
    TEST_ASSERT_FALSE(dev.battery_dirty); // same level: no new event
    TEST_ASSERT_EQUAL(9000, dev.battery.at_ms); // but freshly reported
    hid_dev_battery(&dev, 50, false, 10000); // BLE Battery Service path
    TEST_ASSERT_TRUE(dev.battery_dirty);
}

static void test_led_report(void) {
    uint8_t out[8];
    TEST_ASSERT_EQUAL(1, hid_dev_led_report(&dev, 0x02, out, sizeof out));
    TEST_ASSERT_EQUAL_HEX8(0x02, out[0]);
    TEST_ASSERT_EQUAL(1, hid_dev_led_report(&dev, 0x1F, out, sizeof out));
    TEST_ASSERT_EQUAL_HEX8(0x1F, out[0]);
    // Only Caps Lock (usage 2) at bit 3 of a 2-byte report.
    dev.layout.led_first = 2;
    dev.layout.led_count = 1;
    dev.layout.led_offset = 11;
    dev.layout.led_bytes = 2;
    TEST_ASSERT_EQUAL(2, hid_dev_led_report(&dev, 0x02, out, sizeof out));
    TEST_ASSERT_EQUAL_HEX8(0x00, out[0]);
    TEST_ASSERT_EQUAL_HEX8(0x08, out[1]);
    TEST_ASSERT_EQUAL(2, hid_dev_led_report(&dev, 0x01, out, sizeof out));
    TEST_ASSERT_EQUAL_HEX8(0x00, out[1]);
    // No LEDs (a mouse).
    hid_dev_init(&dev);
    TEST_ASSERT_EQUAL(0, hid_dev_led_report(&dev, 0x02, out, sizeof out));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_keyboard_reports_are_ored);
    RUN_TEST(test_rollover_keeps_keys);
    RUN_TEST(test_consumer_and_keyboard_independent);
    RUN_TEST(test_consumer_reports_combined);
    RUN_TEST(test_apple_fn_media);
    RUN_TEST(test_mouse_to_usb);
    RUN_TEST(test_split_buttons_and_motion);
    RUN_TEST(test_unknown_report_ignored);
    RUN_TEST(test_battery_report);
    RUN_TEST(test_led_report);
    return UNITY_END();
}
