// Classic HID host: connections in, reports to the hub, LED output reports
// out (connect scheduling: bt_classic_connect.c). Report protocol with the SDP report descriptor (M6), boot protocol
// when the descriptor has nothing usable (or setting report_protocol is 0).
// Translation only; parsing and policy live in core/.
#include <stdio.h>
#include <string.h>

#include "bt/bt_internal.h"
#include "btstack.h"
#include "core/bt_report.h"
#include "core/log.h"

// Report descriptors from SDP, shared by all connections.
static uint8_t s_descriptor_storage[1024];

// BTstack keeps a pointer to an outgoing report until the channel can send,
// so each connection's LED byte needs storage that outlives the call
// (boot framing; report protocol: bt_classic_report.c).
static uint8_t s_led_tx[BRIDGE_MAX_DEVICES][1];

#define RAW_REPORTS_LOGGED 3u // per connection, for diagnosing report framing



static bool is_bonded(bd_addr_t addr) {
    link_key_t key;
    link_key_type_t type;
    return gap_get_link_key_for_bd_addr(addr, key, &type) != 0;
}


static void on_incoming(const uint8_t *packet) {
    bd_addr_t addr;
    hid_subevent_incoming_connection_get_address(packet, addr);
    uint16_t cid = hid_subevent_incoming_connection_get_hid_cid(packet);
    if (pairing_accept_incoming(&bt_ctx.pairing, addr, is_bonded(addr))) {
        LOG_INFO("hid: accepting %s", bd_addr_to_str(addr));
        // Report mode: BTstack fetches the descriptor (SDP) once both
        // channels are up; reports arriving meanwhile use the boot heuristics.
        hid_host_accept_connection(cid, bt_ctx.settings->report_protocol
                                            ? HID_PROTOCOL_MODE_REPORT
                                            : HID_PROTOCOL_MODE_BOOT);
    } else {
        LOG_WARN("hid: declining unbonded %s", bd_addr_to_str(addr));
        hid_host_decline_connection(cid);
    }
}

static void on_opened(const uint8_t *packet) {
    bd_addr_t addr;
    hid_subevent_connection_opened_get_bd_addr(packet, addr);
    uint8_t status = hid_subevent_connection_opened_get_status(packet);
    uint16_t cid = hid_subevent_connection_opened_get_hid_cid(packet);
    bool target = pairing_is_target(&bt_ctx.pairing, addr);
    uint32_t now = bt_now_ms();
    uint32_t link_ms = classic_link_opened(addr, now);
    if (status != ERROR_CODE_SUCCESS) {
        bool paging = bt_ctx.reconnect.busy && memcmp(bt_ctx.reconnect.busy_addr, addr, 6) == 0;
        if (paging) {
            // A switched-off keyboard: expected, keep it quiet.
            LOG_DEBUG("reconnect: %s not reachable (0x%02x)", bd_addr_to_str(addr), status);
        } else {
            LOG_WARN("hid: %s failed, status 0x%02x", bd_addr_to_str(addr), status);
        }
        reconnect_result(&bt_ctx.reconnect, addr, false, now);
        pairing_finished(&bt_ctx.pairing, addr, status);
        return;
    }
    reconnect_result(&bt_ctx.reconnect, addr, true, now);
    reconnect_cancel(&bt_ctx.reconnect, addr);
    int slot = hub_connect(bt_ctx.hub, DEV_KIND_CLASSIC);
    bt_conn_t *c = slot >= 0 ? bt_conn_open(&bt_ctx.conns, false, cid, addr, (uint8_t)slot) : NULL;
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
    hid_dev_init(&c->hid);
    // Report protocol waits for the descriptor (HID_SUBEVENT_DESCRIPTOR_
    // AVAILABLE). Boot only: ask for it now; incoming connections accepted
    // in boot mode already have (DISALLOWED then, harmless).
    if (!bt_ctx.settings->report_protocol) {
        classic_request_boot(c);
    } else {
        c->awaiting_descriptor = true; // SDP (incoming connections: still to run)
    }
    c->link_ms = link_ms;
    c->open_ms = now;
    // Only the central sets the supervision timeout. Keyboards that page us
    // to reconnect usually switch roles after the link is up, and BTstack only
    // writes the timeout at connection complete, so we do it ourselves.
    if (gap_get_role(c->con_handle) == HCI_ROLE_MASTER) {
        c->lsto_pending = true;
    } else {
        LOG_INFO("hid: slot %u peripheral role so far; supervision timeout after role switch",
                 c->slot);
    }
    bt_remember_bond(addr, BT_ATYPE_CLASSIC, addr, target);
    // Paired without a scan that saw its name (e.g. after a reboot): ask it.
    const bond_t *b = bonds_find(&bt_ctx.bonds, addr);
    if (b != NULL && b->name[0] == '\0') (void)gap_remote_name_request(addr, 0x01, 0);
    pairing_finished(&bt_ctx.pairing, addr, 0);
    bt_emit_device_state(addr, DEV_STATE_CONNECTED, 0, c->slot);
    LOG_INFO("hid: %s connected, slot %u", bd_addr_to_str(addr), c->slot);
}

static void on_closed(const uint8_t *packet) {
    bt_conn_t *c =
        bt_conn_by_cid(&bt_ctx.conns, false, hid_subevent_connection_closed_get_hid_cid(packet));
    if (c == NULL) return;
    // Releases anything the keyboard held (stuck-key prevention, SPEC §5.4).
    hub_disconnect(bt_ctx.hub, c->slot);
    bt_keep_battery(c);
    // Still bonded (not forgotten): try to get it back if it doesn't page us.
    if (bonds_find(&bt_ctx.bonds, c->addr) != NULL) {
        reconnect_want(&bt_ctx.reconnect, c->addr, bt_now_ms());
    }
    bt_emit_device_state(c->addr, DEV_STATE_DISCONNECTED, 0, c->slot);
    LOG_INFO("hid: %s disconnected", bd_addr_to_str(c->addr));
    bt_conn_close(c);
}

static void on_report(const uint8_t *packet) {
    bt_conn_t *c = bt_conn_by_cid(&bt_ctx.conns, false, hid_subevent_report_get_hid_cid(packet));
    if (c == NULL) return;
    if (c->insecure) { // encryption went off; disconnecting (G22)
        hub_report_ignored(bt_ctx.hub);
        return;
    }
    const uint8_t *r = hid_subevent_report_get_report(packet);
    uint16_t len = hid_subevent_report_get_report_len(packet);
#if BRIDGE_DEBUG_LOG_REPORTS // keystrokes: never in Release (SECURITY.md SEC-33)
    if (c->raw_logged < RAW_REPORTS_LOGGED) {
        c->raw_logged++;
        char hex[3 * 16 + 1] = {0};
        for (uint16_t i = 0; i < len && i < 16u; i++) {
            snprintf(hex + 3 * i, 4, "%02x ", r[i]);
        }
        LOG_INFO("hid: slot %u report (%u): %s", c->slot, len, hex);
    }
#endif
    if (c->report_mode) {
        classic_layout_report(c, r, len);
        return;
    }
    // Report protocol on, descriptor not here yet (incoming connection, SDP
    // running): keyboards' reports are read with the boot heuristics, but a
    // mouse's would read as keys.
    const bond_t *b = bonds_find(&bt_ctx.bonds, c->addr);
    bool pointer = b != NULL && bt_cod_is_pointer_only(b->cod);
    bt_boot_kbd_t kb;
    if (pointer || !bt_boot_kbd_parse(r, len, c->reports_have_id, &kb)) {
        // Not a keyboard report we understand (e.g. another report ID).
        hub_report_ignored(bt_ctx.hub);
        return;
    }
    if (kb.had_report_id && !c->reports_have_id) {
        bt_conn_note_report_id(c, bt_ctx.hub->usb.leds);
        LOG_INFO("hid: slot %u sends report-protocol framing (ID 1)", c->slot);
    }
    hub_keyboard(bt_ctx.hub, c->slot, kb.mods, kb.keys, BT_BOOT_KEYS, bt_now_ms());
    bt_note_first_report(c);
}

static void on_set_report_response(const uint8_t *packet) {
    bt_conn_t *c = bt_conn_by_cid(&bt_ctx.conns, false,
                                  hid_subevent_set_report_response_get_hid_cid(packet));
    if (c == NULL) return;
    uint8_t hs = hid_subevent_set_report_response_get_handshake_status(packet);
    LOG_DEBUG("hid: slot %u SET_REPORT handshake 0x%02x", c->slot, hs);
    if (c->mm_awaiting) {
        classic_on_mm_enable(c, hs);
        return;
    }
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
    case HID_SUBEVENT_DESCRIPTOR_AVAILABLE: classic_on_descriptor(packet); break;
    case HID_SUBEVENT_SET_PROTOCOL_RESPONSE: classic_on_set_protocol_response(packet); break;
    case HID_SUBEVENT_GET_REPORT_RESPONSE: classic_on_get_report(packet); break;
    default: break;
    }
}

void bt_classic_hid_init(void) {
    hid_host_init(s_descriptor_storage, sizeof s_descriptor_storage);
    hid_host_register_packet_handler(hid_handler);
}

void bt_classic_hid_role_change(const uint8_t addr[6], uint8_t role) {
    bt_conn_t *c = bt_conn_by_addr(&bt_ctx.conns, addr);
    if (c == NULL || c->le) return;
    LOG_INFO("hid: slot %u role %s", c->slot, role == HCI_ROLE_MASTER ? "central" : "peripheral");
    if (role == HCI_ROLE_MASTER) c->lsto_pending = true;
}

void bt_classic_hid_reapply_lsto(void) {
    for (size_t i = 0; i < BRIDGE_MAX_DEVICES; i++) {
        bt_conn_t *c = &bt_ctx.conns.conn[i];
        if (c->used && !c->le && gap_get_role(c->con_handle) == HCI_ROLE_MASTER) {
            c->lsto_pending = true;
        }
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
    classic_connect_task(now_ms);
    for (size_t i = 0; i < BRIDGE_MAX_DEVICES; i++) {
        bt_conn_t *c = &bt_ctx.conns.conn[i];
        if (!c->used || c->le) continue;
        write_lsto(c);
        classic_mm_task(c, now_ms);
        classic_battery_task(c, now_ms);
        uint8_t leds;
        if (!bt_conn_led_due(c, now_ms, &leds)) continue;
        if (c->report_mode && bt_ctx.settings->classic_led_mode == 0u) {
            classic_send_layout_leds(c, leds, now_ms);
            continue;
        }
        s_led_tx[i][0] = leds;
        bt_led_format_t fmt = bt_conn_led_format(c, bt_ctx.settings->classic_led_mode);
        // BTstack's "undefined" ID means none; 0 would be sent as an ID byte.
        uint16_t id = (fmt == BT_LED_INTR_ID1 || fmt == BT_LED_CTRL_ID1) ? 1u
                                                                       : HID_REPORT_ID_UNDEFINED;
        uint8_t st;
        if (fmt == BT_LED_INTR_NO_ID || fmt == BT_LED_INTR_ID1) {
            // Interrupt channel (as Linux and Windows send LEDs); no handshake,
            // so it's delivered once accepted.
            st = hid_host_send_report(c->cid, id, s_led_tx[i], 1);
            bt_conn_led_sent(c, st == ERROR_CODE_SUCCESS, now_ms);
            if (st == ERROR_CODE_SUCCESS) bt_conn_led_done(c);
        } else {
            st = hid_host_send_set_report(c->cid, HID_REPORT_TYPE_OUTPUT, id, s_led_tx[i], 1);
            bt_conn_led_sent(c, st == ERROR_CODE_SUCCESS, now_ms);
        }
        LOG_DEBUG("hid: slot %u leds 0x%02x fmt %u -> %s", c->slot, leds, fmt,
                  st == ERROR_CODE_SUCCESS ? "sent" : "busy, retry");
    }
}
