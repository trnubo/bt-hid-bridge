// Classic HID host (boot protocol, M3): connections in, keyboard reports to
// the hub, LED output reports out. Translation only; policy in core/.
#include <stdio.h>
#include <string.h>

#include "bt/bt_internal.h"
#include "btstack.h"
#include "core/bt_report.h"
#include "core/log.h"

// Report-protocol descriptors arrive in M6; boot mode doesn't fetch one.
static uint8_t s_descriptor_storage[300];
// BTstack keeps a pointer to an outgoing report until the channel can send,
// so each connection's LED byte needs storage that outlives the call.
static uint8_t s_led_tx[BRIDGE_MAX_DEVICES];

#define RAW_REPORTS_LOGGED 3u // per connection, for diagnosing report framing

static bool is_bonded(bd_addr_t addr) {
    link_key_t key;
    link_key_type_t type;
    return gap_get_link_key_for_bd_addr(addr, key, &type) != 0;
}

bool bt_classic_hid_connect(const uint8_t addr[6]) {
    bd_addr_t a;
    memcpy(a, addr, 6);
    uint16_t cid;
    uint8_t st = hid_host_connect(a, HID_PROTOCOL_MODE_BOOT, &cid);
    if (st != ERROR_CODE_SUCCESS) LOG_WARN("hid connect %s failed 0x%02x", bd_addr_to_str(a), st);
    return st == ERROR_CODE_SUCCESS;
}

void bt_classic_hid_disconnect_addr(const uint8_t addr[6]) {
    bt_conn_t *c = bt_conn_by_addr(&bt_ctx.conns, addr);
    if (c != NULL) hid_host_disconnect(c->cid);
}

static void on_incoming(const uint8_t *packet) {
    bd_addr_t addr;
    hid_subevent_incoming_connection_get_address(packet, addr);
    uint16_t cid = hid_subevent_incoming_connection_get_hid_cid(packet);
    if (pairing_accept_incoming(&bt_ctx.pairing, addr, is_bonded(addr))) {
        LOG_INFO("hid: accepting %s", bd_addr_to_str(addr));
        hid_host_accept_connection(cid, HID_PROTOCOL_MODE_BOOT);
    } else {
        LOG_WARN("hid: declining unbonded %s", bd_addr_to_str(addr));
        hid_host_decline_connection(cid);
    }
}

static void remember_bond(bd_addr_t addr, bool new_pairing) {
    const pairing_seen_t *seen = pairing_seen(&bt_ctx.pairing, addr);
    bool known = bonds_find(&bt_ctx.bonds, addr) != NULL;
    if (known && !new_pairing) return;
    bonds_upsert(&bt_ctx.bonds, addr, seen != NULL ? seen->cod : 0,
                 seen != NULL ? seen->name : NULL);
    bt_save_bonds();
}

static void on_opened(const uint8_t *packet) {
    bd_addr_t addr;
    hid_subevent_connection_opened_get_bd_addr(packet, addr);
    uint8_t status = hid_subevent_connection_opened_get_status(packet);
    uint16_t cid = hid_subevent_connection_opened_get_hid_cid(packet);
    bool target = pairing_is_target(&bt_ctx.pairing, addr);
    if (status != ERROR_CODE_SUCCESS) {
        LOG_WARN("hid: %s failed, status 0x%02x", bd_addr_to_str(addr), status);
        pairing_finished(&bt_ctx.pairing, addr, status);
        return;
    }
    int slot = hub_connect(bt_ctx.hub, DEV_KIND_CLASSIC);
    bt_conn_t *c = slot >= 0 ? bt_conn_open(&bt_ctx.conns, cid, addr, (uint8_t)slot) : NULL;
    if (c == NULL) {
        LOG_ERROR("hid: no free slot for %s", bd_addr_to_str(addr));
        if (slot >= 0) hub_disconnect(bt_ctx.hub, (uint8_t)slot);
        hid_host_disconnect(cid);
        pairing_finished(&bt_ctx.pairing, addr, ERROR_CODE_CONNECTION_REJECTED_DUE_TO_LIMITED_RESOURCES);
        return;
    }
    // Push the host's lock-key state on (re)connect (SPEC §5.5).
    bt_conn_led_request(c, bt_ctx.hub->usb.leds);
    c->con_handle = hid_subevent_connection_opened_get_con_handle(packet);
    // Only the central sets the supervision timeout. Keyboards that page us
    // to reconnect usually switch roles after the link is up, and BTstack only
    // writes the timeout at connection complete, so we do it ourselves.
    if (gap_get_role(c->con_handle) == HCI_ROLE_MASTER) {
        c->lsto_pending = true;
    } else {
        LOG_INFO("hid: slot %u peripheral role so far; supervision timeout after role switch",
                 c->slot);
    }
    remember_bond(addr, target);
    pairing_finished(&bt_ctx.pairing, addr, 0);
    bt_emit_device_state(addr, DEV_STATE_CONNECTED, 0, c->slot);
    LOG_INFO("hid: %s connected, slot %u", bd_addr_to_str(addr), c->slot);
}

static void on_closed(const uint8_t *packet) {
    bt_conn_t *c = bt_conn_by_cid(&bt_ctx.conns, hid_subevent_connection_closed_get_hid_cid(packet));
    if (c == NULL) return;
    // Releases anything the keyboard held (stuck-key prevention, SPEC §5.4).
    hub_disconnect(bt_ctx.hub, c->slot);
    bt_emit_device_state(c->addr, DEV_STATE_DISCONNECTED, 0, c->slot);
    LOG_INFO("hid: %s disconnected", bd_addr_to_str(c->addr));
    bt_conn_close(c);
}

static void on_report(const uint8_t *packet) {
    bt_conn_t *c = bt_conn_by_cid(&bt_ctx.conns, hid_subevent_report_get_hid_cid(packet));
    if (c == NULL) return;
    const uint8_t *r = hid_subevent_report_get_report(packet);
    uint16_t len = hid_subevent_report_get_report_len(packet);
    if (c->raw_logged < RAW_REPORTS_LOGGED) {
        c->raw_logged++;
        char hex[3 * 16 + 1] = {0};
        for (uint16_t i = 0; i < len && i < 16u; i++) {
            snprintf(hex + 3 * i, 4, "%02x ", r[i]);
        }
        LOG_INFO("hid: slot %u report (%u): %s", c->slot, len, hex);
    }
    bt_boot_kbd_t kb;
    if (!bt_boot_kbd_parse(r, len, c->reports_have_id, &kb)) {
        // Not a keyboard report we understand (e.g. another report ID).
        hub_report_dropped(bt_ctx.hub);
        return;
    }
    if (kb.had_report_id && !c->reports_have_id) {
        bt_conn_note_report_id(c, bt_ctx.hub->usb.leds);
        LOG_INFO("hid: slot %u sends report-protocol framing (ID 1)", c->slot);
    }
    hub_keyboard(bt_ctx.hub, c->slot, kb.mods, kb.keys, BT_BOOT_KEYS, bt_now_ms());
}

static void on_set_report_response(const uint8_t *packet) {
    bt_conn_t *c = bt_conn_by_cid(&bt_ctx.conns, hid_subevent_set_report_response_get_hid_cid(packet));
    if (c == NULL) return;
    LOG_DEBUG("hid: slot %u SET_REPORT handshake 0x%02x", c->slot,
              hid_subevent_set_report_response_get_handshake_status(packet));
    bt_conn_led_done(c);
}

static void hid_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size) {
    (void)channel;
    (void)size;
    if (packet_type != HCI_EVENT_PACKET || hci_event_packet_get_type(packet) != HCI_EVENT_HID_META) {
        return;
    }
    switch (hci_event_hid_meta_get_subevent_code(packet)) {
    case HID_SUBEVENT_INCOMING_CONNECTION: on_incoming(packet); break;
    case HID_SUBEVENT_CONNECTION_OPENED: on_opened(packet); break;
    case HID_SUBEVENT_CONNECTION_CLOSED: on_closed(packet); break;
    case HID_SUBEVENT_REPORT: on_report(packet); break;
    case HID_SUBEVENT_SET_REPORT_RESPONSE: on_set_report_response(packet); break;
    default: break;
    }
}

void bt_classic_hid_init(void) {
    hid_host_init(s_descriptor_storage, sizeof s_descriptor_storage);
    hid_host_register_packet_handler(hid_handler);
}

void bt_classic_hid_role_change(const uint8_t addr[6], uint8_t role) {
    bt_conn_t *c = bt_conn_by_addr(&bt_ctx.conns, addr);
    if (c == NULL) return;
    LOG_INFO("hid: slot %u role %s", c->slot, role == HCI_ROLE_MASTER ? "central" : "peripheral");
    if (role == HCI_ROLE_MASTER) c->lsto_pending = true;
}

void bt_classic_hid_reapply_lsto(void) {
    for (size_t i = 0; i < BRIDGE_MAX_DEVICES; i++) {
        bt_conn_t *c = &bt_ctx.conns.conn[i];
        if (c->used && gap_get_role(c->con_handle) == HCI_ROLE_MASTER) c->lsto_pending = true;
    }
}

static void write_lsto(bt_conn_t *c) {
    if (!c->lsto_pending || !hci_can_send_command_packet_now()) return;
    c->lsto_pending = false;
    hci_send_cmd(&hci_write_link_supervision_timeout, c->con_handle, bt_lsto_slots());
    LOG_INFO("hid: slot %u supervision timeout %u ms", c->slot,
             bt_ctx.settings->classic_supervision_ms);
}

void bt_set_device_leds(uint8_t slot, uint8_t leds) {
    bt_conn_t *c = bt_conn_by_slot(&bt_ctx.conns, slot);
    if (c != NULL) bt_conn_led_request(c, leds);
}

void bt_classic_hid_task(uint32_t now_ms) {
    for (size_t i = 0; i < BRIDGE_MAX_DEVICES; i++) {
        bt_conn_t *c = &bt_ctx.conns.conn[i];
        if (c->used) write_lsto(c);
        if (!bt_conn_led_due(c, now_ms, &s_led_tx[i])) continue;
        bt_led_format_t fmt = bt_conn_led_format(c, bt_ctx.settings->classic_led_mode);
        // BTstack's "undefined" ID means none; 0 would be sent as an ID byte.
        uint16_t id = (fmt == BT_LED_INTR_ID1 || fmt == BT_LED_CTRL_ID1) ? 1u
                                                                       : HID_REPORT_ID_UNDEFINED;
        uint8_t st;
        if (fmt == BT_LED_INTR_NO_ID || fmt == BT_LED_INTR_ID1) {
            // Interrupt channel (as Linux and Windows send LEDs); no handshake,
            // so it's delivered once accepted.
            st = hid_host_send_report(c->cid, id, &s_led_tx[i], 1);
            bt_conn_led_sent(c, st == ERROR_CODE_SUCCESS, now_ms);
            if (st == ERROR_CODE_SUCCESS) bt_conn_led_done(c);
        } else {
            st = hid_host_send_set_report(c->cid, HID_REPORT_TYPE_OUTPUT, id, &s_led_tx[i], 1);
            bt_conn_led_sent(c, st == ERROR_CODE_SUCCESS, now_ms);
        }
        LOG_DEBUG("hid: slot %u leds 0x%02x fmt %u -> %s", c->slot, s_led_tx[i], fmt,
                  st == ERROR_CODE_SUCCESS ? "sent" : "busy, retry");
    }
}
