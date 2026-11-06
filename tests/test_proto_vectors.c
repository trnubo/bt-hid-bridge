// Codec checks against protocol/test_vectors.json (shared with bridgectl).
#include <string.h>

#include "core/presence.h"
#include "core/proto.h"
#include "core/proto_bt.h"
#include "core/proto_payload.h"
#include "core/settings.h"
#include "test_vectors.h"
#include "unity.h"

void setUp(void) {
}

void tearDown(void) {
}

static void test_protocol_version_matches(void) {
    TEST_ASSERT_EQUAL_UINT(PROTO_VERSION, TV_PROTOCOL_VERSION);
}

static void test_frames_decode(void) {
    for (size_t i = 0; i < TV_FRAMES_COUNT; i++) {
        const tv_frame_t *v = &tv_frames[i];
        proto_frame_t f;
        TEST_ASSERT_EQUAL_MESSAGE(PROTO_OK, proto_decode(v->bytes, v->bytes_len, &f), v->name);
        TEST_ASSERT_EQUAL_UINT8_MESSAGE(v->type, f.type, v->name);
        TEST_ASSERT_EQUAL_UINT8_MESSAGE(v->cmd, f.cmd, v->name);
        TEST_ASSERT_EQUAL_UINT8_MESSAGE(v->seq, f.seq, v->name);
        TEST_ASSERT_EQUAL_UINT8_MESSAGE(v->status, f.status, v->name);
        TEST_ASSERT_EQUAL_size_t_MESSAGE(v->payload_len, f.len, v->name);
        if (v->payload_len > 0) {
            TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(v->payload, f.payload, v->payload_len, v->name);
        }
    }
}

static void test_frames_encode(void) {
    for (size_t i = 0; i < TV_FRAMES_COUNT; i++) {
        const tv_frame_t *v = &tv_frames[i];
        proto_frame_t f = {.type = v->type, .cmd = v->cmd, .seq = v->seq,
                           .status = v->status, .len = (uint8_t)v->payload_len};
        memcpy(f.payload, v->payload, v->payload_len);
        uint8_t out[PROTO_FRAME_SIZE];
        proto_encode(&f, out);
        TEST_ASSERT_EQUAL_size_t(PROTO_FRAME_SIZE, v->bytes_len);
        TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(v->bytes, out, PROTO_FRAME_SIZE, v->name);
    }
}

static proto_err_t expected_err(const char *name) {
    if (strcmp(name, "short") == 0) return PROTO_ERR_SHORT;
    if (strcmp(name, "type") == 0) return PROTO_ERR_TYPE;
    return PROTO_ERR_LEN;
}

static void test_decode_errors(void) {
    for (size_t i = 0; i < TV_DECODE_ERRORS_COUNT; i++) {
        const tv_decode_error_t *v = &tv_decode_errors[i];
        proto_frame_t f;
        TEST_ASSERT_EQUAL_MESSAGE(expected_err(v->error), proto_decode(v->bytes, v->len, &f),
                                  v->name);
    }
}

static void test_info(void) {
    for (size_t i = 0; i < TV_INFOS_COUNT; i++) {
        const tv_info_t *v = &tv_infos[i];
        proto_info_t info = {.fw_major = v->fw[0], .fw_minor = v->fw[1], .fw_patch = v->fw[2],
                             .build_flags = v->build_flags, .git = v->git, .board = v->board,
                             .ctrl_hci_revision = v->ctrl_hci_revision,
                             .ctrl_lmp_subversion = v->ctrl_lmp_subversion};
        memcpy(info.btstack, v->btstack, 3);
        memcpy(info.cyw43, v->cyw43, 3);
        uint8_t out[PROTO_PAYLOAD_MAX];
        TEST_ASSERT_EQUAL_size_t_MESSAGE(v->len, proto_info_encode(&info, out), v->name);
        TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(v->payload, out, v->len, v->name);
    }
}

static void test_status(void) {
    for (size_t i = 0; i < TV_STATUSES_COUNT; i++) {
        const tv_status_t *v = &tv_statuses[i];
        proto_status_t st = {
            .flags = v->flags,
            .protocol_if0 = v->protocol_if0,
            .protocol_if1 = v->protocol_if1,
            .leds = v->leds,
            .reset_reason = v->reset_reason,
            .uptime_s = v->words[0],
            .reports_in = v->words[1],
            .reports_out = v->words[2],
            .reports_dropped = v->words[3],
            .cfg_rx = v->words[4],
            .cfg_tx = v->words[5],
            .cfg_errors = v->words[6],
            .events_dropped = v->words[7],
            .reset_chip_raw = v->words[8],
            .reset_wd_raw = v->words[9],
            .wakeups = v->words[10],
            .boot_protocol_sets = v->words[11],
            .devices = v->devices,
            .bt_state = v->bt_state,
            .pairing_state = v->pairing_state,
        };
        uint8_t out[PROTO_PAYLOAD_MAX];
        TEST_ASSERT_EQUAL_size_t_MESSAGE(v->len, proto_status_encode(&st, out), v->name);
        TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(v->payload, out, v->len, v->name);
    }
}

static void test_battery_event(void) {
    for (size_t i = 0; i < TV_BATTERIES_COUNT; i++) {
        const tv_battery_t *v = &tv_batteries[i];
        uint8_t out[PROTO_PAYLOAD_MAX];
        TEST_ASSERT_EQUAL_size_t_MESSAGE(v->len, proto_battery_encode(v->addr, v->level, v->charging, out),
                                         v->name);
        TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(v->payload, out, v->len, v->name);
    }
}

static void test_presence_event(void) {
    for (size_t i = 0; i < TV_PRESENCES_COUNT; i++) {
        const tv_presence_t *v = &tv_presences[i];
        uint8_t out[2];
        TEST_ASSERT_EQUAL_size_t_MESSAGE(v->len, presence_event_encode(v->cmd, v->timeout_s, out), v->name);
        TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(v->payload, out, v->len, v->name);
    }
}

static void test_settings_encode(void) {
    for (size_t i = 0; i < TV_SETTINGS_COUNT; i++) {
        const tv_settings_t *v = &tv_settings[i];
        settings_t s = {v->force_6kro,       v->classic_supervision_ms, v->ble_supervision_ms,
                        v->log_level,        v->classic_led_mode,       v->classic_reconnect,
                        v->report_protocol,  v->apple_fn_mode,          v->magic_mouse_scroll,
                        v->magic_mouse_middle};
        uint8_t out[PROTO_PAYLOAD_MAX];
        TEST_ASSERT_EQUAL_size_t_MESSAGE(v->len, settings_encode_all(&s, out, sizeof out),
                                         v->name);
        TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(v->payload, out, v->len, v->name);
    }
}

static void test_settings_defaults_match_vector(void) {
    settings_t s;
    settings_defaults(&s);
    const tv_settings_t *v = &tv_settings[0]; // "defaults"
    TEST_ASSERT_EQUAL_STRING("defaults", v->name);
    uint8_t out[PROTO_PAYLOAD_MAX];
    TEST_ASSERT_EQUAL_size_t(v->len, settings_encode_all(&s, out, sizeof out));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(v->payload, out, v->len);
}

static void test_log(void) {
    for (size_t i = 0; i < TV_LOGS_COUNT; i++) {
        const tv_log_t *v = &tv_logs[i];
        uint8_t out[PROTO_PAYLOAD_MAX];
        size_t n = proto_log_encode(v->level, v->more, v->text, strlen(v->text), out);
        TEST_ASSERT_EQUAL_size_t_MESSAGE(v->len, n, v->name);
        TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(v->payload, out, v->len, v->name);
    }
}

static void test_stats(void) {
    for (size_t i = 0; i < TV_STATS_COUNT; i++) {
        const tv_stats_t *v = &tv_stats[i];
        proto_stats_t st = {
            .window_ms = v->window_ms,
            .loops = v->loops,
            .loop_max_us = v->loop_max_us,
            .reports_ignored = v->reports_ignored,
            .kbq_max = v->kbq_max,
            .busy_pct = v->busy_pct,
            .slots = v->slots,
            .rate_limited = v->rate_limited,
        };
        for (size_t k = 0; k < v->slots; k++) {
            st.slot[k].kind = v->kinds[k];
            st.slot[k].reports = v->reports[k];
        }
        uint8_t out[PROTO_PAYLOAD_MAX];
        TEST_ASSERT_EQUAL_size_t_MESSAGE(v->len, proto_stats_encode(&st, out), v->name);
        TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(v->payload, out, v->len, v->name);
    }
}

static void test_bt_events(void) {
    uint8_t out[PROTO_PAYLOAD_MAX];
    for (size_t i = 0; i < TV_SCAN_RESULTS_COUNT; i++) {
        const tv_scan_result_t *v = &tv_scan_results[i];
        TEST_ASSERT_EQUAL_size_t_MESSAGE(
            v->len, proto_scan_result_encode(v->addr, v->atype, v->cod, v->rssi, v->text, out), v->name);
        TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(v->payload, out, v->len, v->name);
    }
    for (size_t i = 0; i < TV_PASSKEYS_COUNT; i++) {
        const tv_passkey_t *v = &tv_passkeys[i];
        TEST_ASSERT_EQUAL_size_t(v->len, proto_passkey_encode(v->addr, v->passkey, out));
        TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(v->payload, out, v->len, v->name);
    }
    for (size_t i = 0; i < TV_PINS_COUNT; i++) {
        const tv_pin_t *v = &tv_pins[i];
        TEST_ASSERT_EQUAL_size_t(v->len, proto_pin_encode(v->addr, v->pin, out));
        TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(v->payload, out, v->len, v->name);
    }
    for (size_t i = 0; i < TV_DEVICE_STATES_COUNT; i++) {
        const tv_device_state_t *v = &tv_device_states[i];
        TEST_ASSERT_EQUAL_size_t(v->len, proto_device_state_encode(v->addr, v->state, v->status,
                                                                   v->slot, out));
        TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(v->payload, out, v->len, v->name);
    }
    for (size_t i = 0; i < TV_DEVICE_ENTRIES_COUNT; i++) {
        const tv_device_entry_t *v = &tv_device_entries[i];
        bond_t b = {.cod = v->cod, .atype = v->atype};
        memcpy(b.addr, v->addr, 6);
        strncpy(b.name, v->text, BOND_NAME_MAX);
        proto_device_info_t info = {.flags = v->flags, .slot = v->slot, .battery = v->battery,
                                    .battery_age_s = v->battery_age, .security = v->security,
                                    .key_size = v->key_size, .mm = v->mm};
        TEST_ASSERT_EQUAL_size_t_MESSAGE(
            v->len, proto_device_entry_encode(v->total, v->index, &b, &info, out), v->name);
        TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(v->payload, out, v->len, v->name);
    }
}

int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_protocol_version_matches);
    RUN_TEST(test_frames_decode);
    RUN_TEST(test_frames_encode);
    RUN_TEST(test_decode_errors);
    RUN_TEST(test_info);
    RUN_TEST(test_status);
    RUN_TEST(test_settings_encode);
    RUN_TEST(test_settings_defaults_match_vector);
    RUN_TEST(test_log);
    RUN_TEST(test_bt_events);
    RUN_TEST(test_stats);
    RUN_TEST(test_battery_event);
    RUN_TEST(test_presence_event);
    return UNITY_END();
}
