#include "app/app_config.h"

#include <string.h>

#include "app/app.h"
#include "bt/bt.h"
#include "core/cmd.h"
#include "core/hid_reports.h"
#include "core/inject.h"
#include "core/log_stream.h"
#include "core/loop_stats.h"
#include "core/presence.h"
#include "core/proto_payload.h"
#include "pico/time.h"
#include "platform/reboot.h"
#include "platform/reset_reason.h"
#include "tusb.h"

#define REBOOT_DELAY_MS 50u    // after the last queued frame has gone out
#define REBOOT_TIMEOUT_MS 500u // reboot anyway if the host stops reading

static hub_t *s_hub;
static settings_t *s_settings;
static app_counters_t *s_counters;
static frame_queue_t s_fq;
static loop_stats_t s_loop;
static presence_t s_presence;

_Static_assert(BRIDGE_MAX_DEVICES >= 1 && BRIDGE_MAX_DEVICES <= PROTO_STATS_SLOTS_MAX,
               "GET_STATS reports up to 8 device slots");

// One request at a time: the host waits for each response.
static uint8_t s_inbox[PROTO_FRAME_SIZE];
static size_t s_inbox_len;
static bool s_inbox_full;

static struct {
    bool pending;
    bool bootsel;
    bool draining;
    absolute_time_t at;
    absolute_time_t timeout;
} s_reboot;

static void get_info(proto_info_t *info) {
    info->fw_major = BRIDGE_VERSION_MAJOR;
    info->fw_minor = BRIDGE_VERSION_MINOR;
    info->fw_patch = BRIDGE_VERSION_PATCH;
    info->build_flags = (BRIDGE_ENABLE_RESET_IFACE ? PROTO_BUILD_RESET_IFACE : 0u) |
                        (BRIDGE_ENABLE_INJECT ? PROTO_BUILD_INJECT : 0u)
#ifndef NDEBUG
                        | PROTO_BUILD_DEBUG
#endif
        ;
    info->git = BRIDGE_GIT_HASH;
    info->board = PICO_BOARD;
    bt_versions(info->btstack, info->cyw43, &info->ctrl_hci_revision, &info->ctrl_lmp_subversion);
}

static void get_status(proto_status_t *st) {
    const usb_state_t *usb = &s_hub->usb;
    st->flags = (uint8_t)((usb->mounted ? PROTO_STATUS_MOUNTED : 0u) |
                          (usb->suspended ? PROTO_STATUS_SUSPENDED : 0u) |
                          (usb->remote_wakeup_en ? PROTO_STATUS_WAKEUP_ENABLED : 0u) |
                          (log_stream_enabled() ? PROTO_STATUS_LOG_SUBSCRIBED : 0u));
    st->protocol_if0 = usb->protocol[HID_ITF_KEYBOARD];
    st->protocol_if1 = usb->protocol[HID_ITF_EXTENDED];
    st->leds = usb->leds;
    st->reset_reason = (uint8_t)reset_reason_get();
    st->uptime_s = to_ms_since_boot(get_absolute_time()) / 1000u;
    st->reports_in = s_hub->counters.reports_in;
    st->reports_out = s_hub->counters.reports_out;
    st->reports_dropped = s_hub->counters.reports_dropped;
    st->wakeups = s_hub->counters.wakeups;
    st->boot_protocol_sets = s_hub->counters.boot_protocol_sets;
    st->devices = (uint8_t)devices_count(&s_hub->devices);
    st->bt_state = (uint8_t)bt_state();
    st->pairing_state = bt_pairing_state();
    st->cfg_rx = s_counters->cfg_rx;
    st->cfg_tx = s_counters->cfg_tx;
    st->cfg_errors = s_counters->cfg_errors;
    st->events_dropped = s_fq.dropped;
    st->reset_chip_raw = reset_reason_raw();
    st->reset_wd_raw = reset_reason_watchdog_raw();
}

void app_loop_record(uint32_t loop_us) {
    loop_stats_record(&s_loop, loop_us);
}

static void get_stats(proto_stats_t *st, bool reset) {
    uint32_t now = app_now_ms();
    st->window_ms = loop_stats_window_ms(&s_loop, now);
    st->loops = s_loop.loops;
    st->loop_max_us = s_loop.max_us;
    st->reports_ignored = s_hub->counters.reports_ignored;
    st->kbq_max = s_hub->counters.kbq_max;
    st->busy_pct = loop_stats_busy_pct(&s_loop, now);
    st->slots = BRIDGE_MAX_DEVICES;
    st->rate_limited = s_hub->counters.rate_limited;
    for (uint8_t i = 0; i < BRIDGE_MAX_DEVICES; i++) {
        const device_t *d = devices_get(&s_hub->devices, i);
        st->slot[i].kind = d != NULL ? (uint8_t)d->kind : 0u;
        st->slot[i].reports = d != NULL ? d->reports : 0u;
    }
    if (reset) loop_stats_reset(&s_loop, now);
}

static void request_reboot(bool bootsel) {
    s_reboot.pending = true;
    s_reboot.bootsel = bootsel;
    s_reboot.draining = false;
    s_reboot.timeout = make_timeout_time_ms(REBOOT_TIMEOUT_MS);
    LOG_INFO("reboot%s requested", bootsel ? " to BOOTSEL" : "");
}

static void setting_changed(uint8_t id) {
    if (id == SETTING_LOG_LEVEL) {
        log_set_level((log_level_t)s_settings->log_level);
    }
    if ((id == SETTING_CLASSIC_SUPERVISION_MS || id == SETTING_BLE_SUPERVISION_MS) &&
        bt_state() != BT_STATE_OFF) {
        bt_apply_settings(s_settings);
    }
    app_save_settings();
    LOG_INFO("setting %u changed", id);
}

static cmd_env_t s_env;

static void factory_reset(void) {
    static const uint8_t all[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    LOG_WARN("factory reset: forgetting all devices, settings to defaults");
    if (s_env.bt != NULL) (void)s_env.bt->forget(all);
    settings_defaults(s_settings);
    app_save_settings();
}

// A host that starts reading the log missed the start-up lines.
static void set_log_subscribed(bool on) {
    log_stream_set_enabled(on);
    if (on && s_env.bt != NULL) bt_log_identity();
}

#if BRIDGE_ENABLE_INJECT
static inject_t s_inject;

static proto_st_t do_inject(const uint8_t *req, size_t len, uint8_t *resp, size_t *resp_len) {
    return inject_handle(&s_inject, s_hub, req, len, resp, resp_len, app_now_ms());
}
#endif

static const cmd_env_t k_env = {
    .get_info = get_info,
    .get_status = get_status,
    .get_stats = get_stats,
    .request_reboot = request_reboot,
    .factory_reset = factory_reset,
    .set_log_subscribed = set_log_subscribed,
    .setting_changed = setting_changed,
#if BRIDGE_ENABLE_INJECT
    .inject = do_inject,
#endif
    .settings = NULL, // set in app_config_init
};

void app_config_init(hub_t *hub, settings_t *settings, app_counters_t *counters, bool bt) {
    s_hub = hub;
#if BRIDGE_ENABLE_INJECT
    inject_init(&s_inject);
#endif
    s_settings = settings;
    s_counters = counters;
    fq_init(&s_fq);
    presence_init(&s_presence);
    loop_stats_reset(&s_loop, app_now_ms());
    s_env = k_env;
    s_env.settings = settings;
    s_env.bt = bt ? &bt_commands : NULL;
}

void app_config_rx(const uint8_t *buf, size_t len) {
    s_counters->cfg_rx++;
    if (s_inbox_full) {
        s_counters->cfg_errors++; // host didn't wait for the response
        return;
    }
    s_inbox_len = len < sizeof s_inbox ? len : sizeof s_inbox;
    memcpy(s_inbox, buf, s_inbox_len);
    s_inbox_full = true;
}

static void respond(const proto_frame_t *req) {
    proto_frame_t resp;
    if (!cmd_handle(&s_env, req, &resp) || !fq_push_response(&s_fq, &resp)) {
        s_counters->cfg_errors++;
    }
}

static const char *const k_presence_says[] = {
    [PROTO_CMD_PAIR] = "pair", [PROTO_CMD_FORGET] = "forget", [PROTO_CMD_REBOOT_BOOTSEL] = "bootloader",
    [PROTO_CMD_FACTORY_RESET] = "factory reset"};

// Commands that could let host software take over the bridge wait for a
// press of the button (core/presence.h, SECURITY.md SEC-36).
static bool hold_for_presence(const proto_frame_t *req) {
    if (!presence_needed(req)) return false;
    bool bt_cmd = req->cmd == PROTO_CMD_PAIR || req->cmd == PROTO_CMD_FORGET;
    if (bt_cmd && s_env.bt == NULL) return false; // UNSUPPORTED anyway
    if (!presence_hold(&s_presence, req, app_now_ms())) {
        proto_frame_t resp;
        proto_response_init(&resp, req, PROTO_ST_BUSY); // one at a time
        if (!fq_push_response(&s_fq, &resp)) s_counters->cfg_errors++;
        return true;
    }
    uint8_t ev[2];
    size_t n = presence_event_encode(req->cmd, (uint8_t)(PRESENCE_TIMEOUT_MS / 1000u), ev);
    app_config_emit(PROTO_EVT_PRESENCE_REQUIRED, ev, n);
    LOG_INFO("presence: press the button to confirm %s (%u s)", k_presence_says[req->cmd],
             (unsigned)(PRESENCE_TIMEOUT_MS / 1000u));
    return true;
}

static void handle_inbox(void) {
    if (!s_inbox_full) return;
    proto_frame_t req;
    if (proto_decode(s_inbox, s_inbox_len, &req) != PROTO_OK) {
        s_counters->cfg_errors++;
    } else if (!hold_for_presence(&req)) {
        respond(&req);
    }
    s_inbox_full = false;
}

static void presence_task(void) {
    proto_frame_t req;
    if (!presence_expired(&s_presence, app_now_ms(), &req)) return;
    LOG_INFO("presence: not confirmed, %s refused", k_presence_says[req.cmd]);
    proto_frame_t resp;
    proto_response_init(&resp, &req, PROTO_ST_DENIED);
    if (!fq_push_response(&s_fq, &resp)) s_counters->cfg_errors++;
}

bool app_config_presence_press(void) {
    proto_frame_t req;
    if (!presence_confirm(&s_presence, &req)) return false;
    LOG_INFO("presence: confirmed %s", k_presence_says[req.cmd]);
    respond(&req);
    return true;
}

bool app_config_presence_pending(void) {
    return s_presence.pending;
}

static void transmit(void) {
    const uint8_t *frame = fq_peek(&s_fq);
    if (frame == NULL || !tud_hid_n_ready(HID_ITF_CONFIG)) return;
    if (tud_hid_n_report(HID_ITF_CONFIG, 0, frame, PROTO_FRAME_SIZE)) {
        fq_pop(&s_fq);
        s_counters->cfg_tx++;
    }
}

static void reboot_task(void) {
    if (!s_reboot.pending) return;
    if (!s_reboot.draining && fq_count(&s_fq) == 0) {
        s_reboot.draining = true;
        s_reboot.at = make_timeout_time_ms(REBOOT_DELAY_MS);
    }
    if ((s_reboot.draining && time_reached(s_reboot.at)) || time_reached(s_reboot.timeout)) {
        platform_reboot(s_reboot.bootsel);
    }
}

void app_config_task(void) {
    handle_inbox();
    presence_task();
    transmit();
    reboot_task();
#if BRIDGE_ENABLE_INJECT
    inject_task(&s_inject, s_hub, app_now_ms());
#endif
}

void app_config_on_usb_reset(void) {
    fq_clear(&s_fq);
    presence_init(&s_presence); // nobody is waiting for that answer any more
    log_stream_set_enabled(false);
    s_inbox_full = false;
}

void app_config_emit(uint8_t event, const uint8_t *payload, size_t len) {
    (void)fq_push_event(&s_fq, event, payload, len);
}

void app_config_log(log_level_t level, const char *line, size_t len) {
    log_stream_push(&s_fq, level, line, len);
}
