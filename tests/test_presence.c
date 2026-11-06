// Presence confirmation (core/presence.h): which requests wait for the
// button, holding one at a time, confirm and timeout.
#include <string.h>

#include "core/presence.h"
#include "unity.h"

static presence_t pr;

void setUp(void) {
    presence_init(&pr);
}

void tearDown(void) {
}

static proto_frame_t req(uint8_t cmd, uint8_t seq, uint8_t len) {
    proto_frame_t f;
    memset(&f, 0, sizeof f);
    f.type = PROTO_TYPE_REQUEST;
    f.cmd = cmd;
    f.seq = seq;
    f.len = len;
    return f;
}

static void test_which_commands(void) {
    proto_frame_t r = req(PROTO_CMD_PAIR, 1, 6);
    TEST_ASSERT_TRUE(presence_needed(&r));
    r.len = 8;
    TEST_ASSERT_TRUE(presence_needed(&r));
    r.len = 9; // malformed: answered BAD_LENGTH at once, not held
    TEST_ASSERT_FALSE(presence_needed(&r));
    r = req(PROTO_CMD_FORGET, 1, 6);
    TEST_ASSERT_TRUE(presence_needed(&r));
    r = req(PROTO_CMD_REBOOT_BOOTSEL, 1, 0);
    TEST_ASSERT_TRUE(presence_needed(&r));
    r = req(PROTO_CMD_FACTORY_RESET, 1, 0);
    TEST_ASSERT_TRUE(presence_needed(&r));
    r = req(PROTO_CMD_FACTORY_RESET, 1, 1); // malformed
    TEST_ASSERT_FALSE(presence_needed(&r));
    r = req(PROTO_CMD_REBOOT, 1, 0); // a normal restart is harmless
    TEST_ASSERT_FALSE(presence_needed(&r));
    r = req(PROTO_CMD_SET_SETTING, 1, 3);
    TEST_ASSERT_FALSE(presence_needed(&r));
    r = req(PROTO_CMD_SCAN_START, 1, 1);
    TEST_ASSERT_FALSE(presence_needed(&r));
    r = req(PROTO_CMD_LIST_DEVICES, 1, 1);
    TEST_ASSERT_FALSE(presence_needed(&r));
    r = req(PROTO_CMD_PAIR, 1, 6);
    r.type = PROTO_TYPE_RESPONSE;
    TEST_ASSERT_FALSE(presence_needed(&r));
}

static void test_confirm_runs_the_held_request(void) {
    proto_frame_t r = req(PROTO_CMD_FORGET, 7, 6), out;
    TEST_ASSERT_FALSE(presence_confirm(&pr, &out)); // a press with nothing waiting
    TEST_ASSERT_TRUE(presence_hold(&pr, &r, 1000));
    TEST_ASSERT_TRUE(pr.pending);
    proto_frame_t other = req(PROTO_CMD_PAIR, 8, 6);
    TEST_ASSERT_FALSE(presence_hold(&pr, &other, 2000)); // one at a time
    TEST_ASSERT_TRUE(presence_confirm(&pr, &out));
    TEST_ASSERT_EQUAL_UINT8(PROTO_CMD_FORGET, out.cmd);
    TEST_ASSERT_EQUAL_UINT8(7, out.seq);
    TEST_ASSERT_FALSE(pr.pending);
    TEST_ASSERT_FALSE(presence_confirm(&pr, &out)); // only once
    TEST_ASSERT_FALSE(presence_expired(&pr, 100000, &out));
}

static void test_timeout_denies(void) {
    proto_frame_t r = req(PROTO_CMD_REBOOT_BOOTSEL, 3, 0), out;
    TEST_ASSERT_TRUE(presence_hold(&pr, &r, 0xFFFFF000u)); // across the 32-bit wrap
    TEST_ASSERT_FALSE(presence_expired(&pr, 0xFFFFF000u + PRESENCE_TIMEOUT_MS - 1u, &out));
    TEST_ASSERT_TRUE(presence_expired(&pr, 0xFFFFF000u + PRESENCE_TIMEOUT_MS, &out));
    TEST_ASSERT_EQUAL_UINT8(3, out.seq);
    TEST_ASSERT_FALSE(presence_confirm(&pr, &out)); // too late: the press does nothing
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_which_commands);
    RUN_TEST(test_confirm_runs_the_held_request);
    RUN_TEST(test_timeout_denies);
    return UNITY_END();
}
