#include "core/bt_conn.h"
#include "unity.h"

static bt_conns_t t;
static const uint8_t A[6] = {1, 2, 3, 4, 5, 6};
static const uint8_t B[6] = {6, 5, 4, 3, 2, 1};

void setUp(void) {
    bt_conns_init(&t);
}

void tearDown(void) {
}

static void test_open_lookup_close(void) {
    bt_conn_t *a = bt_conn_open(&t, false, 0x41, A, 2);
    bt_conn_t *b = bt_conn_open(&t, false, 0x42, B, 3);
    TEST_ASSERT_EQUAL_PTR(a, bt_conn_by_cid(&t, false, 0x41));
    TEST_ASSERT_EQUAL_PTR(b, bt_conn_by_slot(&t, 3));
    TEST_ASSERT_EQUAL_PTR(a, bt_conn_by_addr(&t, A));
    bt_conn_close(a);
    TEST_ASSERT_NULL(bt_conn_by_cid(&t, false, 0x41));
    TEST_ASSERT_NULL(bt_conn_by_addr(&t, A));
    TEST_ASSERT_NULL(bt_conn_by_slot(&t, 2));
}

static void test_classic_and_le_cids_dont_collide(void) {
    bt_conn_t *a = bt_conn_open(&t, false, 0x41, A, 0);
    bt_conn_t *b = bt_conn_open(&t, true, 0x41, B, 1);
    a->con_handle = 0x0B;
    b->con_handle = 0x40;
    TEST_ASSERT_EQUAL_PTR(a, bt_conn_by_cid(&t, false, 0x41));
    TEST_ASSERT_EQUAL_PTR(b, bt_conn_by_cid(&t, true, 0x41));
    TEST_ASSERT_EQUAL_PTR(b, bt_conn_by_handle(&t, 0x40));
    TEST_ASSERT_NULL(bt_conn_by_handle(&t, 0x41));
    bt_conn_close(b);
    TEST_ASSERT_NULL(bt_conn_by_cid(&t, true, 0x41));
    TEST_ASSERT_NULL(bt_conn_by_handle(&t, 0x40));
}

static void test_table_full(void) {
    for (uint8_t i = 0; i < BRIDGE_MAX_DEVICES; i++) {
        TEST_ASSERT_NOT_NULL(bt_conn_open(&t, false, (uint16_t)(0x40 + i), A, i));
    }
    TEST_ASSERT_NULL(bt_conn_open(&t, false, 0x99, B, 9));
}

static void test_led_delivery(void) {
    bt_conn_t *c = bt_conn_open(&t, false, 0x41, A, 0);
    uint8_t leds;
    TEST_ASSERT_FALSE(bt_conn_led_due(c, 0, &leds)); // nothing requested
    bt_conn_led_request(c, 0x02);
    TEST_ASSERT_TRUE(bt_conn_led_due(c, 0, &leds));
    TEST_ASSERT_EQUAL_HEX8(0x02, leds);
    bt_conn_led_sent(c, true, 0);
    TEST_ASSERT_FALSE(bt_conn_led_due(c, 1, &leds));
    bt_conn_led_request(c, 0x03); // changed while in flight: waits
    TEST_ASSERT_FALSE(bt_conn_led_due(c, 1, &leds));
    bt_conn_led_done(c);
    TEST_ASSERT_TRUE(bt_conn_led_due(c, 2, &leds));
    TEST_ASSERT_EQUAL_HEX8(0x03, leds);
}

static void test_led_retry_when_channel_busy(void) {
    bt_conn_t *c = bt_conn_open(&t, false, 0x41, A, 0);
    uint8_t leds;
    bt_conn_led_request(c, 0x01);
    TEST_ASSERT_TRUE(bt_conn_led_due(c, 100, &leds));
    bt_conn_led_sent(c, false, 100); // stack refused (e.g. SET_PROTOCOL pending)
    TEST_ASSERT_FALSE(bt_conn_led_due(c, 100 + BT_LED_RETRY_MS - 1, &leds));
    TEST_ASSERT_TRUE(bt_conn_led_due(c, 100 + BT_LED_RETRY_MS, &leds));
}

static void test_led_handshake_timeout(void) {
    bt_conn_t *c = bt_conn_open(&t, false, 0x41, A, 0);
    uint8_t leds;
    bt_conn_led_request(c, 0x01);
    bt_conn_led_sent(c, true, 1000);
    bt_conn_led_request(c, 0x02);
    TEST_ASSERT_FALSE(bt_conn_led_due(c, 1000 + BT_LED_HANDSHAKE_TIMEOUT_MS - 1, &leds));
    TEST_ASSERT_TRUE(bt_conn_led_due(c, 1000 + BT_LED_HANDSHAKE_TIMEOUT_MS, &leds));
    TEST_ASSERT_EQUAL_HEX8(0x02, leds);
}

static void test_led_format_auto_and_forced(void) {
    bt_conn_t *c = bt_conn_open(&t, false, 0x41, A, 0);
    TEST_ASSERT_EQUAL(BT_LED_INTR_NO_ID, bt_conn_led_format(c, 0));
    c->reports_have_id = true; // keyboard ignored SET_PROTOCOL(boot)
    TEST_ASSERT_EQUAL(BT_LED_INTR_ID1, bt_conn_led_format(c, 0));
    TEST_ASSERT_EQUAL(BT_LED_INTR_NO_ID, bt_conn_led_format(c, 1));
    TEST_ASSERT_EQUAL(BT_LED_INTR_ID1, bt_conn_led_format(c, 2));
    TEST_ASSERT_EQUAL(BT_LED_CTRL_NO_ID, bt_conn_led_format(c, 3));
    TEST_ASSERT_EQUAL(BT_LED_CTRL_ID1, bt_conn_led_format(c, 4));
    TEST_ASSERT_EQUAL(BT_LED_INTR_ID1, bt_conn_led_format(c, 9)); // out of range: auto
}

static void test_report_id_detection_repushes_leds(void) {
    bt_conn_t *c = bt_conn_open(&t, false, 0x41, A, 0);
    uint8_t leds;
    bt_conn_led_request(c, 0x02); // push on connect, format still unknown
    bt_conn_led_due(c, 0, &leds);
    bt_conn_led_sent(c, true, 0);
    bt_conn_led_done(c);
    TEST_ASSERT_FALSE(bt_conn_led_due(c, 1, &leds));
    bt_conn_note_report_id(c, 0x02);
    TEST_ASSERT_TRUE(c->reports_have_id);
    TEST_ASSERT_TRUE(bt_conn_led_due(c, 1, &leds)); // re-push, now with ID 1
    TEST_ASSERT_EQUAL(BT_LED_INTR_ID1, bt_conn_led_format(c, 0));
    bt_conn_led_sent(c, true, 1);
    bt_conn_led_done(c);
    bt_conn_note_report_id(c, 0x02); // only once
    TEST_ASSERT_FALSE(bt_conn_led_due(c, 2, &leds));
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_open_lookup_close);
    RUN_TEST(test_classic_and_le_cids_dont_collide);
    RUN_TEST(test_table_full);
    RUN_TEST(test_led_delivery);
    RUN_TEST(test_led_retry_when_channel_busy);
    RUN_TEST(test_led_handshake_timeout);
    RUN_TEST(test_led_format_auto_and_forced);
    RUN_TEST(test_report_id_detection_repushes_leds);
    return UNITY_END();
}
