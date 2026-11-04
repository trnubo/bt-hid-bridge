#include <string.h>

#include "core/pairing.h"
#include "unity.h"

static pairing_t p;
static int inquiries, stops, connects;
static bool discoverable, inquiry_ok, connect_ok;
static uint8_t last_state, last_status;
static uint8_t last_addr[6];

static const uint8_t A[6] = {0xDC, 0x2C, 0x26, 0xA1, 0xB2, 0xC3};
static const uint8_t B[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
#define COD_KEYBOARD 0x002540u
#define COD_PHONE 0x5A020Cu

static bool io_inquiry(uint8_t s) {
    (void)s;
    inquiries++;
    return inquiry_ok;
}
static void io_stop(void) {
    stops++;
}
static void io_disc(bool on) {
    discoverable = on;
}
static bool io_connect(const uint8_t a[6]) {
    connects++;
    memcpy(last_addr, a, 6);
    return connect_ok;
}
static void io_state(const uint8_t a[6], dev_state_t st, uint8_t status) {
    memcpy(last_addr, a, 6);
    last_state = (uint8_t)st;
    last_status = status;
}

void setUp(void) {
    const pairing_io_t io = {io_inquiry, io_stop, io_disc, io_connect, io_state};
    pairing_init(&p, &io);
    inquiries = stops = connects = 0;
    discoverable = false;
    inquiry_ok = connect_ok = true;
    last_state = last_status = 0;
}

void tearDown(void) {
}

static void test_cod_filter(void) {
    TEST_ASSERT_TRUE(bt_cod_is_hid(COD_KEYBOARD));
    TEST_ASSERT_TRUE(bt_cod_is_hid(0x000580)); // mouse
    TEST_ASSERT_FALSE(bt_cod_is_hid(COD_PHONE));
    TEST_ASSERT_FALSE(bt_cod_is_hid(0x240404)); // headset
}

static void test_scan_lifecycle(void) {
    TEST_ASSERT_EQUAL(PROTO_ST_OK, pairing_scan_start(&p, 10));
    TEST_ASSERT_EQUAL(PAIRING_SCANNING, p.state);
    TEST_ASSERT_TRUE(discoverable);
    pairing_inquiry_complete(&p);
    TEST_ASSERT_EQUAL(PAIRING_IDLE, p.state);
    TEST_ASSERT_FALSE(discoverable);
    TEST_ASSERT_EQUAL_UINT8(DEV_STATE_SCAN_COMPLETE, last_state);
}

static void test_scan_bad_duration_and_failure(void) {
    TEST_ASSERT_EQUAL(PROTO_ST_BAD_VALUE, pairing_scan_start(&p, 0));
    TEST_ASSERT_EQUAL(PROTO_ST_BAD_VALUE, pairing_scan_start(&p, PAIRING_SCAN_MAX_S + 1));
    inquiry_ok = false;
    TEST_ASSERT_EQUAL(PROTO_ST_BUSY, pairing_scan_start(&p, 5));
    TEST_ASSERT_EQUAL(PAIRING_IDLE, p.state);
}

static void test_scan_stop(void) {
    pairing_scan_start(&p, 10);
    TEST_ASSERT_EQUAL(PROTO_ST_OK, pairing_scan_stop(&p));
    TEST_ASSERT_EQUAL_INT(1, stops);
    TEST_ASSERT_EQUAL(PAIRING_IDLE, p.state);
    TEST_ASSERT_EQUAL(PROTO_ST_OK, pairing_scan_stop(&p)); // idle: harmless
    TEST_ASSERT_EQUAL_INT(1, stops);
}

static void test_scan_results_filtered_and_deduped(void) {
    TEST_ASSERT_FALSE(pairing_scan_result(&p, A, COD_KEYBOARD, "K2")); // not scanning
    pairing_scan_start(&p, 10);
    TEST_ASSERT_FALSE(pairing_scan_result(&p, B, COD_PHONE, "Phone"));
    TEST_ASSERT_TRUE(pairing_scan_result(&p, A, COD_KEYBOARD, ""));
    TEST_ASSERT_FALSE(pairing_scan_result(&p, A, COD_KEYBOARD, ""));  // duplicate
    TEST_ASSERT_TRUE(pairing_scan_result(&p, A, COD_KEYBOARD, "K2")); // name arrived
    TEST_ASSERT_FALSE(pairing_scan_result(&p, A, COD_KEYBOARD, "K2"));
    TEST_ASSERT_EQUAL_STRING("K2", pairing_seen(&p, A)->name);
    pairing_scan_start(&p, 10); // new scan resets the list
    TEST_ASSERT_TRUE(pairing_scan_result(&p, A, COD_KEYBOARD, "K2"));
}

static void test_seen_list_bounded(void) {
    pairing_scan_start(&p, 10);
    uint8_t a[6] = {0};
    for (uint8_t i = 0; i < PAIRING_SEEN_MAX; i++) {
        a[5] = i;
        TEST_ASSERT_TRUE(pairing_scan_result(&p, a, COD_KEYBOARD, NULL));
    }
    a[5] = 200;
    TEST_ASSERT_FALSE(pairing_scan_result(&p, a, COD_KEYBOARD, NULL));
}

static void test_pair_success(void) {
    pairing_scan_start(&p, 10);
    TEST_ASSERT_EQUAL(PROTO_ST_OK, pairing_pair(&p, A, 1000));
    TEST_ASSERT_EQUAL_INT(1, stops); // scan stopped first
    TEST_ASSERT_EQUAL(PAIRING_CONNECTING, p.state);
    TEST_ASSERT_EQUAL_UINT8(DEV_STATE_PAIRING, last_state);
    TEST_ASSERT_TRUE(pairing_is_target(&p, A));
    TEST_ASSERT_FALSE(pairing_is_target(&p, B));
    TEST_ASSERT_EQUAL(PROTO_ST_BUSY, pairing_pair(&p, B, 1000));
    TEST_ASSERT_EQUAL(PROTO_ST_BUSY, pairing_scan_start(&p, 5));
    pairing_finished(&p, B, 0); // not the target: ignored
    TEST_ASSERT_EQUAL(PAIRING_CONNECTING, p.state);
    pairing_finished(&p, A, 0);
    TEST_ASSERT_EQUAL(PAIRING_IDLE, p.state);
    TEST_ASSERT_EQUAL_UINT8(DEV_STATE_PAIRED, last_state);
    TEST_ASSERT_FALSE(discoverable);
}

static void test_pair_failure_and_timeout(void) {
    pairing_pair(&p, A, 0);
    pairing_finished(&p, A, 0x05);
    TEST_ASSERT_EQUAL_UINT8(DEV_STATE_FAILED, last_state);
    TEST_ASSERT_EQUAL_UINT8(0x05, last_status);

    pairing_pair(&p, A, 1000);
    pairing_task(&p, 1000 + PAIRING_TIMEOUT_MS - 1);
    TEST_ASSERT_EQUAL(PAIRING_CONNECTING, p.state);
    pairing_task(&p, 1000 + PAIRING_TIMEOUT_MS);
    TEST_ASSERT_EQUAL(PAIRING_IDLE, p.state);
    TEST_ASSERT_EQUAL_UINT8(DEV_STATE_FAILED, last_state);
}

static void test_pair_rejects(void) {
    const uint8_t zero[6] = {0};
    TEST_ASSERT_EQUAL(PROTO_ST_BAD_VALUE, pairing_pair(&p, zero, 0));
    connect_ok = false;
    TEST_ASSERT_EQUAL(PROTO_ST_BUSY, pairing_pair(&p, A, 0));
    TEST_ASSERT_EQUAL(PAIRING_IDLE, p.state);
}

static void test_accept_incoming_policy(void) {
    TEST_ASSERT_TRUE(pairing_accept_incoming(&p, A, true));
    TEST_ASSERT_FALSE(pairing_accept_incoming(&p, A, false));
    pairing_pair(&p, A, 0);
    TEST_ASSERT_TRUE(pairing_accept_incoming(&p, A, false)); // device being paired
    TEST_ASSERT_FALSE(pairing_accept_incoming(&p, B, false));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_cod_filter);
    RUN_TEST(test_scan_lifecycle);
    RUN_TEST(test_scan_bad_duration_and_failure);
    RUN_TEST(test_scan_stop);
    RUN_TEST(test_scan_results_filtered_and_deduped);
    RUN_TEST(test_seen_list_bounded);
    RUN_TEST(test_pair_success);
    RUN_TEST(test_pair_failure_and_timeout);
    RUN_TEST(test_pair_rejects);
    RUN_TEST(test_accept_incoming_policy);
    return UNITY_END();
}
