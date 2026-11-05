#include <string.h>

#include "core/pairing.h"
#include "unity.h"

static pairing_t p;
static int inquiries, stops, connects, cancels;
static uint8_t last_atype;
static bool discoverable, inquiry_ok, connect_ok;
static uint8_t last_state, last_status;
static uint8_t last_addr[6];
static int just_works_calls;
static bool just_works;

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
static bool io_connect(const uint8_t a[6], uint8_t atype) {
    connects++;
    memcpy(last_addr, a, 6);
    last_atype = atype;
    return connect_ok;
}
static void io_cancel(const uint8_t a[6], uint8_t atype) {
    (void)a;
    (void)atype;
    cancels++;
}
static void io_state(const uint8_t a[6], dev_state_t st, uint8_t status) {
    memcpy(last_addr, a, 6);
    last_state = (uint8_t)st;
    last_status = status;
}

static void io_just_works(bool on) {
    just_works = on;
    just_works_calls++;
}

void setUp(void) {
    const pairing_io_t io = {io_inquiry, io_stop,  io_disc,      io_connect,
                             io_cancel,  io_state, io_just_works};
    pairing_init(&p, &io);
    inquiries = stops = connects = cancels = 0;
    last_atype = 0xEE;
    discoverable = false;
    inquiry_ok = connect_ok = true;
    last_state = last_status = 0;
    just_works = false;
    just_works_calls = 0;
}

void tearDown(void) {
}

static void test_cod_filter(void) {
    TEST_ASSERT_TRUE(bt_cod_is_hid(COD_KEYBOARD));
    TEST_ASSERT_TRUE(bt_cod_is_hid(0x000580)); // mouse
    TEST_ASSERT_FALSE(bt_cod_is_hid(COD_PHONE));
    TEST_ASSERT_FALSE(bt_cod_is_hid(0x240404)); // headset
    TEST_ASSERT_TRUE(bt_cod_is_pointer_only(0x002580));  // mouse
    TEST_ASSERT_FALSE(bt_cod_is_pointer_only(COD_KEYBOARD));
    TEST_ASSERT_FALSE(bt_cod_is_pointer_only(0x0005C0)); // keyboard + pointer combo
    TEST_ASSERT_FALSE(bt_cod_is_pointer_only(0));        // unknown
}

static void test_scan_lifecycle(void) {
    TEST_ASSERT_EQUAL(PROTO_ST_OK, pairing_scan_start(&p, 10, 500));
    TEST_ASSERT_EQUAL(PAIRING_SCANNING, p.state);
    TEST_ASSERT_TRUE(discoverable);
    pairing_task(&p, 500 + 10000 - 1);
    TEST_ASSERT_EQUAL(PAIRING_SCANNING, p.state);
    pairing_task(&p, 500 + 10000); // deadline: Classic inquiry and LE scan stopped
    TEST_ASSERT_EQUAL_INT(1, stops);
    TEST_ASSERT_EQUAL(PAIRING_IDLE, p.state);
    TEST_ASSERT_FALSE(discoverable);
    TEST_ASSERT_EQUAL_UINT8(DEV_STATE_SCAN_COMPLETE, last_state);
}

static void test_scan_bad_duration_and_failure(void) {
    TEST_ASSERT_EQUAL(PROTO_ST_BAD_VALUE, pairing_scan_start(&p, 0, 0));
    TEST_ASSERT_EQUAL(PROTO_ST_BAD_VALUE, pairing_scan_start(&p, PAIRING_SCAN_MAX_S + 1, 0));
    inquiry_ok = false;
    TEST_ASSERT_EQUAL(PROTO_ST_BUSY, pairing_scan_start(&p, 5, 0));
    TEST_ASSERT_EQUAL(PAIRING_IDLE, p.state);
}

static void test_scan_stop(void) {
    pairing_scan_start(&p, 10, 0);
    TEST_ASSERT_EQUAL(PROTO_ST_OK, pairing_scan_stop(&p));
    TEST_ASSERT_EQUAL_INT(1, stops);
    TEST_ASSERT_EQUAL(PAIRING_IDLE, p.state);
    TEST_ASSERT_EQUAL(PROTO_ST_OK, pairing_scan_stop(&p)); // idle: harmless
    TEST_ASSERT_EQUAL_INT(1, stops);
}

static void test_scan_results_filtered_and_deduped(void) {
    TEST_ASSERT_FALSE(pairing_scan_result(&p, A, COD_KEYBOARD, "K2")); // not scanning
    pairing_scan_start(&p, 10, 0);
    TEST_ASSERT_FALSE(pairing_scan_result(&p, B, COD_PHONE, "Phone"));
    TEST_ASSERT_TRUE(pairing_scan_result(&p, A, COD_KEYBOARD, ""));
    TEST_ASSERT_FALSE(pairing_scan_result(&p, A, COD_KEYBOARD, ""));  // duplicate
    TEST_ASSERT_TRUE(pairing_scan_result(&p, A, COD_KEYBOARD, "K2")); // name arrived
    TEST_ASSERT_FALSE(pairing_scan_result(&p, A, COD_KEYBOARD, "K2"));
    TEST_ASSERT_EQUAL_STRING("K2", pairing_seen(&p, A)->name);
    pairing_scan_start(&p, 10, 0); // new scan resets the list
    TEST_ASSERT_TRUE(pairing_scan_result(&p, A, COD_KEYBOARD, "K2"));
}

static void test_seen_list_bounded(void) {
    pairing_scan_start(&p, 10, 0);
    uint8_t a[6] = {0};
    for (uint8_t i = 0; i < PAIRING_SEEN_MAX; i++) {
        a[5] = i;
        TEST_ASSERT_TRUE(pairing_scan_result(&p, a, COD_KEYBOARD, NULL));
    }
    a[5] = 200;
    TEST_ASSERT_FALSE(pairing_scan_result(&p, a, COD_KEYBOARD, NULL));
}

static void test_pair_success(void) {
    pairing_scan_start(&p, 10, 0);
    TEST_ASSERT_EQUAL(PROTO_ST_OK, pairing_pair(&p, A, PAIRING_ATYPE_AUTO, false, 1000));
    TEST_ASSERT_EQUAL_INT(1, stops); // scan stopped first
    TEST_ASSERT_EQUAL(PAIRING_CONNECTING, p.state);
    TEST_ASSERT_EQUAL_UINT8(DEV_STATE_PAIRING, last_state);
    TEST_ASSERT_TRUE(pairing_is_target(&p, A));
    TEST_ASSERT_FALSE(pairing_is_target(&p, B));
    TEST_ASSERT_EQUAL(PROTO_ST_BUSY, pairing_pair(&p, B, PAIRING_ATYPE_AUTO, false, 1000));
    TEST_ASSERT_EQUAL(PROTO_ST_BUSY, pairing_scan_start(&p, 5, 0));
    pairing_finished(&p, B, 0); // not the target: ignored
    TEST_ASSERT_EQUAL(PAIRING_CONNECTING, p.state);
    pairing_finished(&p, A, 0);
    TEST_ASSERT_EQUAL(PAIRING_IDLE, p.state);
    TEST_ASSERT_EQUAL_UINT8(DEV_STATE_PAIRED, last_state);
    TEST_ASSERT_FALSE(discoverable);
}

static void test_pair_failure_and_timeout(void) {
    pairing_pair(&p, A, PAIRING_ATYPE_AUTO, false, 0);
    pairing_finished(&p, A, 0x05);
    TEST_ASSERT_EQUAL_UINT8(DEV_STATE_FAILED, last_state);
    TEST_ASSERT_EQUAL_UINT8(0x05, last_status);

    pairing_pair(&p, A, PAIRING_ATYPE_AUTO, false, 1000);
    pairing_task(&p, 1000 + PAIRING_TIMEOUT_MS - 1);
    TEST_ASSERT_EQUAL(PAIRING_CONNECTING, p.state);
    TEST_ASSERT_EQUAL_INT(0, cancels);
    pairing_task(&p, 1000 + PAIRING_TIMEOUT_MS);
    TEST_ASSERT_EQUAL_INT(1, cancels); // outgoing connection aborted
    TEST_ASSERT_EQUAL(PAIRING_IDLE, p.state);
    TEST_ASSERT_EQUAL_UINT8(DEV_STATE_FAILED, last_state);
}

static void test_pair_rejects(void) {
    const uint8_t zero[6] = {0};
    TEST_ASSERT_EQUAL(PROTO_ST_BAD_VALUE, pairing_pair(&p, zero, PAIRING_ATYPE_AUTO, false, 0));
    connect_ok = false;
    TEST_ASSERT_EQUAL(PROTO_ST_BUSY, pairing_pair(&p, A, PAIRING_ATYPE_AUTO, false, 0));
    TEST_ASSERT_EQUAL(PAIRING_IDLE, p.state);
}

static bt_adv_t adv(bool hid, uint16_t appearance, const char *name) {
    bt_adv_t a;
    memset(&a, 0, sizeof a);
    a.has_hid_uuid = hid;
    a.has_appearance = appearance != 0;
    a.appearance = appearance;
    if (name != NULL) {
        strcpy(a.name, name);
        a.has_name = name[0] != '\0';
    }
    return a;
}

static void test_le_scan_results(void) {
    bt_adv_t kb = adv(true, BT_APPEARANCE_KEYBOARD, NULL);
    bt_adv_t rsp = adv(false, 0, "MX Keys"); // scan response: name only
    bt_adv_t watch = adv(false, 0x00C0, "Watch");
    TEST_ASSERT_FALSE(pairing_scan_result_le(&p, B, BT_ATYPE_LE_RANDOM, &kb)); // not scanning
    pairing_scan_start(&p, 10, 0);
    TEST_ASSERT_FALSE(pairing_scan_result_le(&p, A, BT_ATYPE_LE_RANDOM, &watch));
    TEST_ASSERT_FALSE(pairing_scan_result_le(&p, B, BT_ATYPE_LE_RANDOM, &rsp)); // unknown, no UUID
    TEST_ASSERT_FALSE(pairing_scan_result_le(&p, B, BT_ATYPE_CLASSIC, &kb));   // not an LE type
    TEST_ASSERT_TRUE(pairing_scan_result_le(&p, B, BT_ATYPE_LE_RANDOM, &kb));
    TEST_ASSERT_FALSE(pairing_scan_result_le(&p, B, BT_ATYPE_LE_RANDOM, &kb)); // repeat
    TEST_ASSERT_TRUE(pairing_scan_result_le(&p, B, BT_ATYPE_LE_RANDOM, &rsp)); // name arrived
    TEST_ASSERT_FALSE(pairing_scan_result_le(&p, B, BT_ATYPE_LE_RANDOM, &kb));
    const pairing_seen_t *s = pairing_seen(&p, B);
    TEST_ASSERT_EQUAL_UINT8(BT_ATYPE_LE_RANDOM, s->atype);
    TEST_ASSERT_EQUAL_HEX32(BT_APPEARANCE_KEYBOARD, s->cod); // kept when the response has none
    TEST_ASSERT_EQUAL_STRING("MX Keys", s->name);
}

static void test_pair_address_type(void) {
    bt_adv_t kb = adv(true, BT_APPEARANCE_KEYBOARD, "K");
    pairing_scan_start(&p, 10, 0);
    pairing_scan_result_le(&p, B, BT_ATYPE_LE_PUBLIC, &kb);
    TEST_ASSERT_EQUAL(PROTO_ST_OK, pairing_pair(&p, B, PAIRING_ATYPE_AUTO, false, 0));
    TEST_ASSERT_EQUAL_UINT8(BT_ATYPE_LE_PUBLIC, last_atype); // from the scan
    TEST_ASSERT_EQUAL_UINT8(BT_ATYPE_LE_PUBLIC, p.target_atype);
    pairing_finished(&p, B, 0);
    TEST_ASSERT_EQUAL(PROTO_ST_OK, pairing_pair(&p, A, PAIRING_ATYPE_AUTO, false, 0));
    TEST_ASSERT_EQUAL_UINT8(BT_ATYPE_CLASSIC, last_atype); // not seen: Classic
    pairing_finished(&p, A, 0);
    TEST_ASSERT_EQUAL(PROTO_ST_OK, pairing_pair(&p, A, BT_ATYPE_LE_RANDOM, false, 0)); // explicit
    TEST_ASSERT_EQUAL_UINT8(BT_ATYPE_LE_RANDOM, last_atype);
    pairing_finished(&p, A, 0);
    TEST_ASSERT_EQUAL(PROTO_ST_BAD_VALUE, pairing_pair(&p, A, BT_ATYPE_COUNT, false, 0));
}

static void test_accept_incoming_policy(void) {
    TEST_ASSERT_TRUE(pairing_accept_incoming(&p, A, true));
    TEST_ASSERT_FALSE(pairing_accept_incoming(&p, A, false));
    pairing_pair(&p, A, PAIRING_ATYPE_AUTO, false, 0);
    TEST_ASSERT_TRUE(pairing_accept_incoming(&p, A, false)); // device being paired
    TEST_ASSERT_FALSE(pairing_accept_incoming(&p, B, false));
}

// SECURITY.md SEC-11: new keys only for the target of an open window, so a
// device spoofing a bonded address can't pair afresh.
static void test_may_pair_only_the_target(void) {
    TEST_ASSERT_FALSE(pairing_may_pair(&p, A)); // no window
    pairing_scan_start(&p, 10, 0);
    TEST_ASSERT_FALSE(pairing_may_pair(&p, A)); // scanning isn't pairing
    pairing_pair(&p, A, PAIRING_ATYPE_AUTO, false, 0);
    TEST_ASSERT_TRUE(pairing_may_pair(&p, A));
    TEST_ASSERT_FALSE(pairing_may_pair(&p, B)); // pairing race: another device
    pairing_finished(&p, A, 0);
    TEST_ASSERT_FALSE(pairing_may_pair(&p, A)); // window closed on success
    pairing_pair(&p, A, PAIRING_ATYPE_AUTO, false, 0);
    pairing_task(&p, PAIRING_TIMEOUT_MS + 1u);
    TEST_ASSERT_FALSE(pairing_may_pair(&p, A)); // and on timeout
}

static void test_legacy_pin_only_when_allowed(void) {
    pairing_pair(&p, A, PAIRING_ATYPE_AUTO, false, 0);
    TEST_ASSERT_FALSE(pairing_may_use_legacy_pin(&p, A));
    pairing_finished(&p, A, 5);
    pairing_pair(&p, A, PAIRING_ATYPE_AUTO, true, 0);
    TEST_ASSERT_TRUE(pairing_may_use_legacy_pin(&p, A));
    TEST_ASSERT_FALSE(pairing_may_use_legacy_pin(&p, B));
    pairing_finished(&p, A, 0);
    TEST_ASSERT_FALSE(pairing_may_use_legacy_pin(&p, A));
    pairing_pair(&p, A, PAIRING_ATYPE_AUTO, false, 0); // the opt-in doesn't carry over
    TEST_ASSERT_FALSE(pairing_may_use_legacy_pin(&p, A));
}

static void test_pin_digits(void) {
    char pin[PAIRING_PIN_DIGITS + 1u];
    pairing_pin_from_random(42, pin);
    TEST_ASSERT_EQUAL_STRING("000042", pin);
    pairing_pin_from_random(0xFFFFFFFFu, pin); // 4294967295 % 1000000
    TEST_ASSERT_EQUAL_STRING("967295", pin);
    pairing_pin_from_random(123456789u, pin);
    TEST_ASSERT_EQUAL_STRING("456789", pin);
}

// --- button pairing (auto mode) -------------------------------------------------

static void test_auto_pairs_first_device_found(void) {
    TEST_ASSERT_EQUAL(PROTO_ST_OK, pairing_auto_start(&p, 0));
    TEST_ASSERT_TRUE(just_works);
    TEST_ASSERT_EQUAL(PAIRING_SCANNING, p.state);
    pairing_task(&p, 1000);
    TEST_ASSERT_EQUAL(0, connects); // nothing seen yet
    TEST_ASSERT_TRUE(pairing_scan_result(&p, A, COD_KEYBOARD, "K"));
    TEST_ASSERT_TRUE(pairing_scan_result(&p, B, COD_KEYBOARD, "K2"));
    pairing_task(&p, 1100);
    TEST_ASSERT_EQUAL(1, connects);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(A, last_addr, 6);
    TEST_ASSERT_EQUAL(PAIRING_CONNECTING, p.state);
    TEST_ASSERT_TRUE(just_works); // until the pairing ends
    pairing_finished(&p, A, 0);
    TEST_ASSERT_FALSE(just_works);
    TEST_ASSERT_EQUAL(PAIRING_IDLE, p.state);
    TEST_ASSERT_EQUAL(DEV_STATE_PAIRED, last_state);
}

// A bonded BLE mouse advertising to reconnect (no discoverable flag) is not
// picked; a BLE keyboard in pairing mode is.
static void test_auto_skips_le_not_discoverable(void) {
    pairing_auto_start(&p, 0);
    bt_adv_t reconnecting = {.has_hid_uuid = true, .has_flags = true, .flags = 0x04};
    TEST_ASSERT_TRUE(pairing_scan_result_le(&p, A, BT_ATYPE_LE_RANDOM, &reconnecting));
    pairing_task(&p, 100);
    TEST_ASSERT_EQUAL(0, connects);
    bt_adv_t pairing_mode = {.has_hid_uuid = true, .has_flags = true, .flags = 0x05};
    TEST_ASSERT_TRUE(pairing_scan_result_le(&p, B, BT_ATYPE_LE_PUBLIC, &pairing_mode));
    pairing_task(&p, 200);
    TEST_ASSERT_EQUAL(1, connects);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(B, last_addr, 6);
    TEST_ASSERT_EQUAL(BT_ATYPE_LE_PUBLIC, last_atype);
}

static void test_auto_nothing_found(void) {
    pairing_auto_start(&p, 0);
    pairing_task(&p, PAIRING_AUTO_SCAN_S * 1000u);
    TEST_ASSERT_EQUAL(PAIRING_IDLE, p.state);
    TEST_ASSERT_EQUAL(DEV_STATE_SCAN_COMPLETE, last_state);
    TEST_ASSERT_FALSE(just_works);
    TEST_ASSERT_EQUAL(0, connects);
}

// A manual scan or PAIR during a button scan goes back to normal pairing.
static void test_manual_overrides_auto(void) {
    pairing_auto_start(&p, 0);
    TEST_ASSERT_EQUAL(PROTO_ST_OK, pairing_scan_start(&p, 10, 10));
    TEST_ASSERT_FALSE(just_works);
    TEST_ASSERT_FALSE(p.auto_pair);
    pairing_scan_result(&p, A, COD_KEYBOARD, "K");
    pairing_task(&p, 20);
    TEST_ASSERT_EQUAL(0, connects); // manual scans never pair by themselves
    pairing_auto_start(&p, 30);
    TEST_ASSERT_EQUAL(PROTO_ST_OK, pairing_pair(&p, B, BT_ATYPE_CLASSIC, false, 40));
    TEST_ASSERT_FALSE(just_works);
}

static void test_auto_busy_while_pairing(void) {
    pairing_pair(&p, A, BT_ATYPE_CLASSIC, false, 0);
    TEST_ASSERT_EQUAL(PROTO_ST_BUSY, pairing_auto_start(&p, 10));
    TEST_ASSERT_FALSE(just_works);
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
    RUN_TEST(test_le_scan_results);
    RUN_TEST(test_pair_address_type);
    RUN_TEST(test_accept_incoming_policy);
    RUN_TEST(test_may_pair_only_the_target);
    RUN_TEST(test_legacy_pin_only_when_allowed);
    RUN_TEST(test_pin_digits);
    RUN_TEST(test_auto_pairs_first_device_found);
    RUN_TEST(test_auto_skips_le_not_discoverable);
    RUN_TEST(test_auto_nothing_found);
    RUN_TEST(test_manual_overrides_auto);
    RUN_TEST(test_auto_busy_while_pairing);
    return UNITY_END();
}
