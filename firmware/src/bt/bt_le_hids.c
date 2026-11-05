// BLE HID service client: BTstack's HIDS client delivers reports, in report
// mode with the device's report map (M6), boot protocol when the map has
// nothing usable; LED output reports go back the same way. Translation only;
// parsing lives in core/.
#include <stdio.h>
#include <string.h>

#include "bt/bt_le_internal.h"
#include "btstack.h"
#include "core/bt_report.h"
#include "core/hid_dev.h"
#include "core/log.h"

static uint8_t s_hid_descriptors[1024]; // report maps, shared by all HIDS clients
#define LED_REPORT_MAX 8u
static uint8_t s_led_tx[BRIDGE_MAX_DEVICES][LED_REPORT_MAX]; // BTstack keeps the pointer
static hid_layout_t s_layout; // report map being checked before a slot is taken

// --- HID service client -----------------------------------------------------------

// Parses every HID service's report map into s_layout.
static bool report_map_usable(uint16_t cid, uint8_t services) {
    hid_layout_init(&s_layout);
    for (uint8_t i = 0; i < services; i++) {
        const uint8_t *d = hids_client_descriptor_storage_get_descriptor_data(cid, i);
        uint16_t len = hids_client_descriptor_storage_get_descriptor_len(cid, i);
        if (d == NULL || len == 0u) continue;
        hid_desc_status_t st = hid_desc_parse(&s_layout, i, d, len);
        LOG_INFO("le: report map %u: %u bytes, parse %u", i, len, st);
        for (uint16_t off = 0; off < len; off += 16u) {
            char hex[3 * 16 + 1] = {0};
            for (uint16_t k = 0; k < 16u && off + k < len; k++) {
                snprintf(hex + 3 * k, 4, "%02x ", d[off + k]);
            }
            LOG_INFO("le: map %u %03u: %s", i, off, hex);
        }
    }
    return hid_layout_usable(&s_layout);
}

static void on_hids_connected(const uint8_t *packet) {
    uint16_t cid = gattservice_subevent_hid_service_connected_get_hids_cid(packet);
    le_link_t *l = le_link_by_hids_cid(cid);
    if (l == NULL) return;
    uint8_t status = gattservice_subevent_hid_service_connected_get_status(packet);
    uint8_t services = gattservice_subevent_hid_service_connected_get_num_instances(packet);
    if (status == ERROR_CODE_SUCCESS && l->report_requested && !report_map_usable(cid, services)) {
        status = ERROR_CODE_UNSUPPORTED_FEATURE_OR_PARAMETER_VALUE;
    }
    if (status != ERROR_CODE_SUCCESS && l->report_requested) {
        // No usable report map: boot protocol instead. BTstack still owns
        // the client during this callback, so the task restarts it.
        LOG_INFO("le: %s report mode unusable (0x%02x): trying boot protocol",
                 bd_addr_to_str(l->id_addr), status);
        l->boot_fallback = l->restart_boot = true;
        return;
    }
    if (status != ERROR_CODE_SUCCESS) {
        // No HID service, or no boot reports either.
        LOG_WARN("le: %s HID service unusable, status 0x%02x", bd_addr_to_str(l->id_addr), status);
        le_fail_pairing(l->conn_addr, status);
        gap_disconnect(l->handle);
        return;
    }
    int slot = hub_connect(bt_ctx.hub, DEV_KIND_BLE);
    bt_conn_t *c = slot >= 0 ? bt_conn_open(&bt_ctx.conns, true, cid, l->id_addr, (uint8_t)slot)
                             : NULL;
    if (c == NULL) {
        LOG_ERROR("le: no free slot for %s", bd_addr_to_str(l->id_addr));
        if (slot >= 0) hub_disconnect(bt_ctx.hub, (uint8_t)slot);
        le_fail_pairing(l->conn_addr, ERROR_CODE_CONNECTION_REJECTED_DUE_TO_LIMITED_RESOURCES);
        gap_disconnect(l->handle);
        return;
    }
    c->con_handle = l->handle;
    hid_dev_init(&c->hid);
    if (l->report_requested) {
        c->hid.layout = s_layout;
        c->report_mode = true;
        bt_log_layout("le", c->slot, &c->hid.layout, 0);
    }
    c->boot_fallback = l->boot_fallback;
    c->link_ms = l->link_ms;
    c->open_ms = bt_now_ms();
    // Push the host's lock-key state on (re)connect (SPEC §5.5).
    bt_conn_led_request(c, bt_ctx.hub->usb.leds);
    bt_remember_bond(l->id_addr, l->id_atype, l->conn_addr, l->new_pairing);
    pairing_finished(&bt_ctx.pairing, l->conn_addr, 0);
    bt_emit_device_state(l->id_addr, DEV_STATE_CONNECTED, 0, c->slot);
    (void)hids_client_get_protocol_mode(cid, 0); // logged when it arrives (diagnostics)
    LOG_INFO("le: %s connected, slot %u (%s protocol, %u service(s))", bd_addr_to_str(l->id_addr),
             c->slot, c->report_mode ? "report" : "boot", services);
    le_start_battery(c);
}

#define RAW_REPORTS_LOGGED 8u // per connection, for diagnosing report layouts

static void log_raw(bt_conn_t *c, uint8_t id, const uint8_t *rep, uint16_t len) {
#if BRIDGE_DEBUG_LOG_REPORTS // keystrokes: never in Release (SECURITY.md SEC-33)
    if (c->raw_logged >= RAW_REPORTS_LOGGED) return;
    c->raw_logged++;
    char hex[3 * 16 + 1] = {0};
    for (uint16_t i = 0; i < len && i < 16u; i++) snprintf(hex + 3 * i, 4, "%02x ", rep[i]);
    LOG_INFO("le: slot %u report id %u (%u): %s", c->slot, id, len, hex);
#else
    (void)c;
    (void)id;
    (void)rep;
    (void)len;
#endif
}

static void on_hids_report(const uint8_t *packet) {
    bt_conn_t *c = bt_conn_by_cid(&bt_ctx.conns, true,
                                  gattservice_subevent_hid_report_get_hids_cid(packet));
    if (c == NULL) return;
    uint8_t id = gattservice_subevent_hid_report_get_report_id(packet);
    const uint8_t *rep = gattservice_subevent_hid_report_get_report(packet);
    uint16_t len = gattservice_subevent_hid_report_get_report_len(packet);
    log_raw(c, id, rep, len);
    if (c->report_mode) {
        // BTstack inserts the report ID before the value: [id][value...].
        uint8_t service = gattservice_subevent_hid_report_get_service_index(packet);
        if (len < 1u) {
            hub_report_ignored(bt_ctx.hub);
        } else if (hid_dev_report(&c->hid, bt_ctx.hub, c->slot, service, id, rep + 1, len - 1u,
                                  bt_now_ms()) == HID_DEV_INPUT) {
            bt_note_first_report(c);
        }
        bt_emit_battery(c);
        return;
    }
    bt_le_boot_t r;
    switch (bt_le_boot_parse(id, rep, len, &r)) {
    case BT_LE_BOOT_KEYBOARD:
        hub_keyboard(bt_ctx.hub, c->slot, r.kbd.mods, r.kbd.keys, BT_BOOT_KEYS, bt_now_ms());
        bt_note_first_report(c);
        break;
    case BT_LE_BOOT_MOUSE:
        // Only as a fallback when report mode was unusable: the Dell Mouse
        // accepts boot protocol but its boot reports are a fixed value, which
        // moved the cursor by itself (docs/hw-tests/M4.md). With
        // report_protocol 0 (diagnostics) boot mouse reports stay ignored.
        if (c->boot_fallback) {
            hub_mouse(bt_ctx.hub, c->slot, r.buttons, r.dx, r.dy, r.wheel, 0, bt_now_ms());
        } else {
            hub_report_ignored(bt_ctx.hub);
        }
        break;
    default: hub_report_ignored(bt_ctx.hub); break;
    }
}

void bt_le_hids_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size) {
    (void)packet_type;
    (void)channel;
    (void)size;
    if (hci_event_packet_get_type(packet) != HCI_EVENT_GATTSERVICE_META) return;
    switch (hci_event_gattservice_meta_get_subevent_code(packet)) {
    case GATTSERVICE_SUBEVENT_HID_SERVICE_CONNECTED: on_hids_connected(packet); break;
    case GATTSERVICE_SUBEVENT_HID_REPORT: on_hids_report(packet); break;
    case GATTSERVICE_SUBEVENT_HID_PROTOCOL_MODE:
        LOG_INFO("le: service %u protocol mode %u (0 boot, 1 report)",
                 gattservice_subevent_hid_protocol_mode_get_service_index(packet),
                 gattservice_subevent_hid_protocol_mode_get_protocol_mode(packet));
        break;
    case GATTSERVICE_SUBEVENT_HID_REPORT_WRITTEN: {
        bt_conn_t *c = bt_conn_by_cid(&bt_ctx.conns, true,
                                      gattservice_subevent_hid_report_written_get_hids_cid(packet));
        if (c != NULL) bt_conn_led_done(c);
        break;
    }
    default: break;
    }
}

// --- task: LED output reports ------------------------------------------------------

static void restart_in_boot(void) {
    for (size_t i = 0; i < LE_LINKS; i++) {
        le_link_t *l = &le_links[i];
        if (!l->used || !l->restart_boot) continue;
        l->restart_boot = false;
        (void)hids_client_disconnect(l->hids_cid); // usually gone already
        l->hids_started = false;
        le_start_hids(l);
    }
}

static void battery_read_task(void) {
    for (size_t i = 0; i < BRIDGE_MAX_DEVICES; i++) {
        bt_conn_t *c = &bt_ctx.conns.conn[i];
        if (!c->used || !c->le || !c->battery_read_pending || c->battery_cid == 0u) continue;
        uint8_t st = battery_service_client_read_battery_level(c->battery_cid, 0);
        if (st == GATT_CLIENT_IN_WRONG_STATE || st == GATT_CLIENT_BUSY) continue; // next pass
        c->battery_read_pending = false;
        if (st != ERROR_CODE_SUCCESS) LOG_WARN("le: slot %u battery read 0x%02x", c->slot, st);
    }
}

void le_hids_task(uint32_t now_ms) {
    restart_in_boot();
    battery_read_task();
    for (size_t i = 0; i < BRIDGE_MAX_DEVICES; i++) {
        bt_conn_t *c = &bt_ctx.conns.conn[i];
        uint8_t leds;
        if (!c->used || !c->le || !bt_conn_led_due(c, now_ms, &leds)) continue;
        uint8_t id = HID_BOOT_MODE_KEYBOARD_ID;
        size_t n = 1;
        s_led_tx[i][0] = leds;
        if (c->report_mode) {
            id = c->hid.layout.led_report_id;
            n = hid_dev_led_report(&c->hid, leds, s_led_tx[i], LED_REPORT_MAX);
            if (n == 0u) { // no LEDs (a mouse)
                bt_conn_led_sent(c, true, now_ms);
                bt_conn_led_done(c);
                continue;
            }
        }
        uint8_t st = hids_client_send_write_report(c->cid, id, HID_REPORT_TYPE_OUTPUT, s_led_tx[i],
                                                   (uint8_t)n);
        if (st == ERROR_CODE_UNSUPPORTED_FEATURE_OR_PARAMETER_VALUE) {
            // No boot keyboard output report (e.g. a mouse): nothing to light.
            bt_conn_led_sent(c, true, now_ms);
            bt_conn_led_done(c);
            continue;
        }
        bt_conn_led_sent(c, st == ERROR_CODE_SUCCESS, now_ms);
        LOG_DEBUG("le: slot %u leds 0x%02x -> %s", c->slot, leds,
                  st == ERROR_CODE_SUCCESS ? "sent" : "busy, retry");
    }
}

// --- Battery Service (M8) -------------------------------------------------------
// Started once the HID service is up. Notifications where the device offers
// them, else BTstack polls.
#define BATTERY_POLL_MS (5u * 60u * 1000u)

static bt_conn_t *conn_by_battery_cid(uint16_t cid) {
    for (size_t i = 0; i < BRIDGE_MAX_DEVICES; i++) {
        bt_conn_t *c = &bt_ctx.conns.conn[i];
        if (c->used && c->le && c->battery_cid == cid) return c;
    }
    return NULL;
}

static void battery_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size) {
    (void)packet_type;
    (void)channel;
    (void)size;
    if (hci_event_packet_get_type(packet) != HCI_EVENT_GATTSERVICE_META) return;
    switch (hci_event_gattservice_meta_get_subevent_code(packet)) {
    case GATTSERVICE_SUBEVENT_BATTERY_SERVICE_CONNECTED: {
        bt_conn_t *c = conn_by_battery_cid(gattservice_subevent_battery_service_connected_get_bas_cid(packet));
        uint8_t st = gattservice_subevent_battery_service_connected_get_status(packet);
        if (c == NULL) break;
        if (st != ERROR_CODE_SUCCESS) {
            LOG_INFO("le: slot %u has no Battery Service (0x%02x): battery unknown", c->slot, st);
            c->battery_cid = 0;
        } else {
            // Notifications only come on a change (could be hours): read the
            // current level once, from the task (BTstack's client may not be
            // ready for a query inside this callback).
            c->battery_read_pending = true;
            LOG_INFO("le: slot %u Battery Service (%s)", c->slot,
                     gattservice_subevent_battery_service_connected_get_poll_bitmap(packet)
                         ? "polled every 5 min"
                         : "notifications");
        }
        break;
    }
    case GATTSERVICE_SUBEVENT_BATTERY_SERVICE_LEVEL: {
        bt_conn_t *c = conn_by_battery_cid(gattservice_subevent_battery_service_level_get_bas_cid(packet));
        if (c == NULL || gattservice_subevent_battery_service_level_get_att_status(packet) != 0u) break;
        hid_dev_battery(&c->hid, gattservice_subevent_battery_service_level_get_level(packet),
                        false, bt_now_ms());
        bt_emit_battery(c);
        break;
    }
    default: break;
    }
}

void le_start_battery(bt_conn_t *c) {
    uint16_t cid = 0;
    uint8_t st = battery_service_client_connect(c->con_handle, battery_handler, BATTERY_POLL_MS, &cid);
    c->battery_cid = st == ERROR_CODE_SUCCESS ? cid : 0u;
    if (st != ERROR_CODE_SUCCESS) LOG_WARN("le: slot %u battery client 0x%02x", c->slot, st);
}

void bt_le_hids_init(void) {
    hids_client_init(s_hid_descriptors, sizeof s_hid_descriptors);
    battery_service_client_init();
}
