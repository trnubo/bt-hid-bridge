#include <string.h>

#include "core/inject.h"
#include "test_vectors.h"
#include "unity.h"

static hub_t h;
static settings_t settings;
static inject_t inj;
static uint8_t resp[PROTO_PAYLOAD_MAX];
static size_t resp_len;

void setUp(void) {
    settings_defaults(&settings);
    hub_init(&h, &settings, NULL);
    hub_usb_mount(&h);
    inject_init(&inj);
}

void tearDown(void) {
}

static proto_st_t call(const uint8_t *req, size_t len, uint32_t now) {
    return inject_handle(&inj, &h, req, len, resp, &resp_len, now);
}

static uint8_t connect(void) {
    const uint8_t req[] = {INJECT_OP_CONNECT};
    TEST_ASSERT_EQUAL(PROTO_ST_OK, call(req, 1, 0));
    TEST_ASSERT_EQUAL_size_t(1, resp_len);
    return resp[0];
}

// Each vector runs on a fresh hub with one virtual device in slot 0.
static void test_vectors(void) {
    for (size_t i = 0; i < TV_INJECTS_COUNT; i++) {
        const tv_inject_t *v = &tv_injects[i];
        setUp();
        TEST_ASSERT_EQUAL_UINT8(0, connect());
        TEST_ASSERT_EQUAL_UINT8_MESSAGE(v->status, call(v->request, v->request_len, 0), v->name);
    }
}

static void test_connect_until_full(void) {
    for (uint8_t i = 0; i < BRIDGE_MAX_DEVICES; i++) TEST_ASSERT_EQUAL_UINT8(i, connect());
    const uint8_t req[] = {INJECT_OP_CONNECT};
    TEST_ASSERT_EQUAL(PROTO_ST_BUSY, call(req, 1, 0));
}

static void test_keyboard_reaches_pipeline(void) {
    uint8_t slot = connect();
    const uint8_t req[] = {INJECT_OP_KEYBOARD, slot, 0x02, 0x04};
    TEST_ASSERT_EQUAL(PROTO_ST_OK, call(req, sizeof req, 0));
    hid_report_t r;
    TEST_ASSERT_TRUE(hub_next_report(&h, 1, &r));
    TEST_ASSERT_EQUAL_HEX8(0x02, r.data[0]);
    TEST_ASSERT_EQUAL_HEX8(0x10, r.data[1]);
    TEST_ASSERT_EQUAL_UINT32(1, h.counters.reports_in);
}

static void test_many_keys_nkro(void) {
    uint8_t slot = connect();
    uint8_t req[3 + 20] = {INJECT_OP_KEYBOARD, slot, 0};
    for (uint8_t i = 0; i < 20; i++) req[3 + i] = (uint8_t)(0x04 + i);
    TEST_ASSERT_EQUAL(PROTO_ST_OK, call(req, sizeof req, 0));
    hid_report_t r;
    hub_next_report(&h, 1, &r);
    TEST_ASSERT_EQUAL_HEX8(0xF0, r.data[1]);
    TEST_ASSERT_EQUAL_HEX8(0xFF, r.data[2]);
    TEST_ASSERT_EQUAL_HEX8(0xFF, r.data[3]);
}

static void test_mouse_signed_fields(void) {
    uint8_t slot = connect();
    const uint8_t req[] = {INJECT_OP_MOUSE, slot, 0x01, 0xD4, 0xFE, 0x05, 0x00, 0xFF, 0x02};
    TEST_ASSERT_EQUAL(PROTO_ST_OK, call(req, sizeof req, 0));
    hid_report_t r;
    hub_next_report(&h, 1, &r);
    TEST_ASSERT_EQUAL_UINT8(3, r.report_id);
    TEST_ASSERT_EQUAL_INT32(-300, r.dx);
    TEST_ASSERT_EQUAL_INT32(5, r.dy);
    TEST_ASSERT_EQUAL_INT32(-1, r.wheel);
    TEST_ASSERT_EQUAL_INT32(2, r.pan);
}

static void test_get_reports_kind_and_leds(void) {
    uint8_t slot = connect();
    const uint8_t caps[] = {0x02};
    hub_usb_led_report(&h, 0, 0, caps, 1);
    const uint8_t req[] = {INJECT_OP_GET, slot};
    TEST_ASSERT_EQUAL(PROTO_ST_OK, call(req, sizeof req, 0));
    TEST_ASSERT_EQUAL_size_t(2, resp_len);
    TEST_ASSERT_EQUAL_UINT8(DEV_KIND_VIRTUAL, resp[0]);
    TEST_ASSERT_EQUAL_UINT8(0x02, resp[1]);
    const uint8_t empty[] = {INJECT_OP_GET, 3};
    TEST_ASSERT_EQUAL(PROTO_ST_OK, call(empty, sizeof empty, 0));
    TEST_ASSERT_EQUAL_UINT8(DEV_KIND_NONE, resp[0]);
}

static void test_cannot_drive_bluetooth_devices(void) {
    int bt = hub_connect(&h, DEV_KIND_CLASSIC);
    const uint8_t key[] = {INJECT_OP_KEYBOARD, (uint8_t)bt, 0, 0x04};
    const uint8_t disc[] = {INJECT_OP_DISCONNECT, (uint8_t)bt};
    TEST_ASSERT_EQUAL(PROTO_ST_BAD_VALUE, call(key, sizeof key, 0));
    TEST_ASSERT_EQUAL(PROTO_ST_BAD_VALUE, call(disc, sizeof disc, 0));
    TEST_ASSERT_NOT_NULL(devices_get(&h.devices, (uint8_t)bt));
}

static void test_too_many_keys_rejected(void) {
    uint8_t slot = connect();
    uint8_t req[PROTO_PAYLOAD_MAX + 1] = {INJECT_OP_KEYBOARD, slot, 0};
    TEST_ASSERT_EQUAL(PROTO_ST_BAD_LENGTH, call(req, sizeof req, 0));
}

static void test_schedule_presses_then_releases(void) {
    uint8_t slot = connect();
    const uint8_t req[] = {INJECT_OP_SCHEDULE, slot, 2, 0x00, 0x68};
    TEST_ASSERT_EQUAL(PROTO_ST_OK, call(req, sizeof req, 1000));
    hid_report_t r;
    inject_task(&inj, &h, 2999);
    TEST_ASSERT_FALSE(hub_next_report(&h, 1, &r));
    inject_task(&inj, &h, 3000);
    TEST_ASSERT_TRUE(hub_next_report(&h, 1, &r));
    TEST_ASSERT_EQUAL_HEX8(0x01, r.data[1 + (0x68 >> 3)]);
    hub_report_sent(&h, &r);
    inject_task(&inj, &h, 3000 + INJECT_SCHEDULE_HOLD_MS - 1);
    TEST_ASSERT_FALSE(hub_next_report(&h, 1, &r));
    inject_task(&inj, &h, 3000 + INJECT_SCHEDULE_HOLD_MS);
    TEST_ASSERT_TRUE(hub_next_report(&h, 1, &r));
    TEST_ASSERT_EQUAL_HEX8(0x00, r.data[1 + (0x68 >> 3)]);
    TEST_ASSERT_FALSE(inj.armed);
}

static void test_schedule_cancelled_by_disconnect(void) {
    uint8_t slot = connect();
    const uint8_t req[] = {INJECT_OP_SCHEDULE, slot, 1, 0x00, 0x68};
    call(req, sizeof req, 0);
    const uint8_t disc[] = {INJECT_OP_DISCONNECT, slot};
    call(disc, sizeof disc, 0);
    TEST_ASSERT_FALSE(inj.armed);
    inject_task(&inj, &h, 5000);
    TEST_ASSERT_EQUAL_UINT32(0, h.counters.reports_in);
}

static void test_schedule_wakes_suspended_host(void) {
    uint8_t slot = connect();
    const uint8_t req[] = {INJECT_OP_SCHEDULE, slot, 1, 0x00, 0x68};
    call(req, sizeof req, 0);
    hub_usb_suspend(&h, true);
    inject_task(&inj, &h, 1000);
    TEST_ASSERT_EQUAL_UINT32(1, h.counters.wakeups);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_vectors);
    RUN_TEST(test_connect_until_full);
    RUN_TEST(test_keyboard_reaches_pipeline);
    RUN_TEST(test_many_keys_nkro);
    RUN_TEST(test_mouse_signed_fields);
    RUN_TEST(test_get_reports_kind_and_leds);
    RUN_TEST(test_cannot_drive_bluetooth_devices);
    RUN_TEST(test_too_many_keys_rejected);
    RUN_TEST(test_schedule_presses_then_releases);
    RUN_TEST(test_schedule_cancelled_by_disconnect);
    RUN_TEST(test_schedule_wakes_suspended_host);
    return UNITY_END();
}
