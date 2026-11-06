// Magic Mouse 2 multitouch (core/magic_mouse.h): detection, touch records,
// scrolling and middle click, and the path through hid_dev to USB.
#include <string.h>

#include "core/hid_dev.h"
#include "core/magic_mouse.h"
#include "hid_fixtures.h"
#include "unity.h"

#define START 0x30u
#define DRAG 0x40u
#define LIFT 0x70u // any state other than start/drag ("lifting" in Linux's terms)

static mm_t mm;

void setUp(void) {
    mm_init(&mm);
}

void tearDown(void) {
}

// Encodes a touch record the way the mouse packs it (inverse of Linux's decode).
static void rec(uint8_t *r, uint8_t id, int x, int y, uint8_t size, uint8_t state) {
    uint32_t x12 = (uint32_t)x & 0xFFFu, y12 = (uint32_t)(-y) & 0xFFFu;
    r[0] = (uint8_t)x12;
    r[1] = (uint8_t)((x12 >> 8) | ((y12 & 0x0Fu) << 4));
    r[2] = (uint8_t)(y12 >> 4);
    r[3] = 40; // touch major / minor: unused
    r[4] = 30;
    r[5] = (uint8_t)((size & 0x3Fu) | ((id & 0x03u) << 6));
    r[6] = (uint8_t)(((id >> 2) & 0x03u) | (0x20u << 2)); // orientation 0
    r[7] = state;
}

// Report 0x12 body: buttons, X, Y, 8 header bytes, then the touches.
typedef struct {
    uint8_t b[MM_HEADER_LEN + MM_TOUCHES_MAX * MM_TOUCH_LEN];
    size_t len;
} body_t;

static body_t body(uint8_t buttons, int16_t dx, int16_t dy) {
    body_t r;
    memset(&r, 0, sizeof r);
    r.b[0] = buttons;
    r.b[1] = (uint8_t)dx;
    r.b[2] = (uint8_t)((uint16_t)dx >> 8);
    r.b[3] = (uint8_t)dy;
    r.b[4] = (uint8_t)((uint16_t)dy >> 8);
    r.len = MM_HEADER_LEN;
    return r;
}

static void touch(body_t *r, uint8_t id, int x, int y, uint8_t size, uint8_t state) {
    rec(r->b + r->len, id, x, y, size, state);
    r->len += MM_TOUCH_LEN;
}

static mm_out_t run(const body_t *r, uint8_t speed, bool middle) {
    mm_out_t o;
    memset(&o, 0x55, sizeof o);
    TEST_ASSERT_TRUE(mm_report(&mm, r->b, r->len, speed, middle, &o));
    return o;
}

static void test_detect(void) {
    hid_layout_t l;
    hid_layout_init(&l);
    TEST_ASSERT_EQUAL(HID_DESC_OK, hid_desc_parse(&l, 0, k_magic_mouse, sizeof k_magic_mouse));
    TEST_ASSERT_TRUE(l.apple_cfg_feature);
    TEST_ASSERT_TRUE(mm_detect(&l));
    hid_layout_init(&l);
    hid_desc_parse(&l, 0, k_magic_keyboard, sizeof k_magic_keyboard);
    TEST_ASSERT_TRUE(l.apple_cfg_feature); // same feature report, but no mouse
    TEST_ASSERT_FALSE(mm_detect(&l));
    hid_layout_init(&l);
    hid_desc_parse(&l, 0, k_dell_mouse, sizeof k_dell_mouse);
    TEST_ASSERT_FALSE(mm_detect(&l));
}

static void test_record_decode(void) {
    uint8_t r[MM_TOUCH_LEN];
    mm_record_t t;
    rec(r, 13, -1000, 1500, 21, DRAG);
    mm_parse_record(r, &t);
    TEST_ASSERT_EQUAL(13, t.id);
    TEST_ASSERT_EQUAL(-1000, t.x);
    TEST_ASSERT_EQUAL(1500, t.y);
    TEST_ASSERT_EQUAL(21, t.size);
    TEST_ASSERT_EQUAL_HEX8(DRAG, t.state);
    rec(r, 2, 2047, -2048 + 1, 63, START);
    mm_parse_record(r, &t);
    TEST_ASSERT_EQUAL(2, t.id);
    TEST_ASSERT_EQUAL(2047, t.x);
    TEST_ASSERT_EQUAL(-2047, t.y);
}

static void test_lengths(void) {
    const uint8_t b[MM_HEADER_LEN + 16u * MM_TOUCH_LEN] = {0};
    mm_out_t o;
    TEST_ASSERT_TRUE(mm_report(&mm, b, MM_PLAIN_LEN, 32, false, &o)); // not in multitouch mode
    TEST_ASSERT_FALSE(mm.mt_seen);
    TEST_ASSERT_FALSE(mm_report(&mm, b, MM_HEADER_LEN + 3u, 32, false, &o));
    TEST_ASSERT_FALSE(mm.mt_seen); // malformed: no evidence either way
    TEST_ASSERT_TRUE(mm_report(&mm, b, MM_HEADER_LEN, 32, false, &o));
    TEST_ASSERT_TRUE(mm.mt_seen); // the mouse really is in multitouch mode (LIST_DEVICES)
    TEST_ASSERT_TRUE(mm_report(&mm, b, MM_HEADER_LEN + 15u * MM_TOUCH_LEN, 32, false, &o));
    TEST_ASSERT_FALSE(mm_report(&mm, b, MM_HEADER_LEN + 16u * MM_TOUCH_LEN, 32, false, &o));
    TEST_ASSERT_FALSE(mm_report(&mm, b, MM_HEADER_LEN + 3u, 32, false, &o));
    TEST_ASSERT_FALSE(mm_report(&mm, b, 8, 32, false, &o));
    TEST_ASSERT_FALSE(mm_report(&mm, b, 0, 32, false, &o));
}

// M11: the mouse can accept the enable yet keep sending plain reports.
static void test_enable_ignored(void) {
    const uint8_t b[MM_HEADER_LEN + MM_TOUCH_LEN] = {0};
    mm_out_t o;
    mm.active = true;
    for (unsigned i = 0; i < MM_PLAIN_LIMIT; i++) mm_report(&mm, b, MM_PLAIN_LEN, 32, false, &o);
    mm_enable_accepted(&mm); // plain reports before the acceptance don't count
    TEST_ASSERT_FALSE(mm_enable_ignored(&mm));
    for (unsigned i = 0; i + 1u < MM_PLAIN_LIMIT; i++) mm_report(&mm, b, MM_PLAIN_LEN, 32, false, &o);
    TEST_ASSERT_FALSE(mm_enable_ignored(&mm));
    mm_report(&mm, b, MM_PLAIN_LEN, 32, false, &o);
    TEST_ASSERT_TRUE(mm_enable_ignored(&mm));
    mm_enable_accepted(&mm); // sent again: start counting afresh
    TEST_ASSERT_FALSE(mm_enable_ignored(&mm));
    // A multitouch report proves it switched, whatever came before.
    for (unsigned i = 0; i < MM_PLAIN_LIMIT; i++) mm_report(&mm, b, MM_PLAIN_LEN, 32, false, &o);
    mm_report(&mm, b, MM_HEADER_LEN + MM_TOUCH_LEN, 32, false, &o);
    TEST_ASSERT_FALSE(mm_enable_ignored(&mm));
    mm.active = false; // refused or not a Magic Mouse: nothing to resend
    TEST_ASSERT_FALSE(mm_enable_ignored(&mm));
}

// Speed 32: one detent per (64 - 32) * 7 = 224 units, the rest carried over.
static void test_vertical_scroll(void) {
    body_t r = body(0, 0, 0);
    touch(&r, 1, 0, 0, 20, START);
    TEST_ASSERT_EQUAL(0, run(&r, 32, false).wheel);
    const int ys[] = {-100, -230, -440, -460};
    const int want[] = {0, 1, 0, 1};
    for (size_t i = 0; i < 4; i++) {
        r = body(0, 0, 0);
        touch(&r, 1, 0, ys[i], 20, DRAG);
        mm_out_t o = run(&r, 32, false);
        TEST_ASSERT_EQUAL_MESSAGE(want[i], o.wheel, "step");
        TEST_ASSERT_EQUAL(0, o.pan);
    }
    r = body(0, 0, 0); // back the other way, from the anchor at -448: one detent down
    touch(&r, 1, 0, -200, 20, DRAG);
    TEST_ASSERT_EQUAL(-1, run(&r, 32, false).wheel);
}

static void test_horizontal_scroll_and_speed(void) {
    body_t r = body(0, 0, 0);
    touch(&r, 4, 100, 0, 20, START);
    run(&r, 63, false);
    r = body(0, 0, 0);
    touch(&r, 4, 100 + 3 * 7, 0, 20, DRAG); // speed 63: 7 units per detent
    mm_out_t o = run(&r, 63, false);
    TEST_ASSERT_EQUAL(3, o.pan); // finger to the right: pan right
    TEST_ASSERT_EQUAL(0, o.wheel);
    r = body(0, 0, 0);
    touch(&r, 4, -2000, 0, 20, DRAG);
    TEST_ASSERT_EQUAL(-127, run(&r, 63, false).pan); // clamped
    r = body(0, 0, 0);
    touch(&r, 4, 500, 0, 20, DRAG);
    TEST_ASSERT_EQUAL(0, run(&r, 0, false).pan); // speed 0: off
}

// A drag whose start was missed (or a touch id reused after a lift) starts
// where it is, instead of jumping from an old anchor.
static void test_no_jump_without_start(void) {
    body_t r = body(0, 0, 0);
    touch(&r, 2, 0, 0, 20, START);
    run(&r, 32, false);
    r = body(0, 0, 0); // finger lifted: no records
    run(&r, 32, false);
    r = body(0, 0, 0);
    touch(&r, 2, 0, -1000, 20, DRAG);
    TEST_ASSERT_EQUAL(0, run(&r, 32, false).wheel);
    r = body(0, 0, 0);
    touch(&r, 2, 0, -1230, 20, DRAG);
    TEST_ASSERT_EQUAL(1, run(&r, 32, false).wheel);
    r = body(0, 0, 0); // lifting state: no scroll, and not down any more
    touch(&r, 2, 0, -2000, 20, LIFT);
    TEST_ASSERT_EQUAL(0, run(&r, 32, false).wheel);
}

static void test_two_fingers_add_up(void) {
    body_t r = body(0, 0, 0);
    touch(&r, 1, -200, 0, 20, START);
    touch(&r, 2, 200, 0, 20, START);
    run(&r, 32, false);
    r = body(0, 0, 0);
    touch(&r, 1, -200, -224, 20, DRAG);
    touch(&r, 2, 200, -224, 20, DRAG);
    TEST_ASSERT_EQUAL(2, run(&r, 32, false).wheel);
}

static void test_buttons_without_middle(void) {
    body_t r = body(0x01, 0, 0);
    touch(&r, 1, 0, 0, 20, DRAG);
    TEST_ASSERT_EQUAL_HEX8(0x01, run(&r, 32, false).buttons);
    r = body(0x82, 0, 0); // only the two button bits count
    TEST_ASSERT_EQUAL_HEX8(0x02, run(&r, 32, false).buttons);
}

static void test_middle_click(void) {
    body_t r = body(0x01, 0, 0); // one firm finger in the middle: middle click
    touch(&r, 1, 100, 0, 20, START);
    TEST_ASSERT_EQUAL_HEX8(0x04, run(&r, 32, true).buttons);
    r = body(0x01, 0, 0); // held: stays middle wherever the finger goes
    touch(&r, 1, -600, 0, 20, DRAG);
    TEST_ASSERT_EQUAL_HEX8(0x04, run(&r, 32, true).buttons);
    r = body(0x00, 0, 0);
    TEST_ASSERT_EQUAL_HEX8(0x00, run(&r, 32, true).buttons);
    r = body(0x01, 0, 0); // on the right: right click, whatever the mouse guessed
    touch(&r, 1, 400, 0, 20, DRAG);
    TEST_ASSERT_EQUAL_HEX8(0x02, run(&r, 32, true).buttons);
    run(&(body_t){.len = MM_PLAIN_LEN}, 32, true);
    r = body(0x01, 0, 0); // two firm fingers: the mouse's guess
    touch(&r, 1, 0, 0, 20, DRAG);
    touch(&r, 2, 300, 0, 20, DRAG);
    TEST_ASSERT_EQUAL_HEX8(0x01, run(&r, 32, true).buttons);
    run(&(body_t){.len = MM_PLAIN_LEN}, 32, true);
    r = body(0x01, 0, 0); // a light touch doesn't count
    touch(&r, 1, 0, 0, MM_FIRM_SIZE - 1u, DRAG);
    TEST_ASSERT_EQUAL_HEX8(0x01, run(&r, 32, true).buttons);
}

// Through hid_dev: X/Y from the descriptor, wheel and buttons from touches.
static hub_t h;
static settings_t settings;
static hid_dev_t dev;

static bool usb_mouse(uint8_t want[7]) {
    hid_report_t r;
    bool found = false;
    while (hub_next_report(&h, 1, &r)) {
        hub_report_sent(&h, &r);
        if (r.report_id == 3) {
            found = true;
            memcpy(want, r.data, 7);
        }
    }
    return found;
}

static void test_through_hid_dev(void) {
    settings_defaults(&settings);
    TEST_ASSERT_EQUAL(MM_SPEED_DEFAULT, settings.magic_mouse_scroll);
    TEST_ASSERT_EQUAL(0, settings.magic_mouse_middle);
    hub_init(&h, &settings, NULL);
    hub_usb_mount(&h);
    uint8_t slot = (uint8_t)hub_connect(&h, DEV_KIND_CLASSIC);
    hid_dev_init(&dev);
    hid_desc_parse(&dev.layout, 0, k_magic_mouse, sizeof k_magic_mouse);
    dev.mm.active = true;
    body_t r = body(0, 5, -3);
    touch(&r, 1, 0, 0, 20, START);
    TEST_ASSERT_EQUAL(HID_DEV_INPUT, hid_dev_report(&dev, &h, slot, 0, MM_REPORT_ID, r.b, r.len, 0));
    uint8_t got[7];
    TEST_ASSERT_TRUE(usb_mouse(got));
    const uint8_t move[7] = {0x00, 0x05, 0x00, 0xFD, 0xFF, 0x00, 0x00};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(move, got, 7);
    r = body(0, 0, 0);
    touch(&r, 1, 0, -448, 20, DRAG);
    hid_dev_report(&dev, &h, slot, 0, MM_REPORT_ID, r.b, r.len, 10);
    TEST_ASSERT_TRUE(usb_mouse(got));
    TEST_ASSERT_EQUAL_INT8(4, (int8_t)got[5]); // default speed 48: (64 - 48) * 7 = 112 units a step
    // Not active (enable refused or settings off): touches are ignored.
    dev.mm.active = false;
    r = body(0, 0, 0);
    touch(&r, 1, 0, -1000, 20, DRAG);
    hid_dev_report(&dev, &h, slot, 0, MM_REPORT_ID, r.b, r.len, 20);
    TEST_ASSERT_FALSE(usb_mouse(got)); // nothing moved
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_detect);
    RUN_TEST(test_record_decode);
    RUN_TEST(test_lengths);
    RUN_TEST(test_enable_ignored);
    RUN_TEST(test_vertical_scroll);
    RUN_TEST(test_horizontal_scroll_and_speed);
    RUN_TEST(test_no_jump_without_start);
    RUN_TEST(test_two_fingers_add_up);
    RUN_TEST(test_buttons_without_middle);
    RUN_TEST(test_middle_click);
    RUN_TEST(test_through_hid_dev);
    return UNITY_END();
}
