// Classic HID host: connections in, reports to the hub, LED output reports
// out. Report protocol with the SDP report descriptor (M6), boot protocol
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

// Outgoing connects (pairing, reconnect pages) always use BTstack's report
// mode: SDP, then control *and* interrupt channel; boot protocol, when
// wanted, is requested afterwards. BTstack's boot mode sends SET_PROTOCOL as
// soon as the control channel is up and only opens the interrupt channel
// after the reply; the Apple Magic Keyboard never replies before both
// channels exist, so that stalled until the keyboard gave up
// (docs/hw-tests/M5.md).
#define OUTGOING_MODE HID_PROTOCOL_MODE_REPORT
// BTstack keeps a pointer to an outgoing report until the channel can send,
// so each connection's LED byte needs storage that outlives the call
// (boot framing; report protocol: bt_classic_report.c).
static uint8_t s_led_tx[BRIDGE_MAX_DEVICES][1];

#define RAW_REPORTS_LOGGED 3u // per connection, for diagnosing report framing

// When each link was first heard of (incoming connection request, or our
// page), for the reconnect latency log. Looked up when the HID channel opens.
typedef struct {
    bool used;
    uint8_t addr[6];
    uint32_t ms;
} link_start_t;
static link_start_t s_link_start[BRIDGE_MAX_DEVICES + 1u];
static uint8_t s_link_next;

static void note_link_start(const uint8_t addr[6]) {
    link_start_t *e = NULL;
    for (size_t i = 0; i < sizeof s_link_start / sizeof s_link_start[0]; i++) {
        if (s_link_start[i].used && memcmp(s_link_start[i].addr, addr, 6) == 0) e = &s_link_start[i];
    }
    if (e == NULL) {
        e = &s_link_start[s_link_next];
        s_link_next = (uint8_t)((s_link_next + 1u) % (sizeof s_link_start / sizeof s_link_start[0]));
    }
    e->used = true;
    memcpy(e->addr, addr, 6);
    e->ms = bt_now_ms();
}

static uint32_t take_link_start(const uint8_t addr[6], uint32_t fallback) {
    for (size_t i = 0; i < sizeof s_link_start / sizeof s_link_start[0]; i++) {
        link_start_t *e = &s_link_start[i];
        if (e->used && memcmp(e->addr, addr, 6) == 0) {
            e->used = false;
            return e->ms;
        }
    }
    return fallback;
}

static void pending_set(const uint8_t addr[6], uint16_t cid);

void bt_classic_hid_connection_request(const uint8_t addr[6]) {
    note_link_start(addr);
}

static bool is_bonded(bd_addr_t addr) {
    link_key_t key;
    link_key_type_t type;
    return gap_get_link_key_for_bd_addr(addr, key, &type) != 0;
}

// Outgoing HID connection not yet open (pairing or reconnect page), so a
// timeout can abort it: otherwise BTstack keeps it and refuses new connects
// to that address.
static struct {
    bool used;
    uint8_t addr[6];
    uint16_t cid;
} s_pending;

// BTstack's HID host runs one SDP query at a time through a single shared
// request: a report-mode connect issued while another connection's query is
// queued is never started, and can't be cancelled either (hid_host_disconnect
// ignores a connection without channels), so that address stays refused
// (0x0C) until reboot. Seen in M7 when button pairing met a reconnect page.
// So outgoing connects wait until no connection is in its SDP stage: our own
// pending connect, or a connection still waiting for its descriptor.
static struct {
    bool used;
    uint8_t addr[6];
} s_deferred;

static bool sdp_busy(void) {
    if (s_pending.used) return true;
    for (size_t i = 0; i < BRIDGE_MAX_DEVICES; i++) {
        const bt_conn_t *c = &bt_ctx.conns.conn[i];
        if (c->used && !c->le && c->awaiting_descriptor) return true;
    }
    return false;
}

static bool start_connect(const uint8_t addr[6]) {
    bd_addr_t a;
    memcpy(a, addr, 6);
    uint16_t cid;
    uint8_t st = hid_host_connect(a, OUTGOING_MODE, &cid);
    if (st != ERROR_CODE_SUCCESS) {
        LOG_WARN("hid connect %s failed 0x%02x", bd_addr_to_str(a), st);
        return false;
    }
    note_link_start(addr);
    pending_set(addr, cid);
    return true;
}

// Pairing connects: started from bt_classic_hid_task once no other
// connection is in its SDP stage and the pairing page timeout is set.
bool bt_classic_hid_connect(const uint8_t addr[6]) {
    s_deferred.used = true;
    memcpy(s_deferred.addr, addr, 6);
    if (sdp_busy()) LOG_INFO("hid: %s waits for another connection's setup", bd_addr_to_str(addr));
    return true;
}

// The controller's page timeout as last written (bt_gap.c sets it at init).
static uint16_t s_page_timeout = BT_PAGE_TIMEOUT_RECONNECT;

// Writes the page timeout if it differs; false if the command can't go out
// yet (try again next pass). Commands run in order, so it applies to the
// page that follows.
static bool set_page_timeout(uint16_t slots) {
    if (slots == s_page_timeout) return true;
    if (!hci_can_send_command_packet_now()) return false;
    hci_send_cmd(&hci_write_page_timeout, slots);
    s_page_timeout = slots;
    return true;
}

static void deferred_task(void) {
    if (!s_deferred.used || sdp_busy() || !set_page_timeout(BT_PAGE_TIMEOUT_PAIRING)) return;
    s_deferred.used = false;
    if (!start_connect(s_deferred.addr)) {
        pairing_finished(&bt_ctx.pairing, s_deferred.addr, ERROR_CODE_COMMAND_DISALLOWED);
    }
}


static void pending_set(const uint8_t addr[6], uint16_t cid) {
    s_pending.used = true;
    memcpy(s_pending.addr, addr, 6);
    s_pending.cid = cid;
}

static void pending_clear(const uint8_t addr[6]) {
    if (s_pending.used && memcmp(s_pending.addr, addr, 6) == 0) s_pending.used = false;
}

void bt_classic_hid_disconnect_addr(const uint8_t addr[6]) {
    bt_conn_t *c = bt_conn_by_addr(&bt_ctx.conns, addr);
    if (s_deferred.used && memcmp(s_deferred.addr, addr, 6) == 0) s_deferred.used = false;
    if (c != NULL && !c->le) {
        hid_host_disconnect(c->cid);
    } else if (s_pending.used && memcmp(s_pending.addr, addr, 6) == 0) {
        LOG_INFO("hid: aborting connection to %s", bd_addr_to_str(addr));
        hid_host_disconnect(s_pending.cid);
        s_pending.used = false;
    }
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
    uint32_t link_ms = take_link_start(addr, now);
    pending_clear(addr);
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

void bt_classic_hid_want_bonds(void) {
    uint32_t now = bt_now_ms();
    for (size_t i = 0; i < bt_ctx.bonds.count; i++) {
        const bond_t *b = &bt_ctx.bonds.entry[i];
        if (b->atype == BT_ATYPE_CLASSIC && bt_conn_by_addr(&bt_ctx.conns, b->addr) == NULL) {
            reconnect_want(&bt_ctx.reconnect, b->addr, now);
        }
    }
}

// Bridge-initiated paging (SPEC §6.4): one bonded device at a time.
static void reconnect_task(uint32_t now_ms) {
    bool can_page = bt_ctx.state == BT_STATE_WORKING && bt_ctx.settings->classic_reconnect &&
                    bt_ctx.pairing.state == PAIRING_IDLE && !sdp_busy() &&
                    devices_count(&bt_ctx.hub->devices) < BRIDGE_MAX_DEVICES;
    uint8_t a[6];
    if (can_page && !set_page_timeout(BT_PAGE_TIMEOUT_RECONNECT)) return; // next pass
    if (!reconnect_due(&bt_ctx.reconnect, now_ms, can_page, a)) return;
    if (bt_conn_by_addr(&bt_ctx.conns, a) != NULL) {
        reconnect_result(&bt_ctx.reconnect, a, true, now_ms); // already back
        return;
    }
    bd_addr_t addr;
    memcpy(addr, a, 6);
    uint16_t cid;
    uint8_t st = hid_host_connect(addr, OUTGOING_MODE, &cid);
    if (st != ERROR_CODE_SUCCESS) {
        // e.g. it is connecting to us right now
        reconnect_result(&bt_ctx.reconnect, a, false, now_ms);
        return;
    }
    note_link_start(a);
    pending_set(a, cid);
    LOG_INFO("reconnect: paging %s", bd_addr_to_str(addr));
}

static void on_set_report_response(const uint8_t *packet) {
    bt_conn_t *c = bt_conn_by_cid(&bt_ctx.conns, false,
                                  hid_subevent_set_report_response_get_hid_cid(packet));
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
    case HID_SUBEVENT_DESCRIPTOR_AVAILABLE: classic_on_descriptor(packet); break;
    case HID_SUBEVENT_SET_PROTOCOL_RESPONSE: classic_on_set_protocol_response(packet); break;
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
    deferred_task();
    reconnect_task(now_ms);
    for (size_t i = 0; i < BRIDGE_MAX_DEVICES; i++) {
        bt_conn_t *c = &bt_ctx.conns.conn[i];
        if (!c->used || c->le) continue;
        write_lsto(c);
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
