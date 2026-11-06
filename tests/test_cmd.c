#include <string.h>

#include "core/cmd.h"
#include "test_vectors.h"
#include "unity.h"

static settings_t s_settings;
static int s_info_calls, s_status_calls, s_reboot_calls, s_changed_calls;
static bool s_reboot_bootsel, s_subscribed;
static uint8_t s_changed_id;

static void fake_info(proto_info_t *info) {
    s_info_calls++;
    info->fw_minor = 1;
    info->git = "abc";
    info->board = "pico2_w";
}

static void fake_status(proto_status_t *st) {
    s_status_calls++;
    st->uptime_s = 42;
}

static void fake_reboot(bool bootsel) {
    s_reboot_calls++;
    s_reboot_bootsel = bootsel;
}

static void fake_subscribe(bool on) {
    s_subscribed = on;
}

static void fake_changed(uint8_t id) {
    s_changed_calls++;
    s_changed_id = id;
}

static cmd_env_t s_env;

void setUp(void) {
    settings_defaults(&s_settings);
    s_info_calls = s_status_calls = s_reboot_calls = s_changed_calls = 0;
    s_reboot_bootsel = s_subscribed = false;
    s_changed_id = 0;
    s_env = (cmd_env_t){
        .get_info = fake_info,
        .get_status = fake_status,
        .request_reboot = fake_reboot,
        .set_log_subscribed = fake_subscribe,
        .setting_changed = fake_changed,
        .settings = &s_settings,
    };
}

void tearDown(void) {
}

static proto_frame_t request(uint8_t cmd, uint8_t seq, const uint8_t *payload, uint8_t len) {
    proto_frame_t f = {.type = PROTO_TYPE_REQUEST, .cmd = cmd, .seq = seq, .len = len};
    if (len > 0) memcpy(f.payload, payload, len);
    return f;
}

static proto_frame_t run(proto_frame_t req) {
    proto_frame_t resp;
    memset(&resp, 0xAA, sizeof resp);
    TEST_ASSERT_TRUE(cmd_handle(&s_env, &req, &resp));
    TEST_ASSERT_EQUAL_UINT8(PROTO_TYPE_RESPONSE, resp.type);
    TEST_ASSERT_EQUAL_UINT8(req.cmd, resp.cmd);
    TEST_ASSERT_EQUAL_UINT8(req.seq, resp.seq);
    return resp;
}

static void test_get_info(void) {
    proto_frame_t r = run(request(PROTO_CMD_GET_INFO, 5, NULL, 0));
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_OK, r.status);
    TEST_ASSERT_EQUAL_UINT8(PROTO_INFO_SIZE, r.len);
    TEST_ASSERT_EQUAL_UINT8(PROTO_VERSION, r.payload[0]);
    TEST_ASSERT_EQUAL_UINT8(1, r.payload[2]);
    TEST_ASSERT_EQUAL_INT(1, s_info_calls);
}

static void test_get_status(void) {
    proto_frame_t r = run(request(PROTO_CMD_GET_STATUS, 6, NULL, 0));
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_OK, r.status);
    TEST_ASSERT_EQUAL_UINT8(PROTO_STATUS_SIZE, r.len);
    TEST_ASSERT_EQUAL_UINT8(42, r.payload[6]);
    TEST_ASSERT_EQUAL_INT(1, s_status_calls);
}

static void test_payload_on_no_arg_command_rejected(void) {
    const uint8_t junk[] = {1};
    proto_frame_t r = run(request(PROTO_CMD_GET_INFO, 1, junk, 1));
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_BAD_LENGTH, r.status);
    TEST_ASSERT_EQUAL_UINT8(0, r.len);
    TEST_ASSERT_EQUAL_INT(0, s_info_calls);
    r = run(request(PROTO_CMD_REBOOT, 1, junk, 1));
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_BAD_LENGTH, r.status);
    TEST_ASSERT_EQUAL_INT(0, s_reboot_calls);
}

static void test_log_subscribe(void) {
    const uint8_t on[] = {1}, off[] = {0}, bad[] = {2};
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_OK, run(request(PROTO_CMD_LOG_SUBSCRIBE, 1, on, 1)).status);
    TEST_ASSERT_TRUE(s_subscribed);
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_OK, run(request(PROTO_CMD_LOG_SUBSCRIBE, 2, off, 1)).status);
    TEST_ASSERT_FALSE(s_subscribed);
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_BAD_VALUE,
                            run(request(PROTO_CMD_LOG_SUBSCRIBE, 3, bad, 1)).status);
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_BAD_LENGTH,
                            run(request(PROTO_CMD_LOG_SUBSCRIBE, 4, NULL, 0)).status);
}

static void test_reboot_and_bootsel(void) {
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_OK, run(request(PROTO_CMD_REBOOT, 1, NULL, 0)).status);
    TEST_ASSERT_EQUAL_INT(1, s_reboot_calls);
    TEST_ASSERT_FALSE(s_reboot_bootsel);
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_OK,
                            run(request(PROTO_CMD_REBOOT_BOOTSEL, 2, NULL, 0)).status);
    TEST_ASSERT_EQUAL_INT(2, s_reboot_calls);
    TEST_ASSERT_TRUE(s_reboot_bootsel);
}

static int s_factory_calls;
static void fake_factory(void) {
    s_factory_calls++;
}

static void test_factory_reset(void) {
    s_factory_calls = 0;
    // Not provided: UNSUPPORTED, nothing happens.
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_UNSUPPORTED,
                            run(request(PROTO_CMD_FACTORY_RESET, 1, NULL, 0)).status);
    TEST_ASSERT_EQUAL_INT(0, s_reboot_calls);
    s_env.factory_reset = fake_factory;
    const uint8_t junk[1] = {0};
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_BAD_LENGTH,
                            run(request(PROTO_CMD_FACTORY_RESET, 2, junk, 1)).status);
    TEST_ASSERT_EQUAL_INT(0, s_factory_calls);
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_OK, run(request(PROTO_CMD_FACTORY_RESET, 3, NULL, 0)).status);
    TEST_ASSERT_EQUAL_INT(1, s_factory_calls);
    TEST_ASSERT_EQUAL_INT(1, s_reboot_calls); // a plain restart afterwards
    TEST_ASSERT_FALSE(s_reboot_bootsel);
}

static void test_get_settings(void) {
    proto_frame_t r = run(request(PROTO_CMD_GET_SETTINGS, 1, NULL, 0));
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_OK, r.status);
    TEST_ASSERT_EQUAL_size_t(tv_settings[0].len, r.len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(tv_settings[0].payload, r.payload, r.len);
}

static void test_set_setting_vectors(void) {
    for (size_t i = 0; i < TV_SET_SETTINGS_COUNT; i++) {
        const tv_set_setting_t *v = &tv_set_settings[i];
        setUp();
        proto_frame_t r = run(request(PROTO_CMD_SET_SETTING, (uint8_t)i, v->request,
                                      (uint8_t)v->request_len));
        TEST_ASSERT_EQUAL_UINT8_MESSAGE(v->status, r.status, v->name);
        TEST_ASSERT_EQUAL_size_t_MESSAGE(v->echo_len, r.len, v->name);
        if (v->echo_len > 0) {
            TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(v->echo, r.payload, v->echo_len, v->name);
            TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_changed_calls, v->name);
            TEST_ASSERT_EQUAL_UINT8_MESSAGE(v->request[0], s_changed_id, v->name);
        } else {
            TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_changed_calls, v->name);
        }
    }
}

static void test_failed_set_leaves_value(void) {
    const uint8_t bad[] = {SETTING_CLASSIC_SUPERVISION_MS, 2, 0x01, 0x00};
    run(request(PROTO_CMD_SET_SETTING, 1, bad, sizeof bad));
    TEST_ASSERT_EQUAL_UINT16(2000, s_settings.classic_supervision_ms);
}

static void test_unknown_command(void) {
    proto_frame_t r = run(request(0x7F, 9, NULL, 0));
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_UNKNOWN_CMD, r.status);
    TEST_ASSERT_EQUAL_UINT8(0, r.len);
}

static proto_st_t fake_inject(const uint8_t *req, size_t len, uint8_t *resp, size_t *resp_len) {
    TEST_ASSERT_EQUAL_size_t(2, len);
    TEST_ASSERT_EQUAL_UINT8(6, req[0]);
    resp[0] = 0xAB;
    *resp_len = 1;
    return PROTO_ST_OK;
}

static void test_inject_unsupported_without_hook(void) {
    const uint8_t p[] = {6, 0};
    proto_frame_t r = run(request(PROTO_CMD_INJECT, 1, p, sizeof p));
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_UNSUPPORTED, r.status);
    TEST_ASSERT_EQUAL_UINT8(0, r.len);
}

static void test_inject_passes_through(void) {
    const uint8_t p[] = {6, 0};
    s_env.inject = fake_inject;
    proto_frame_t r = run(request(PROTO_CMD_INJECT, 1, p, sizeof p));
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_OK, r.status);
    TEST_ASSERT_EQUAL_UINT8(1, r.len);
    TEST_ASSERT_EQUAL_HEX8(0xAB, r.payload[0]);
}

static uint8_t bt_last_cmd;
static uint8_t bt_last_arg[6];
static uint8_t bt_last_atype;
static uint8_t bt_last_flags;
static proto_st_t bt_scan(uint8_t d) {
    bt_last_cmd = PROTO_CMD_SCAN_START;
    bt_last_arg[0] = d;
    return PROTO_ST_OK;
}
static proto_st_t bt_stop(void) {
    bt_last_cmd = PROTO_CMD_SCAN_STOP;
    return PROTO_ST_OK;
}
static proto_st_t bt_pair(const uint8_t a[6], uint8_t atype, uint8_t flags) {
    bt_last_cmd = PROTO_CMD_PAIR;
    memcpy(bt_last_arg, a, 6);
    bt_last_atype = atype;
    bt_last_flags = flags;
    return PROTO_ST_BUSY;
}
static proto_st_t bt_forget(const uint8_t a[6]) {
    bt_last_cmd = PROTO_CMD_FORGET;
    memcpy(bt_last_arg, a, 6);
    return PROTO_ST_OK;
}
static proto_st_t bt_list(uint8_t index, uint8_t *out, size_t *len) {
    bt_last_cmd = PROTO_CMD_LIST_DEVICES;
    out[0] = 5;
    out[1] = index;
    *len = 2;
    return PROTO_ST_OK;
}
static const cmd_bt_t k_bt = {bt_scan, bt_stop, bt_pair, bt_forget, bt_list};

static void test_bt_unsupported_without_hooks(void) {
    const uint8_t d[] = {10};
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_UNSUPPORTED, run(request(PROTO_CMD_SCAN_START, 1, d, 1)).status);
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_UNSUPPORTED, run(request(PROTO_CMD_LIST_DEVICES, 1, d, 1)).status);
}

static void test_bt_dispatch_and_lengths(void) {
    s_env.bt = &k_bt;
    const uint8_t addr[6] = {1, 2, 3, 4, 5, 6}, d[] = {10};
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_OK, run(request(PROTO_CMD_SCAN_START, 1, d, 1)).status);
    TEST_ASSERT_EQUAL_UINT8(10, bt_last_arg[0]);
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_OK, run(request(PROTO_CMD_SCAN_STOP, 2, NULL, 0)).status);
    TEST_ASSERT_EQUAL_UINT8(PROTO_CMD_SCAN_STOP, bt_last_cmd);
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_BUSY, run(request(PROTO_CMD_PAIR, 3, addr, 6)).status);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(addr, bt_last_arg, 6);
    TEST_ASSERT_EQUAL_HEX8(0xFF, bt_last_atype); // as seen in the scan
    const uint8_t addr_le[7] = {1, 2, 3, 4, 5, 6, 2};
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_BUSY, run(request(PROTO_CMD_PAIR, 3, addr_le, 7)).status);
    TEST_ASSERT_EQUAL_HEX8(2, bt_last_atype);
    TEST_ASSERT_EQUAL_HEX8(0, bt_last_flags);
    const uint8_t legacy[8] = {1, 2, 3, 4, 5, 6, 0, PROTO_PAIR_ALLOW_LEGACY};
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_BUSY, run(request(PROTO_CMD_PAIR, 3, legacy, 8)).status);
    TEST_ASSERT_EQUAL_HEX8(PROTO_PAIR_ALLOW_LEGACY, bt_last_flags);
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_OK, run(request(PROTO_CMD_FORGET, 4, addr, 6)).status);
    proto_frame_t r = run(request(PROTO_CMD_LIST_DEVICES, 5, d, 1));
    TEST_ASSERT_EQUAL_UINT8(2, r.len);
    TEST_ASSERT_EQUAL_UINT8(10, r.payload[1]);
    bt_last_cmd = 0;
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_BAD_LENGTH, run(request(PROTO_CMD_SCAN_START, 6, NULL, 0)).status);
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_BAD_LENGTH, run(request(PROTO_CMD_SCAN_STOP, 6, d, 1)).status);
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_BAD_LENGTH, run(request(PROTO_CMD_PAIR, 7, addr, 5)).status);
    const uint8_t nine[9] = {0};
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_BAD_LENGTH, run(request(PROTO_CMD_PAIR, 7, nine, 9)).status);
    const uint8_t bad_flags[8] = {1, 2, 3, 4, 5, 6, 0, 0x02};
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_BAD_VALUE, run(request(PROTO_CMD_PAIR, 7, bad_flags, 8)).status);
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_BAD_LENGTH, run(request(PROTO_CMD_FORGET, 8, addr, 5)).status);
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_BAD_LENGTH, run(request(PROTO_CMD_LIST_DEVICES, 9, NULL, 0)).status);
    TEST_ASSERT_EQUAL_UINT8(0, bt_last_cmd);
}

static bool s_stats_reset;
static void fake_stats(proto_stats_t *st, bool reset) {
    s_stats_reset = reset;
    st->window_ms = 1000;
    st->loops = 50000;
    st->loop_max_us = 900;
    st->reports_ignored = 3;
    st->kbq_max = 2;
    st->slots = 2;
    st->slot[0].kind = 2;
    st->slot[0].reports = 7;
    st->rate_limited = 5;
}

static void test_get_stats(void) {
    const uint8_t reset = PROTO_STATS_FLAG_RESET, bad = 0x02;
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_UNSUPPORTED, run(request(PROTO_CMD_GET_STATS, 1, NULL, 0)).status);
    s_env.get_stats = fake_stats;
    proto_frame_t r = run(request(PROTO_CMD_GET_STATS, 2, NULL, 0));
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_OK, r.status);
    TEST_ASSERT_FALSE(s_stats_reset);
    TEST_ASSERT_EQUAL_UINT8(PROTO_STATS_HEADER + 2 * PROTO_STATS_SLOT_SIZE, r.len);
    TEST_ASSERT_EQUAL_UINT8(2, r.payload[16]);  // kbq_max
    TEST_ASSERT_EQUAL_UINT8(0, r.payload[17]);  // busy_pct
    TEST_ASSERT_EQUAL_UINT8(2, r.payload[18]);  // slots
    TEST_ASSERT_EQUAL_UINT8(5, r.payload[19]);  // rate_limited (u32)
    TEST_ASSERT_EQUAL_UINT8(2, r.payload[23]);  // slot 0 kind
    TEST_ASSERT_EQUAL_UINT8(7, r.payload[24]);
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_OK, run(request(PROTO_CMD_GET_STATS, 3, &reset, 1)).status);
    TEST_ASSERT_TRUE(s_stats_reset);
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_BAD_VALUE, run(request(PROTO_CMD_GET_STATS, 4, &bad, 1)).status);
    const uint8_t two[2] = {0};
    TEST_ASSERT_EQUAL_UINT8(PROTO_ST_BAD_LENGTH, run(request(PROTO_CMD_GET_STATS, 5, two, 2)).status);
}

static void test_non_request_ignored(void) {
    proto_frame_t req = request(PROTO_CMD_GET_INFO, 1, NULL, 0);
    proto_frame_t resp;
    req.type = PROTO_TYPE_RESPONSE;
    TEST_ASSERT_FALSE(cmd_handle(&s_env, &req, &resp));
    req.type = PROTO_TYPE_EVENT;
    TEST_ASSERT_FALSE(cmd_handle(&s_env, &req, &resp));
    TEST_ASSERT_EQUAL_INT(0, s_info_calls);
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_get_info);
    RUN_TEST(test_get_status);
    RUN_TEST(test_get_stats);
    RUN_TEST(test_payload_on_no_arg_command_rejected);
    RUN_TEST(test_log_subscribe);
    RUN_TEST(test_reboot_and_bootsel);
    RUN_TEST(test_factory_reset);
    RUN_TEST(test_get_settings);
    RUN_TEST(test_set_setting_vectors);
    RUN_TEST(test_failed_set_leaves_value);
    RUN_TEST(test_unknown_command);
    RUN_TEST(test_inject_unsupported_without_hook);
    RUN_TEST(test_inject_passes_through);
    RUN_TEST(test_bt_unsupported_without_hooks);
    RUN_TEST(test_bt_dispatch_and_lengths);
    RUN_TEST(test_non_request_ignored);
    return UNITY_END();
}
