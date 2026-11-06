// Pipeline behaviour from SPEC §5.2-5.6, driven through the hub API the way
// the USB adapter and Bluetooth/INJECT do.
#include <string.h>

#include "core/hub.h"
#include "unity.h"

static hub_t h;
static settings_t settings;
static int wakeup_calls;
static int led_pushes;
static uint8_t led_last_id, led_last_value;

static void io_wakeup(void) {
    wakeup_calls++;
}

static void io_leds(uint8_t id, uint8_t leds) {
    led_pushes++;
    led_last_id = id;
    led_last_value = leds;
}

void setUp(void) {
    settings_defaults(&settings);
    const hub_io_t io = {.set_device_leds = io_leds, .remote_wakeup = io_wakeup};
    hub_init(&h, &settings, &io);
    hub_usb_mount(&h);
    wakeup_calls = led_pushes = 0;
}

void tearDown(void) {
}

// Sends (and commits) the next report due on `iface`; false if none.
static bool send(uint8_t iface, hid_report_t *out) {
    hid_report_t tmp;
    hid_report_t *r = out != NULL ? out : &tmp;
    if (!hub_next_report(&h, iface, r)) return false;
    hub_report_sent(&h, r);
    return true;
}

static void drain(void) {
    while (send(0, NULL) || send(1, NULL)) {
    }
}

static int kbd(uint8_t mods, const uint8_t *keys, size_t n) {
    int id = hub_connect(&h, DEV_KIND_VIRTUAL);
    hub_keyboard(&h, (uint8_t)id, mods, keys, n, 0);
    return id;
}

// --- §5.2 routing -----------------------------------------------------------

static void test_report_protocol_goes_to_nkro_only(void) {
    const uint8_t a[] = {0x04};
    kbd(0x02, a, 1);
    hid_report_t r;
    TEST_ASSERT_FALSE(hub_next_report(&h, 0, &r)); // interface 0 silent
    TEST_ASSERT_TRUE(send(1, &r));
    TEST_ASSERT_EQUAL_UINT8(1, r.report_id);
    TEST_ASSERT_EQUAL_UINT8(0x02, r.data[0]);
    TEST_ASSERT_EQUAL_HEX8(0x10, r.data[1]);
    TEST_ASSERT_FALSE(hub_next_report(&h, 1, &r)); // unchanged: nothing more
    TEST_ASSERT_EQUAL_UINT32(1, h.counters.reports_out);
}

static void test_boot_protocol_goes_to_interface_0_only(void) {
    hub_usb_set_protocol(&h, 0, USB_PROTOCOL_BOOT);
    const uint8_t a[] = {0x04};
    kbd(0, a, 1);
    hid_report_t r;
    TEST_ASSERT_FALSE(hub_next_report(&h, 1, &r));
    TEST_ASSERT_TRUE(send(0, &r));
    TEST_ASSERT_EQUAL_UINT8(0, r.report_id);
    TEST_ASSERT_EQUAL_HEX8(0x04, r.data[2]);
}

static void test_force_6kro(void) {
    settings.force_6kro = 1;
    const uint8_t a[] = {0x04};
    kbd(0, a, 1);
    hid_report_t r;
    TEST_ASSERT_FALSE(hub_next_report(&h, 1, &r));
    TEST_ASSERT_TRUE(send(0, &r));
}

static void test_route_switch_releases_old_interface(void) {
    const uint8_t a[] = {0x04};
    kbd(0, a, 1);
    drain(); // A down on interface 1
    hub_usb_set_protocol(&h, 0, USB_PROTOCOL_BOOT);
    hid_report_t r;
    TEST_ASSERT_TRUE(send(1, &r)); // release on the old route
    TEST_ASSERT_EQUAL_UINT8(1, r.report_id);
    for (size_t i = 0; i < r.len; i++) TEST_ASSERT_EQUAL_HEX8(0, r.data[i]);
    TEST_ASSERT_TRUE(send(0, &r)); // A on the new route
    TEST_ASSERT_EQUAL_HEX8(0x04, r.data[2]);
}

static void test_bus_reset_returns_to_report_protocol(void) {
    hub_usb_set_protocol(&h, 0, USB_PROTOCOL_BOOT);
    hub_usb_set_protocol(&h, 1, USB_PROTOCOL_BOOT); // not counted: interface 1
    hub_usb_set_protocol(&h, 0, 7);                 // invalid: not counted
    TEST_ASSERT_EQUAL_UINT32(1, h.counters.boot_protocol_sets);
    TEST_ASSERT_TRUE(hub_boot_route(&h));
    hub_usb_mount(&h);
    TEST_ASSERT_FALSE(hub_boot_route(&h));
}

static void test_consumer_and_mouse_always_interface_1(void) {
    hub_usb_set_protocol(&h, 0, USB_PROTOCOL_BOOT);
    int id = hub_connect(&h, DEV_KIND_VIRTUAL);
    hub_consumer(&h, (uint8_t)id, 0xE9, 0);
    hub_mouse(&h, (uint8_t)id, 0, 3, -2, 0, 0, 0);
    hid_report_t r;
    TEST_ASSERT_FALSE(hub_next_report(&h, 0, &r));
    TEST_ASSERT_TRUE(send(1, &r));
    TEST_ASSERT_EQUAL_UINT8(2, r.report_id);
    TEST_ASSERT_EQUAL_HEX8(0xE9, r.data[0]);
    TEST_ASSERT_TRUE(send(1, &r));
    TEST_ASSERT_EQUAL_UINT8(3, r.report_id);
}

// --- §5.3 merging -----------------------------------------------------------

static void test_send_only_on_change_across_devices(void) {
    const uint8_t a[] = {0x04};
    int d1 = kbd(0, a, 1);
    drain();
    int d2 = kbd(0, a, 1); // same key on a second device: merged unchanged
    hid_report_t r;
    TEST_ASSERT_FALSE(hub_next_report(&h, 1, &r));
    hub_keyboard(&h, (uint8_t)d1, 0, NULL, 0, 0); // still held by d2
    TEST_ASSERT_FALSE(hub_next_report(&h, 1, &r));
    hub_keyboard(&h, (uint8_t)d2, 0, NULL, 0, 0);
    TEST_ASSERT_TRUE(send(1, &r));
    TEST_ASSERT_EQUAL_HEX8(0, r.data[1]);
}

static void test_mouse_deltas_summed_and_split(void) {
    int a = hub_connect(&h, DEV_KIND_VIRTUAL), b = hub_connect(&h, DEV_KIND_VIRTUAL);
    hub_mouse(&h, (uint8_t)a, 0, 30000, 1, 1, 0, 0);
    hub_mouse(&h, (uint8_t)b, 0, 30000, -1, 1, -1, 0);
    hid_report_t r;
    TEST_ASSERT_TRUE(send(1, &r));
    TEST_ASSERT_EQUAL_INT32(32767, r.dx); // clamped, remainder carried
    TEST_ASSERT_EQUAL_INT32(0, r.dy);
    TEST_ASSERT_EQUAL_INT32(2, r.wheel);
    TEST_ASSERT_EQUAL_INT32(-1, r.pan);
    TEST_ASSERT_EQUAL_HEX8(0xFF, r.data[1]);
    TEST_ASSERT_EQUAL_HEX8(0x7F, r.data[2]);
    TEST_ASSERT_TRUE(send(1, &r));
    TEST_ASSERT_EQUAL_INT32(60000 - 32767, r.dx);
    TEST_ASSERT_FALSE(send(1, &r));
}

static void test_mouse_buttons_merged(void) {
    int a = hub_connect(&h, DEV_KIND_VIRTUAL), b = hub_connect(&h, DEV_KIND_VIRTUAL);
    hub_mouse(&h, (uint8_t)a, 0x01, 0, 0, 0, 0, 0);
    hub_mouse(&h, (uint8_t)b, 0x02, 0, 0, 0, 0, 0);
    hid_report_t r;
    TEST_ASSERT_TRUE(send(1, &r));
    TEST_ASSERT_EQUAL_HEX8(0x03, r.data[0]);
    TEST_ASSERT_FALSE(send(1, &r));
}

static void test_unknown_device_counts_drop(void) {
    TEST_ASSERT_FALSE(hub_keyboard(&h, 3, 0, NULL, 0, 0));
    TEST_ASSERT_FALSE(hub_mouse(&h, 9, 0, 0, 0, 0, 0, 0));
    TEST_ASSERT_EQUAL_UINT32(2, h.counters.reports_dropped);
    TEST_ASSERT_EQUAL_UINT32(0, h.counters.reports_in);
}

static void test_nkro_unrepresentable_key_counted(void) {
    const uint8_t k[] = {0x87}; // International1: alone, the NKRO report is unchanged
    kbd(0, k, 1);
    drain();
    TEST_ASSERT_EQUAL_UINT32(1, h.counters.reports_dropped);
    hub_usb_set_protocol(&h, 0, USB_PROTOCOL_BOOT); // boot reports carry it
    int id = kbd(0, k, 1);
    TEST_ASSERT_EQUAL_UINT32(1, h.counters.reports_dropped);
    hub_disconnect(&h, (uint8_t)id);
}

// --- keyboard state queue (no transitions lost) --------------------------------

static bool nkro_has(const hid_report_t *r, uint8_t usage) {
    return (r->data[1 + usage / 8u] >> (usage % 8u)) & 1u;
}

// Press and release before the host polls: both states still reach it.
static void test_tap_between_polls_is_not_lost(void) {
    const uint8_t a[] = {0x04};
    int id = hub_connect(&h, DEV_KIND_VIRTUAL);
    hub_keyboard(&h, (uint8_t)id, 0, a, 1, 0);
    hub_keyboard(&h, (uint8_t)id, 0, NULL, 0, 0);
    hid_report_t r;
    TEST_ASSERT_TRUE(send(1, &r));
    TEST_ASSERT_TRUE(nkro_has(&r, 0x04)); // press...
    TEST_ASSERT_TRUE(send(1, &r));
    TEST_ASSERT_FALSE(nkro_has(&r, 0x04)); // ...then release
    TEST_ASSERT_FALSE(send(1, &r));
    TEST_ASSERT_EQUAL_UINT32(0, h.counters.reports_dropped);
    TEST_ASSERT_EQUAL_UINT8(1, h.counters.kbq_max);
}

static void test_queue_order_across_devices_boot_route(void) {
    hub_usb_set_protocol(&h, 0, USB_PROTOCOL_BOOT);
    const uint8_t a[] = {0x04}, b[] = {0x05};
    int x = hub_connect(&h, DEV_KIND_VIRTUAL), y = hub_connect(&h, DEV_KIND_VIRTUAL);
    hub_keyboard(&h, (uint8_t)x, 0, a, 1, 0);    // A
    hub_keyboard(&h, (uint8_t)y, 0, b, 1, 0);    // A+B
    hub_keyboard(&h, (uint8_t)x, 0, NULL, 0, 0); // B
    hub_keyboard(&h, (uint8_t)y, 0, NULL, 0, 0); // none
    const uint8_t expect[4][2] = {{0x04, 0}, {0x04, 0x05}, {0x05, 0}, {0, 0}};
    hid_report_t r;
    for (int i = 0; i < 4; i++) {
        TEST_ASSERT_FALSE(hub_next_report(&h, 1, &r)); // NKRO route stays silent
        TEST_ASSERT_TRUE(send(0, &r));
        TEST_ASSERT_EQUAL_HEX8(expect[i][0], r.data[2]);
        TEST_ASSERT_EQUAL_HEX8(expect[i][1], r.data[3]);
    }
    TEST_ASSERT_FALSE(send(0, &r));
}

static void test_no_queueing_when_each_state_was_sent(void) {
    const uint8_t a[] = {0x04};
    int id = hub_connect(&h, DEV_KIND_VIRTUAL);
    for (int i = 0; i < 20; i++) {
        hub_keyboard(&h, (uint8_t)id, 0, (i & 1) ? NULL : a, (i & 1) ? 0u : 1u, 0);
        TEST_ASSERT_TRUE(send(1, NULL));
    }
    TEST_ASSERT_EQUAL_UINT8(0, h.counters.kbq_max);
}

static void test_queue_overflow_counts_drops(void) {
    const uint8_t a[] = {0x04};
    int id = hub_connect(&h, DEV_KIND_VIRTUAL);
    // 2 * HUB_KB_QUEUE + 1 changes without a poll: 2 * HUB_KB_QUEUE states
    // are superseded; the first HUB_KB_QUEUE are queued, the rest lost and
    // counted.
    for (unsigned i = 0; i < 2u * HUB_KB_QUEUE + 1u; i++) {
        hub_keyboard(&h, (uint8_t)id, 0, (i & 1u) ? NULL : a, (i & 1u) ? 0u : 1u, 0);
    }
    TEST_ASSERT_EQUAL_UINT8(HUB_KB_QUEUE, h.counters.kbq_max);
    TEST_ASSERT_EQUAL_UINT32(HUB_KB_QUEUE, h.counters.reports_dropped);
    hid_report_t r;
    int sent = 0;
    while (send(1, &r)) sent++;
    TEST_ASSERT_EQUAL_INT(HUB_KB_QUEUE + 1, sent); // queued states, then the latest
    TEST_ASSERT_TRUE(nkro_has(&r, 0x04));          // ends as the device is now: pressed
}

static void test_queue_cleared_by_suspend_and_route_switch(void) {
    const uint8_t a[] = {0x04};
    int id = hub_connect(&h, DEV_KIND_VIRTUAL);
    hub_keyboard(&h, (uint8_t)id, 0, a, 1, 0);
    hub_keyboard(&h, (uint8_t)id, 0, NULL, 0, 0);
    hub_usb_set_protocol(&h, 0, USB_PROTOCOL_BOOT); // route switch: history dropped
    TEST_ASSERT_EQUAL_UINT8(0, h.kbq_count);
    hub_keyboard(&h, (uint8_t)id, 0, a, 1, 0);
    hub_keyboard(&h, (uint8_t)id, 0, NULL, 0, 0);
    // The unsent "released" from before the switch, then the press.
    TEST_ASSERT_EQUAL_UINT8(2, h.kbq_count);
    hub_usb_suspend(&h, false);
    TEST_ASSERT_EQUAL_UINT8(0, h.kbq_count);
    hub_keyboard(&h, (uint8_t)id, 0, a, 1, 0); // suspended: not queued
    hub_keyboard(&h, (uint8_t)id, 0, NULL, 0, 0);
    TEST_ASSERT_EQUAL_UINT8(0, h.kbq_count);
}

static void test_queued_state_invisible_on_route_is_skipped(void) {
    const uint8_t hi[] = {0x87}; // can't be carried by NKRO
    int id = hub_connect(&h, DEV_KIND_VIRTUAL);
    hub_keyboard(&h, (uint8_t)id, 0, hi, 1, 0);
    const uint8_t a[] = {0x04};
    hub_keyboard(&h, (uint8_t)id, 0, a, 1, 0);
    hid_report_t r;
    TEST_ASSERT_TRUE(send(1, &r)); // the 0x87-only state looks like "nothing": skipped
    TEST_ASSERT_TRUE(nkro_has(&r, 0x04));
    TEST_ASSERT_FALSE(send(1, &r));
}

static void test_per_device_report_count_and_ignored(void) {
    const uint8_t a[] = {0x04};
    int id = kbd(0, a, 1);
    hub_keyboard(&h, (uint8_t)id, 0, NULL, 0, 0);
    TEST_ASSERT_EQUAL_UINT32(2, devices_get(&h.devices, (uint8_t)id)->reports);
    hub_report_ignored(&h);
    TEST_ASSERT_EQUAL_UINT32(1, h.counters.reports_ignored);
    TEST_ASSERT_EQUAL_UINT32(0, h.counters.reports_dropped);
}

// SECURITY.md SEC-30: a flooding Bluetooth device is capped per second.
static void test_rate_limit_per_bluetooth_device(void) {
    int bt = hub_connect(&h, DEV_KIND_CLASSIC);
    int other = hub_connect(&h, DEV_KIND_BLE);
    uint32_t t = 5000;
    for (uint32_t i = 0; i < HUB_RATE_MAX; i++) {
        TEST_ASSERT_TRUE(hub_mouse(&h, (uint8_t)bt, 0, 1, 0, 0, 0, t + i % 1000u));
    }
    TEST_ASSERT_FALSE(hub_mouse(&h, (uint8_t)bt, 0, 1, 0, 0, 0, t + 999));
    TEST_ASSERT_FALSE(hub_mouse(&h, (uint8_t)bt, 0, 1, 0, 0, 0, t + 999));
    TEST_ASSERT_EQUAL_UINT32(2, h.counters.rate_limited);
    TEST_ASSERT_EQUAL_UINT32(HUB_RATE_MAX, devices_get(&h.devices, (uint8_t)bt)->reports);
    // Other devices keep their own budget.
    TEST_ASSERT_TRUE(hub_mouse(&h, (uint8_t)other, 0, 1, 0, 0, 0, t + 999));
    // The next second starts afresh.
    TEST_ASSERT_TRUE(hub_mouse(&h, (uint8_t)bt, 0, 1, 0, 0, 0, t + 1000));
    TEST_ASSERT_EQUAL_UINT32(2, h.counters.rate_limited);
}

static void test_rate_limit_skips_virtual_devices(void) {
    int v = hub_connect(&h, DEV_KIND_VIRTUAL);
    for (uint32_t i = 0; i < HUB_RATE_MAX + 50u; i++) {
        TEST_ASSERT_TRUE(hub_mouse(&h, (uint8_t)v, 0, 1, 0, 0, 0, 0));
    }
    TEST_ASSERT_EQUAL_UINT32(0, h.counters.rate_limited);
}

// --- §5.4 stuck keys ----------------------------------------------------------

static void test_disconnect_releases_keys(void) {
    const uint8_t a[] = {0x04};
    int id = kbd(0x02, a, 1);
    drain();
    TEST_ASSERT_TRUE(hub_disconnect(&h, (uint8_t)id));
    hid_report_t r;
    TEST_ASSERT_TRUE(send(1, &r));
    TEST_ASSERT_EQUAL_HEX8(0, r.data[0]);
    TEST_ASSERT_EQUAL_HEX8(0, r.data[1]);
    TEST_ASSERT_FALSE(hub_disconnect(&h, (uint8_t)id));
}

static void test_disconnect_keeps_other_devices_keys(void) {
    const uint8_t a[] = {0x04}, b[] = {0x05};
    int d1 = kbd(0, a, 1);
    kbd(0, b, 1);
    drain();
    hub_disconnect(&h, (uint8_t)d1);
    hid_report_t r;
    TEST_ASSERT_TRUE(send(1, &r));
    TEST_ASSERT_EQUAL_HEX8(0x20, r.data[1]); // only 0x05
}

static void test_resume_resends_current_state(void) {
    const uint8_t a[] = {0x04};
    kbd(0, a, 1);
    drain();
    hub_usb_suspend(&h, false);
    hid_report_t r;
    TEST_ASSERT_FALSE(hub_next_report(&h, 1, &r)); // nothing while suspended
    hub_usb_resume(&h);
    TEST_ASSERT_FALSE(hub_next_report(&h, 0, &r)); // interface 0 stays silent
    TEST_ASSERT_TRUE(send(1, &r));
    TEST_ASSERT_EQUAL_UINT8(1, r.report_id);
    TEST_ASSERT_EQUAL_HEX8(0x10, r.data[1]);
}

static void test_bus_reset_resends_held_keys(void) {
    const uint8_t a[] = {0x04};
    kbd(0, a, 1);
    drain();
    hub_usb_unmount(&h);
    hid_report_t r;
    TEST_ASSERT_FALSE(hub_next_report(&h, 1, &r));
    hub_usb_mount(&h);
    TEST_ASSERT_TRUE(send(1, &r));
    TEST_ASSERT_EQUAL_HEX8(0x10, r.data[1]);
}

// --- §5.5 LEDs ----------------------------------------------------------------

static void test_leds_fan_out_and_push_on_connect(void) {
    int a = hub_connect(&h, DEV_KIND_VIRTUAL);
    TEST_ASSERT_EQUAL_INT(1, led_pushes); // pushed on connect (state 0)
    const uint8_t caps[] = {0x02};
    hub_usb_led_report(&h, 0, 0, caps, 1);
    TEST_ASSERT_EQUAL_INT(2, led_pushes);
    TEST_ASSERT_EQUAL_UINT8(0x02, devices_get(&h.devices, (uint8_t)a)->leds);
    hub_usb_led_report(&h, 1, 1, caps, 1); // same state via interface 1: no push
    TEST_ASSERT_EQUAL_INT(2, led_pushes);
    int b = hub_connect(&h, DEV_KIND_VIRTUAL);
    TEST_ASSERT_EQUAL_INT(3, led_pushes);
    TEST_ASSERT_EQUAL_UINT8((uint8_t)b, led_last_id);
    TEST_ASSERT_EQUAL_UINT8(0x02, led_last_value);
    const uint8_t num_caps[] = {0x03};
    hub_usb_led_report(&h, 1, 1, num_caps, 1);
    TEST_ASSERT_EQUAL_INT(5, led_pushes); // both devices
}

// --- §5.6 remote wakeup -------------------------------------------------------

static void test_wakeup_on_press_and_key_dropped(void) {
    int id = hub_connect(&h, DEV_KIND_VIRTUAL);
    hub_usb_suspend(&h, true);
    const uint8_t a[] = {0x04};
    hub_keyboard(&h, (uint8_t)id, 0, a, 1, 100);
    TEST_ASSERT_EQUAL_INT(1, wakeup_calls);
    TEST_ASSERT_EQUAL_UINT32(1, h.counters.wakeups);
    hub_usb_resume(&h);
    hid_report_t r;
    TEST_ASSERT_TRUE(send(1, &r)); // resend: waking key absent
    TEST_ASSERT_EQUAL_HEX8(0, r.data[1]);
    drain(); // consumer/mouse resends
    hub_keyboard(&h, (uint8_t)id, 0, a, 1, 200); // still held: stays hidden
    TEST_ASSERT_FALSE(send(1, &r));
    hub_keyboard(&h, (uint8_t)id, 0, NULL, 0, 300); // release is harmless
    TEST_ASSERT_FALSE(send(1, &r));
    hub_keyboard(&h, (uint8_t)id, 0, a, 1, 400); // next press types
    TEST_ASSERT_TRUE(send(1, &r));
    TEST_ASSERT_EQUAL_HEX8(0x10, r.data[1]);
}

static void test_no_wakeup_when_host_disallowed(void) {
    int id = hub_connect(&h, DEV_KIND_VIRTUAL);
    hub_usb_suspend(&h, false);
    const uint8_t a[] = {0x04};
    hub_keyboard(&h, (uint8_t)id, 0, a, 1, 0);
    TEST_ASSERT_EQUAL_INT(0, wakeup_calls);
}

static void test_wakeup_rate_limited_and_retried(void) {
    int id = hub_connect(&h, DEV_KIND_VIRTUAL);
    hub_usb_suspend(&h, true);
    const uint8_t a[] = {0x04}, b[] = {0x05};
    hub_keyboard(&h, (uint8_t)id, 0, a, 1, 1000);
    hub_keyboard(&h, (uint8_t)id, 0, NULL, 0, 1100);
    hub_keyboard(&h, (uint8_t)id, 0, b, 1, 1200);
    TEST_ASSERT_EQUAL_INT(1, wakeup_calls);
    hub_keyboard(&h, (uint8_t)id, 0, NULL, 0, 1900);
    hub_keyboard(&h, (uint8_t)id, 0, a, 1, 1000 + HUB_WAKEUP_RETRY_MS);
    TEST_ASSERT_EQUAL_INT(2, wakeup_calls);
}

static void test_release_and_motion_do_not_wake(void) {
    const uint8_t a[] = {0x04};
    int id = kbd(0, a, 1);
    hub_usb_suspend(&h, true);
    hub_keyboard(&h, (uint8_t)id, 0, NULL, 0, 0);
    hub_mouse(&h, (uint8_t)id, 0, 50, 50, 1, 1, 0);
    TEST_ASSERT_EQUAL_INT(0, wakeup_calls);
    hub_usb_resume(&h);
    drain();
    hid_report_t r;
    // Motion during suspend discarded.
    TEST_ASSERT_FALSE(send(1, &r));
}

// A mouse button wakes the host; the waking press is swallowed until it is
// released, so nothing clicks on resume (SPEC §5.6).
static void test_mouse_button_wakes_and_is_dropped(void) {
    int id = hub_connect(&h, DEV_KIND_VIRTUAL);
    hub_usb_suspend(&h, true);
    hub_mouse(&h, (uint8_t)id, 0x01, 5, 5, 0, 0, 0);
    TEST_ASSERT_EQUAL_INT(1, wakeup_calls);
    hub_mouse(&h, (uint8_t)id, 0x01, 0, 0, 0, 0, 0); // still held: no second request
    TEST_ASSERT_EQUAL_INT(1, wakeup_calls);
    hub_usb_resume(&h);
    drain();
    hid_report_t r;
    // Held across resume, then moved: motion goes out, the button doesn't.
    hub_mouse(&h, (uint8_t)id, 0x01, 3, 0, 0, 0, 0);
    TEST_ASSERT_TRUE(send(1, &r));
    TEST_ASSERT_EQUAL_UINT8(3, r.report_id);
    TEST_ASSERT_EQUAL_HEX8(0x00, r.data[0]);
    TEST_ASSERT_EQUAL_HEX8(3, r.data[1]);
    // Released and pressed again: a real click.
    hub_mouse(&h, (uint8_t)id, 0x00, 0, 0, 0, 0, 0);
    hub_mouse(&h, (uint8_t)id, 0x01, 0, 0, 0, 0, 0);
    TEST_ASSERT_TRUE(send(1, &r));
    TEST_ASSERT_EQUAL_HEX8(0x01, r.data[0]);
    TEST_ASSERT_EQUAL_INT(1, wakeup_calls);
}

// Releasing a button during suspend doesn't wake; a new press does, and is
// masked after resume.
static void test_mouse_button_release_during_suspend(void) {
    int id = hub_connect(&h, DEV_KIND_VIRTUAL);
    hub_mouse(&h, (uint8_t)id, 0x02, 0, 0, 0, 0, 0); // right button held before suspend
    drain();
    hub_usb_suspend(&h, true);
    hub_mouse(&h, (uint8_t)id, 0x00, 0, 0, 0, 0, 0); // released while suspended: no wake
    TEST_ASSERT_EQUAL_INT(0, wakeup_calls);
    hub_mouse(&h, (uint8_t)id, 0x01, 0, 0, 0, 0, 0);
    TEST_ASSERT_EQUAL_INT(1, wakeup_calls);
    hub_usb_resume(&h);
    drain();
    TEST_ASSERT_EQUAL_HEX8(0x00, h.merged.mouse_buttons);
}

static void test_consumer_wakes_and_is_dropped(void) {
    int id = hub_connect(&h, DEV_KIND_VIRTUAL);
    hub_usb_suspend(&h, true);
    hub_consumer(&h, (uint8_t)id, 0xE9, 0);
    TEST_ASSERT_EQUAL_INT(1, wakeup_calls);
    hub_usb_resume(&h);
    hid_report_t r;
    send(1, &r); // NKRO resend
    TEST_ASSERT_TRUE(send(1, &r));
    TEST_ASSERT_EQUAL_UINT8(2, r.report_id);
    TEST_ASSERT_EQUAL_HEX8(0, r.data[0]);
}

static void test_get_report_reflects_state(void) {
    const uint8_t a[] = {0x04};
    kbd(0x01, a, 1);
    uint8_t buf[HID_REPORT_BODY_MAX];
    TEST_ASSERT_EQUAL_UINT8(HID_NKRO_SIZE - 1, hub_get_report(&h, 1, 1, buf));
    TEST_ASSERT_EQUAL_HEX8(0x01, buf[0]);
    TEST_ASSERT_EQUAL_UINT8(HID_BOOT_KBD_SIZE, hub_get_report(&h, 0, 0, buf));
    TEST_ASSERT_EQUAL_HEX8(0x00, buf[2]); // report route: interface 0 idle
    TEST_ASSERT_EQUAL_UINT8(0, hub_get_report(&h, 1, 9, buf));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_report_protocol_goes_to_nkro_only);
    RUN_TEST(test_boot_protocol_goes_to_interface_0_only);
    RUN_TEST(test_force_6kro);
    RUN_TEST(test_route_switch_releases_old_interface);
    RUN_TEST(test_bus_reset_returns_to_report_protocol);
    RUN_TEST(test_consumer_and_mouse_always_interface_1);
    RUN_TEST(test_send_only_on_change_across_devices);
    RUN_TEST(test_mouse_deltas_summed_and_split);
    RUN_TEST(test_mouse_buttons_merged);
    RUN_TEST(test_unknown_device_counts_drop);
    RUN_TEST(test_nkro_unrepresentable_key_counted);
    RUN_TEST(test_disconnect_releases_keys);
    RUN_TEST(test_disconnect_keeps_other_devices_keys);
    RUN_TEST(test_resume_resends_current_state);
    RUN_TEST(test_bus_reset_resends_held_keys);
    RUN_TEST(test_leds_fan_out_and_push_on_connect);
    RUN_TEST(test_wakeup_on_press_and_key_dropped);
    RUN_TEST(test_no_wakeup_when_host_disallowed);
    RUN_TEST(test_wakeup_rate_limited_and_retried);
    RUN_TEST(test_release_and_motion_do_not_wake);
    RUN_TEST(test_mouse_button_wakes_and_is_dropped);
    RUN_TEST(test_mouse_button_release_during_suspend);
    RUN_TEST(test_consumer_wakes_and_is_dropped);
    RUN_TEST(test_get_report_reflects_state);
    RUN_TEST(test_tap_between_polls_is_not_lost);
    RUN_TEST(test_queue_order_across_devices_boot_route);
    RUN_TEST(test_no_queueing_when_each_state_was_sent);
    RUN_TEST(test_queue_overflow_counts_drops);
    RUN_TEST(test_queue_cleared_by_suspend_and_route_switch);
    RUN_TEST(test_queued_state_invisible_on_route_is_skipped);
    RUN_TEST(test_per_device_report_count_and_ignored);
    RUN_TEST(test_rate_limit_per_bluetooth_device);
    RUN_TEST(test_rate_limit_skips_virtual_devices);
    return UNITY_END();
}
