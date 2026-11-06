// Classic HID report protocol (M6): the SDP report descriptor is parsed in
// core/ and input decoded with it; boot protocol when it has nothing usable.
// LED output reports framed as the descriptor says. Translation only.
#include <stdio.h>
#include <string.h>

#include "bt/bt_internal.h"
#include "btstack.h"
#include "core/bt_report.h"
#include "core/hid_dev.h"
#include "core/log.h"
#include "core/magic_mouse.h"
#include "core/proto_bt.h"

// BTstack keeps a pointer to an outgoing report until the channel can send.
#define LED_REPORT_MAX 8u
static uint8_t s_led_tx[BRIDGE_MAX_DEVICES][LED_REPORT_MAX];

#define BATTERY_GET_DELAY_MS 500u
#define BATTERY_GET_GIVE_UP_MS 3000u // control channel busy that long: skip it

// GET_REPORT(input) of the battery report, once, unless a level came by itself.
void classic_battery_task(bt_conn_t *c, uint32_t now_ms) {
    if (c->battery_get_ms == 0u || (int32_t)(now_ms - c->battery_get_ms) < 0) return;
    uint8_t id = 0;
    if (c->hid.battery.level != BATTERY_UNKNOWN || !hid_layout_battery_report(&c->hid.layout, &id) ||
        now_ms - c->battery_get_ms > BATTERY_GET_GIVE_UP_MS) {
        c->battery_get_ms = 0;
        return;
    }
    uint16_t rid = c->hid.layout.uses_ids ? id : HID_REPORT_ID_UNDEFINED;
    if (hid_host_send_get_report(c->cid, HID_REPORT_TYPE_INPUT, rid) == ERROR_CODE_SUCCESS) {
        c->battery_get_ms = 0;
        LOG_DEBUG("hid: slot %u GET_REPORT battery (id 0x%02x)", c->slot, id);
    }
}

// GET_REPORT response: [report ID if the descriptor uses IDs][body].
void classic_on_get_report(const uint8_t *packet) {
    bt_conn_t *c = bt_conn_by_cid(&bt_ctx.conns, false, hid_subevent_get_report_response_get_hid_cid(packet));
    if (c == NULL || !c->report_mode) return;
    uint8_t hs = hid_subevent_get_report_response_get_handshake_status(packet);
    uint16_t len = hid_subevent_get_report_response_get_report_len(packet);
    const uint8_t *r = hid_subevent_get_report_response_get_report(packet);
    size_t head = c->hid.layout.uses_ids ? 1u : 0u;
    if (hs != HID_HANDSHAKE_PARAM_TYPE_SUCCESSFUL || len < head) {
        LOG_INFO("hid: slot %u battery GET_REPORT refused (handshake 0x%02x)", c->slot, hs);
        return;
    }
    (void)hid_dev_report(&c->hid, bt_ctx.hub, c->slot, 0, head ? r[0] : 0u, r + head, len - head,
                         bt_now_ms());
    bt_emit_battery(c);
}

#define MM_ENABLE_DELAY_MS 200u  // after the descriptor (BTstack may still be busy)
#define MM_RETRY_MS 500u         // Linux retries a refused enable once, 500 ms later
#define MM_TRIES 2u
#define MM_BUSY_GIVE_UP_MS 3000u
#define MM_RESENDS 3u // enables sent again after the mouse accepted one but ignored it

static void mm_schedule(bt_conn_t *c, uint32_t delay_ms) {
    c->mm_enable_ms = bt_now_ms() + delay_ms;
    if (c->mm_enable_ms == 0u) c->mm_enable_ms = 1u;
    c->mm_give_up_ms = c->mm_enable_ms + MM_BUSY_GIVE_UP_MS;
}

// Magic Mouse 2: switch it to multitouch mode (its touch records give
// scrolling). Until then, and if it refuses, it points and clicks as before.
static void mm_start(bt_conn_t *c) {
    if (!mm_detect(&c->hid.layout)) return;
    const settings_t *s = bt_ctx.settings;
    if (s->magic_mouse_scroll == 0u && s->magic_mouse_middle == 0u) {
        LOG_INFO("hid: slot %u Magic Mouse 2: scrolling and middle click off", c->slot);
        c->mm_state = PROTO_MM_OFF;
        return;
    }
    c->mm_state = PROTO_MM_ENABLING;
    c->hid.mm.active = true;
    mm_schedule(c, MM_ENABLE_DELAY_MS);
}

// Accepted, but the mouse kept sending plain reports: enable again.
static void mm_check_ignored(bt_conn_t *c) {
    if (c->mm_state != PROTO_MM_ON || !mm_enable_ignored(&c->hid.mm)) return;
    if (c->mm_resends >= MM_RESENDS) {
        if (c->mm_resends == MM_RESENDS) { // once
            c->mm_resends++;
            LOG_WARN("hid: slot %u Magic Mouse ignored multitouch %u times: point and click only",
                     c->slot, MM_RESENDS + 1u);
        }
        return;
    }
    c->mm_resends++;
    LOG_WARN("hid: slot %u Magic Mouse accepted multitouch but stayed plain; enabling again (%u)",
             c->slot, c->mm_resends);
    mm_enable_accepted(&c->hid.mm);
    c->mm_tries = 0;
    c->mm_state = PROTO_MM_ENABLING;
    mm_schedule(c, 0);
}

void classic_mm_task(bt_conn_t *c, uint32_t now_ms) {
    mm_check_ignored(c);
    if (c->mm_enable_ms == 0u || (int32_t)(now_ms - c->mm_enable_ms) < 0) return;
    if ((int32_t)(now_ms - c->mm_give_up_ms) > 0) {
        c->mm_enable_ms = 0;
        c->hid.mm.active = false;
        c->mm_state = PROTO_MM_NOT_SENT;
        LOG_WARN("hid: slot %u multitouch enable not sent (channel busy)", c->slot);
        return;
    }
    uint8_t st = hid_host_send_set_report(c->cid, HID_REPORT_TYPE_FEATURE, MM_ENABLE_REPORT_ID,
                                          k_mm_enable, MM_ENABLE_LEN);
    if (st != ERROR_CODE_SUCCESS) return; // busy: next pass
    c->mm_enable_ms = 0;
    c->mm_awaiting = true;
    c->mm_tries++;
    LOG_DEBUG("hid: slot %u SET_REPORT(feature 0x%02x) multitouch", c->slot, MM_ENABLE_REPORT_ID);
}

void classic_on_mm_enable(bt_conn_t *c, uint8_t handshake) {
    c->mm_awaiting = false;
    if (handshake == HID_HANDSHAKE_PARAM_TYPE_SUCCESSFUL) {
        c->mm_state = PROTO_MM_ON;
        mm_enable_accepted(&c->hid.mm);
        LOG_INFO("hid: slot %u Magic Mouse 2 multitouch on (scroll %u, middle %u)", c->slot,
                 bt_ctx.settings->magic_mouse_scroll, bt_ctx.settings->magic_mouse_middle);
    } else if (c->mm_tries < MM_TRIES) {
        LOG_INFO("hid: slot %u multitouch refused (0x%02x), retrying", c->slot, handshake);
        mm_schedule(c, MM_RETRY_MS);
    } else {
        c->hid.mm.active = false;
        c->mm_state = PROTO_MM_REFUSED;
        LOG_INFO("hid: slot %u multitouch refused (0x%02x): point and click only", c->slot, handshake);
    }
}

void classic_request_boot(bt_conn_t *c) {
    uint8_t st = hid_host_send_set_protocol_mode(c->cid, HID_PROTOCOL_MODE_BOOT);
    // Busy (e.g. BTstack's own SET_PROTOCOL(report) after an incoming
    // connection's SDP query): retried when that handshake arrives.
    c->want_boot = st != ERROR_CODE_SUCCESS;
    LOG_DEBUG("hid: slot %u SET_PROTOCOL(boot) -> 0x%02x", c->slot, st);
}

// Once per connection: the descriptor decides how every report is read, so
// it's what a report-parsing problem needs (decode with hid-decode).
static void log_descriptor(const bt_conn_t *c, const uint8_t *d, uint16_t len) {
    LOG_INFO("hid: slot %u descriptor, %u bytes", c->slot, len);
    for (uint16_t off = 0; off < len; off += 16u) {
        char hex[3 * 16 + 1] = {0};
        for (uint16_t i = 0; i < 16u && off + i < len; i++) {
            snprintf(hex + 3 * i, 4, "%02x ", d[off + i]);
        }
        LOG_INFO("hid: slot %u descriptor %03u: %s", c->slot, off, hex);
    }
}

// Logs what a layout provides, e.g. "keyboard consumer mouse fn leds".
void bt_log_layout(const char *who, uint8_t slot, const hid_layout_t *l, unsigned status) {
    LOG_INFO("%s: slot %u report protocol:%s%s%s%s%s (%u fields%s, parse %u)", who, slot,
             (l->caps & HID_CAP_KEYBOARD) ? " keyboard" : "",
             (l->caps & HID_CAP_CONSUMER) ? " consumer" : "",
             (l->caps & HID_CAP_MOUSE) ? " mouse" : "", (l->caps & HID_CAP_APPLE_FN) ? " fn" : "",
             (l->caps & HID_CAP_LEDS) ? " leds" : "", l->n_fields,
             l->fields_lost ? ", some lost" : "", status);
}

void classic_on_descriptor(const uint8_t *packet) {
    bt_conn_t *c = bt_conn_by_cid(&bt_ctx.conns, false,
                                  hid_subevent_descriptor_available_get_hid_cid(packet));
    if (c == NULL) return;
    c->awaiting_descriptor = false;
    if (!bt_ctx.settings->report_protocol) return;
    uint8_t status = hid_subevent_descriptor_available_get_status(packet);
    const uint8_t *d = hid_descriptor_storage_get_descriptor_data(c->cid);
    uint16_t len = hid_descriptor_storage_get_descriptor_len(c->cid);
    if (status != ERROR_CODE_SUCCESS || d == NULL || len == 0u) {
        LOG_INFO("hid: slot %u no report descriptor (0x%02x): boot protocol", c->slot, status);
        classic_request_boot(c);
        return;
    }
    log_descriptor(c, d, len);
    hid_desc_status_t st = hid_desc_parse(&c->hid.layout, 0, d, len);
    if (!hid_layout_usable(&c->hid.layout)) {
        LOG_INFO("hid: slot %u descriptor (%u bytes, parse %u) has no keys or mouse: boot protocol",
                 c->slot, len, st);
        classic_request_boot(c);
        return;
    }
    c->report_mode = true;
    bt_log_layout("hid", c->slot, &c->hid.layout, st);
    mm_start(c);
    // Devices send their battery report when it changes, or right at connect
    // (Apple: before the descriptor is known, so it was dropped). Ask for it
    // once things settle (BTstack may still be sending SET_PROTOCOL).
    if (c->hid.layout.caps & HID_CAP_BATTERY) c->battery_get_ms = bt_now_ms() + BATTERY_GET_DELAY_MS;
    // The connect-time LED push may have gone out in boot framing.
    bt_conn_led_request(c, bt_ctx.hub->usb.leds);
}

// Report protocol: [0xA1][id if the descriptor uses IDs][body].
void classic_layout_report(bt_conn_t *c, const uint8_t *r, uint16_t len) {
    size_t head = c->hid.layout.uses_ids ? 2u : 1u;
    if (len < head || r[0] != BT_HIDP_DATA_INPUT) {
        hub_report_ignored(bt_ctx.hub);
        return;
    }
    uint8_t id = c->hid.layout.uses_ids ? r[1] : 0u;
    hid_dev_result_t res =
        hid_dev_report(&c->hid, bt_ctx.hub, c->slot, 0, id, r + head, len - head, bt_now_ms());
    if (res == HID_DEV_INPUT) bt_note_first_report(c);
    bt_emit_battery(c);
}

void classic_on_set_protocol_response(const uint8_t *packet) {
    bt_conn_t *c = bt_conn_by_cid(&bt_ctx.conns, false,
                                  hid_subevent_set_protocol_response_get_hid_cid(packet));
    LOG_INFO("hid: slot %d SET_PROTOCOL handshake 0x%02x, protocol %u", c ? c->slot : -1,
             hid_subevent_set_protocol_response_get_handshake_status(packet),
             hid_subevent_set_protocol_response_get_protocol_mode(packet));
    if (c != NULL && c->want_boot) classic_request_boot(c);
}

// Report protocol: the LED output report the descriptor describes, on the
// interrupt channel. A device without one (a mouse) gets nothing.
void classic_send_layout_leds(bt_conn_t *c, uint8_t leds, uint32_t now_ms) {
    uint8_t *buf = s_led_tx[c - bt_ctx.conns.conn];
    size_t n = hid_dev_led_report(&c->hid, leds, buf, LED_REPORT_MAX);
    if (n == 0u) {
        bt_conn_led_sent(c, true, now_ms);
        bt_conn_led_done(c);
        return;
    }
    const hid_layout_t *l = &c->hid.layout;
    uint16_t id = l->uses_ids ? l->led_report_id : HID_REPORT_ID_UNDEFINED;
    uint8_t st = hid_host_send_report(c->cid, id, buf, (uint8_t)n);
    bt_conn_led_sent(c, st == ERROR_CODE_SUCCESS, now_ms);
    if (st == ERROR_CODE_SUCCESS) bt_conn_led_done(c);
    LOG_DEBUG("hid: slot %u leds 0x%02x -> report id %u (%u bytes) %s", c->slot, leds, l->led_report_id,
              (unsigned)n, st == ERROR_CODE_SUCCESS ? "sent" : "busy, retry");
}
