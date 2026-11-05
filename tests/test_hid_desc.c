// Report descriptor parser and report decoder (SPEC §6.3, M6).
#include <string.h>

#include "core/hid_desc.h"
#include "core/hid_input.h"
#include "hid_fixtures.h"
#include "unity.h"

static hid_layout_t l;

void setUp(void) {
    hid_layout_init(&l);
}

void tearDown(void) {
}

static const hid_field_t *find(uint8_t kind, uint8_t id) {
    for (uint8_t i = 0; i < l.n_fields; i++) {
        if (l.field[i].kind == kind && l.field[i].report_id == id) return &l.field[i];
    }
    return NULL;
}

// --- parser -------------------------------------------------------------------

static void test_boot_keyboard(void) {
    TEST_ASSERT_EQUAL(HID_DESC_OK, hid_desc_parse(&l, 0, k_boot_kbd, sizeof k_boot_kbd));
    TEST_ASSERT_FALSE(l.uses_ids);
    TEST_ASSERT_EQUAL_HEX8(HID_CAP_KEYBOARD | HID_CAP_LEDS, l.caps);
    TEST_ASSERT_TRUE(hid_layout_usable(&l));
    const hid_field_t *mods = find(HID_F_KEY_BITS, 0);
    TEST_ASSERT_NOT_NULL(mods);
    TEST_ASSERT_EQUAL(0, mods->offset);
    TEST_ASSERT_EQUAL_HEX16(0xE0, mods->usage);
    TEST_ASSERT_EQUAL(8, mods->count);
    const hid_field_t *keys = find(HID_F_KEY_ARRAY, 0);
    TEST_ASSERT_NOT_NULL(keys);
    TEST_ASSERT_EQUAL(16, keys->offset);
    TEST_ASSERT_EQUAL(6, keys->count);
    TEST_ASSERT_EQUAL(8, keys->size);
    TEST_ASSERT_EQUAL(0x65, keys->lmax);
    TEST_ASSERT_EQUAL(1, l.led_first);
    TEST_ASSERT_EQUAL(5, l.led_count);
    TEST_ASSERT_EQUAL(0, l.led_offset);
    TEST_ASSERT_EQUAL(1, l.led_bytes);
}

static void test_composite(void) {
    TEST_ASSERT_EQUAL(HID_DESC_OK, hid_desc_parse(&l, 0, k_composite, sizeof k_composite));
    TEST_ASSERT_TRUE(l.uses_ids);
    TEST_ASSERT_EQUAL_HEX8(HID_CAP_KEYBOARD | HID_CAP_CONSUMER | HID_CAP_MOUSE |
                               HID_CAP_APPLE_FN | HID_CAP_LEDS,
                           l.caps);
    TEST_ASSERT_EQUAL(1, l.led_report_id);
    const hid_field_t *fn = find(HID_F_APPLE_FN, 1);
    TEST_ASSERT_NOT_NULL(fn);
    TEST_ASSERT_EQUAL(64, fn->offset);
    const hid_field_t *x = find(HID_F_X, 3), *y = find(HID_F_Y, 3);
    TEST_ASSERT_NOT_NULL(x);
    TEST_ASSERT_NOT_NULL(y);
    TEST_ASSERT_EQUAL(8, x->offset);
    TEST_ASSERT_EQUAL(12, x->size);
    TEST_ASSERT_TRUE(x->is_signed);
    TEST_ASSERT_EQUAL(20, y->offset);
    TEST_ASSERT_EQUAL(32, find(HID_F_WHEEL, 3)->offset);
    TEST_ASSERT_EQUAL(40, find(HID_F_PAN, 3)->offset);
    const hid_field_t *buttons = find(HID_F_BUTTONS, 3);
    TEST_ASSERT_EQUAL(5, buttons->count);
    TEST_ASSERT_EQUAL(1, buttons->usage);
    const hid_field_t *nkro = NULL;
    for (uint8_t i = 0; i < l.n_fields; i++) {
        if (l.field[i].kind == HID_F_KEY_BITS && l.field[i].report_id == 4 &&
            l.field[i].usage == 0) {
            nkro = &l.field[i];
        }
    }
    TEST_ASSERT_NOT_NULL(nkro);
    TEST_ASSERT_EQUAL(8, nkro->offset);
    TEST_ASSERT_EQUAL(0x78, nkro->count);
    TEST_ASSERT_EQUAL(0, l.fields_lost);
}

static void test_magic_keyboard(void) {
    TEST_ASSERT_EQUAL(HID_DESC_OK,
                      hid_desc_parse(&l, 0, k_magic_keyboard, sizeof k_magic_keyboard));
    TEST_ASSERT_EQUAL_HEX8(HID_CAP_KEYBOARD | HID_CAP_CONSUMER | HID_CAP_APPLE_FN | HID_CAP_LEDS |
                               HID_CAP_BATTERY,
                           l.caps);
    TEST_ASSERT_EQUAL(1, l.led_report_id);
    TEST_ASSERT_EQUAL(1, l.led_bytes);
    uint8_t bid = 0;
    TEST_ASSERT_TRUE(hid_layout_battery_report(&l, &bid));
    TEST_ASSERT_EQUAL_HEX8(0x90, bid);
    // [mods][reserved][6 keys][eject, fn, pad]: F8 held with Fn.
    const uint8_t r[] = {0x00, 0x00, 0x41, 0, 0, 0, 0, 0, 0x02};
    hid_input_t in;
    TEST_ASSERT_TRUE(hid_input_decode(&l, 0, 1, r, sizeof r, &in));
    TEST_ASSERT_TRUE(in.fn);
    TEST_ASSERT_EQUAL(1, in.n_keys);
    TEST_ASSERT_EQUAL_HEX16(0, in.consumer);
    const uint8_t eject[] = {0x00, 0x00, 0, 0, 0, 0, 0, 0, 0x01};
    TEST_ASSERT_TRUE(hid_input_decode(&l, 0, 1, eject, sizeof eject, &in));
    TEST_ASSERT_FALSE(in.fn);
    TEST_ASSERT_EQUAL_HEX16(0xB8, in.consumer);
    // Battery report 0x90 (as logged: 51 %): Absolute State Of Charge is a
    // percent, though its logical maximum is 255.
    const uint8_t batt[] = {0x00, 0x33};
    TEST_ASSERT_TRUE(hid_input_decode(&l, 0, 0x90, batt, sizeof batt, &in));
    TEST_ASSERT_EQUAL_HEX8(HID_IN_BATTERY, in.parts);
    TEST_ASSERT_EQUAL(51, in.battery);
    TEST_ASSERT_FALSE(in.charging);
    const uint8_t charging[] = {0x02, 0x64}; // bit 1: 0x85:0x44 Charging
    TEST_ASSERT_TRUE(hid_input_decode(&l, 0, 0x90, charging, sizeof charging, &in));
    TEST_ASSERT_TRUE(in.charging);
    TEST_ASSERT_EQUAL(100, in.battery);
}

// Battery Strength (Generic Device Controls) scales over the logical range.
static void test_battery_strength_scaled(void) {
    static const uint8_t d[] = {0x05, 0x06, 0x09, 0x20, 0x15, 0x00, 0x26, 0xFF, 0x00,
                                0x75, 0x08, 0x95, 0x01, 0x81, 0x02};
    TEST_ASSERT_EQUAL(HID_DESC_OK, hid_desc_parse(&l, 0, d, sizeof d));
    TEST_ASSERT_EQUAL_HEX8(HID_CAP_BATTERY, l.caps);
    TEST_ASSERT_FALSE(hid_layout_usable(&l)); // a battery alone isn't input
    hid_input_t in;
    const uint8_t r[] = {0x80};
    TEST_ASSERT_TRUE(hid_input_decode(&l, 0, 0, r, sizeof r, &in));
    TEST_ASSERT_EQUAL(50, in.battery);
}

static void test_axes_outside_mouse_ignored(void) {
    // Joystick: X/Y in a Joystick application collection; buttons too.
    static const uint8_t d[] = {0x05, 0x01, 0x09, 0x04, 0xA1, 0x01, 0x09, 0x30, 0x09, 0x31,
                                0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x02, 0x81, 0x06,
                                0x05, 0x09, 0x19, 0x01, 0x29, 0x08, 0x25, 0x01, 0x75, 0x01,
                                0x95, 0x08, 0x81, 0x02, 0xC0};
    TEST_ASSERT_EQUAL(HID_DESC_OK, hid_desc_parse(&l, 0, d, sizeof d));
    TEST_ASSERT_EQUAL(0, l.n_fields);
    TEST_ASSERT_FALSE(hid_layout_usable(&l));
}

static void test_absolute_pointer_ignored(void) {
    static const uint8_t d[] = {0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x09, 0x30, 0x09, 0x31,
                                0x15, 0x00, 0x26, 0xFF, 0x7F, 0x75, 0x10, 0x95, 0x02,
                                0x81, 0x02, 0xC0}; // Data,Var,Abs
    TEST_ASSERT_EQUAL(HID_DESC_OK, hid_desc_parse(&l, 0, d, sizeof d));
    TEST_ASSERT_EQUAL(0, l.n_fields);
}

static void test_push_pop_and_extended_usage(void) {
    static const uint8_t d[] = {
        0x05, 0x01, 0x09, 0x02, 0xA1, 0x01,
        0xA4,                               // Push (page Generic Desktop)
        0x05, 0x09, 0x19, 0x01, 0x29, 0x02, 0x25, 0x01, 0x75, 0x01, 0x95, 0x02, 0x81, 0x02,
        0xB4,                               // Pop: back to Generic Desktop, size 0, count 0
        0x75, 0x06, 0x95, 0x01, 0x81, 0x01, // padding to a byte
        0x0B, 0x38, 0x02, 0x0C, 0x00,       // Usage (Consumer AC Pan), extended
        0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x01, 0x81, 0x06,
        0xC0};
    TEST_ASSERT_EQUAL(HID_DESC_OK, hid_desc_parse(&l, 0, d, sizeof d));
    TEST_ASSERT_NOT_NULL(find(HID_F_BUTTONS, 0));
    const hid_field_t *pan = find(HID_F_PAN, 0);
    TEST_ASSERT_NOT_NULL(pan);
    TEST_ASSERT_EQUAL(8, pan->offset);
}

static void test_malformed(void) {
    static const uint8_t truncated[] = {0x05, 0x01, 0x26, 0xFF};
    TEST_ASSERT_EQUAL(HID_DESC_TRUNCATED, hid_desc_parse(&l, 0, truncated, sizeof truncated));
    static const uint8_t pop[] = {0xB4};
    TEST_ASSERT_EQUAL(HID_DESC_BAD_ITEM, hid_desc_parse(&l, 0, pop, sizeof pop));
    static const uint8_t push[] = {0xA4, 0xA4, 0xA4, 0xA4, 0xA4};
    TEST_ASSERT_EQUAL(HID_DESC_BAD_ITEM, hid_desc_parse(&l, 0, push, sizeof push));
    static const uint8_t extra_end[] = {0xC0, 0xC0, 0x00};
    TEST_ASSERT_EQUAL(HID_DESC_OK, hid_desc_parse(&l, 0, extra_end, sizeof extra_end));
    // Long item skipped, then a normal item.
    static const uint8_t long_item[] = {0xFE, 0x02, 0x10, 0xAA, 0xBB, 0x05, 0x01};
    TEST_ASSERT_EQUAL(HID_DESC_OK, hid_desc_parse(&l, 0, long_item, sizeof long_item));
    // Huge size x count: no field, no overflow.
    static const uint8_t huge[] = {0x05, 0x07, 0x19, 0x00, 0x29, 0xFF, 0x75, 0x20,
                                   0x97, 0xFF, 0xFF, 0xFF, 0xFF, 0x81, 0x02,
                                   0x75, 0x01, 0x95, 0x08, 0x81, 0x02};
    hid_layout_init(&l);
    TEST_ASSERT_EQUAL(HID_DESC_OK, hid_desc_parse(&l, 0, huge, sizeof huge));
    TEST_ASSERT_EQUAL(0, l.n_fields);
}

static void test_field_pool_full(void) {
    uint8_t d[8 + 50 * 2 + 4];
    size_t n = 0;
    const uint8_t head[] = {0x05, 0x0C, 0x75, 0x01, 0x95, 0x32, 0x25, 0x01};
    memcpy(d, head, sizeof head);
    n = sizeof head;
    for (uint8_t i = 0; i < 50; i++) {
        d[n++] = 0x09;
        d[n++] = (uint8_t)(0x80 + 2 * i); // non-consecutive consumer usages
    }
    d[n++] = 0x81;
    d[n++] = 0x02;
    TEST_ASSERT_EQUAL(HID_DESC_OK, hid_desc_parse(&l, 0, d, n));
    TEST_ASSERT_EQUAL(HID_FIELDS_MAX, l.n_fields);
    TEST_ASSERT_EQUAL(50 - HID_FIELDS_MAX, l.fields_lost);
}

// --- decoder --------------------------------------------------------------------------

static void test_bits(void) {
    const uint8_t b[] = {0xFF, 0x5F, 0x00};
    TEST_ASSERT_EQUAL_INT32(-1, hid_bits(b, sizeof b, 0, 12, true));
    TEST_ASSERT_EQUAL_INT32(0xFFF, hid_bits(b, sizeof b, 0, 12, false));
    TEST_ASSERT_EQUAL_INT32(5, hid_bits(b, sizeof b, 12, 4, false));
    TEST_ASSERT_EQUAL_INT32(0x5F, hid_bits(b, sizeof b, 8, 8, true)); // positive
    TEST_ASSERT_EQUAL_INT32(0, hid_bits(b, sizeof b, 24, 8, true));   // past the end
    TEST_ASSERT_EQUAL_INT32(0x05, hid_bits(b, 2, 12, 8, false));      // half past the end
}

static void test_decode_boot_keyboard(void) {
    hid_desc_parse(&l, 0, k_boot_kbd, sizeof k_boot_kbd);
    hid_input_t in;
    const uint8_t r[] = {0x02, 0x00, 0x04, 0x05, 0, 0, 0, 0};
    TEST_ASSERT_TRUE(hid_input_decode(&l, 0, 0, r, sizeof r, &in));
    TEST_ASSERT_EQUAL_HEX8(HID_IN_KEYBOARD, in.parts);
    TEST_ASSERT_EQUAL_HEX8(0x02, in.mods);
    TEST_ASSERT_EQUAL(2, in.n_keys);
    TEST_ASSERT_EQUAL_HEX8(0x04, in.keys[0]);
    TEST_ASSERT_EQUAL_HEX8(0x05, in.keys[1]);
    TEST_ASSERT_FALSE(in.rollover);
    const uint8_t ro[] = {0x00, 0x00, 1, 1, 1, 1, 1, 1};
    TEST_ASSERT_TRUE(hid_input_decode(&l, 0, 0, ro, sizeof ro, &in));
    TEST_ASSERT_TRUE(in.rollover);
    // Out-of-range array values mean "none"; modifiers in the array count.
    const uint8_t odd[] = {0x00, 0x00, 0x66, 0xE1, 0, 0, 0, 0};
    TEST_ASSERT_TRUE(hid_input_decode(&l, 0, 0, odd, sizeof odd, &in));
    TEST_ASSERT_EQUAL(0, in.n_keys);
    TEST_ASSERT_EQUAL_HEX8(0x00, in.mods); // 0xE1 > lmax 0x65
}

static void test_decode_composite(void) {
    hid_desc_parse(&l, 0, k_composite, sizeof k_composite);
    hid_input_t in;
    const uint8_t mouse[] = {0x01, 0xFF, 0x5F, 0x00, 0xFF, 0x02};
    TEST_ASSERT_TRUE(hid_input_decode(&l, 0, 3, mouse, sizeof mouse, &in));
    TEST_ASSERT_EQUAL_HEX8(HID_IN_MOUSE, in.parts);
    TEST_ASSERT_EQUAL_HEX8(0x01, in.buttons);
    TEST_ASSERT_EQUAL_INT16(-1, in.dx);
    TEST_ASSERT_EQUAL_INT16(5, in.dy);
    TEST_ASSERT_EQUAL_INT8(-1, in.wheel);
    TEST_ASSERT_EQUAL_INT8(2, in.pan);

    const uint8_t kb[] = {0x00, 0x00, 0x3A, 0, 0, 0, 0, 0, 0x01}; // F1 + Fn
    TEST_ASSERT_TRUE(hid_input_decode(&l, 0, 1, kb, sizeof kb, &in));
    TEST_ASSERT_TRUE(in.fn);
    TEST_ASSERT_EQUAL_HEX8(0x3A, in.keys[0]);

    const uint8_t cons[] = {0xCD, 0x00};
    TEST_ASSERT_TRUE(hid_input_decode(&l, 0, 2, cons, sizeof cons, &in));
    TEST_ASSERT_EQUAL_HEX8(HID_IN_CONSUMER, in.parts);
    TEST_ASSERT_EQUAL_HEX16(0xCD, in.consumer);
    const uint8_t none[] = {0x00, 0x00};
    TEST_ASSERT_TRUE(hid_input_decode(&l, 0, 2, none, sizeof none, &in));
    TEST_ASSERT_EQUAL_HEX16(0, in.consumer);

    uint8_t nkro[16] = {0x02};
    nkro[1 + 0x04 / 8] |= 1u << (0x04 % 8);
    nkro[1 + 0x70 / 8] |= 1u << (0x70 % 8);
    TEST_ASSERT_TRUE(hid_input_decode(&l, 0, 4, nkro, sizeof nkro, &in));
    TEST_ASSERT_EQUAL_HEX8(0x02, in.mods);
    TEST_ASSERT_EQUAL(2, in.n_keys);
    TEST_ASSERT_EQUAL_HEX8(0x70, in.keys[1]);

    const uint8_t bits[] = {0x02};
    TEST_ASSERT_TRUE(hid_input_decode(&l, 0, 5, bits, sizeof bits, &in));
    TEST_ASSERT_EQUAL_HEX16(0xB5, in.consumer);

    TEST_ASSERT_FALSE(hid_input_decode(&l, 0, 9, bits, sizeof bits, &in)); // unknown ID
    TEST_ASSERT_FALSE(hid_input_decode(&l, 1, 3, mouse, sizeof mouse, &in)); // other service
}

static void test_decode_short_report(void) {
    hid_desc_parse(&l, 0, k_composite, sizeof k_composite);
    hid_input_t in;
    const uint8_t mouse[] = {0x01}; // buttons only
    TEST_ASSERT_TRUE(hid_input_decode(&l, 0, 3, mouse, sizeof mouse, &in));
    TEST_ASSERT_EQUAL_HEX8(0x01, in.buttons);
    TEST_ASSERT_EQUAL_INT16(0, in.dx);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_boot_keyboard);
    RUN_TEST(test_composite);
    RUN_TEST(test_magic_keyboard);
    RUN_TEST(test_battery_strength_scaled);
    RUN_TEST(test_axes_outside_mouse_ignored);
    RUN_TEST(test_absolute_pointer_ignored);
    RUN_TEST(test_push_pop_and_extended_usage);
    RUN_TEST(test_malformed);
    RUN_TEST(test_field_pool_full);
    RUN_TEST(test_bits);
    RUN_TEST(test_decode_boot_keyboard);
    RUN_TEST(test_decode_composite);
    RUN_TEST(test_decode_short_report);
    return UNITY_END();
}
