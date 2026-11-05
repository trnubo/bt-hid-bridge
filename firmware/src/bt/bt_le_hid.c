// BLE HID host (HID over GATT, boot protocol, M4): scan for the HID service,
// connect, pair/re-encrypt with the Security Manager, then BTstack's HIDS
// client delivers boot keyboard/mouse reports. Bonded devices reconnect via
// the controller's filter accept list ("whitelist"): we initiate whenever one
// of them advertises. Translation only; policy and parsing live in core/.
#include <stdio.h>
#include <string.h>

#include "bt/bt_internal.h"
#include "btstack.h"
#include "core/bt_adv.h"
#include "core/bt_report.h"
#include "core/log.h"
#include "core/proto_bt.h"

// Connection interval 7.5..15 ms, no peripheral latency: keyboards usually
// ask for their own parameters after connecting, and we accept them.
#define LE_CONN_INTERVAL_MIN 6u  // 1.25 ms units
#define LE_CONN_INTERVAL_MAX 12u // 1.25 ms units
#define LE_SCAN_INTERVAL 48u     // 30 ms (0.625 ms units)
#define LE_SCAN_WINDOW 48u
#define LE_SCAN_ACTIVE 1u // scan requests: names usually come in the scan response

// An LE link from connection complete until it disconnects. A bt_conn_t (and
// a hub slot) exists only once the HID service is up.
typedef struct {
    bool used;
    hci_con_handle_t handle;
    bd_addr_t conn_addr;    // as connected (may be a resolvable private address)
    uint8_t conn_atype;     // bt_atype_t
    bd_addr_t id_addr;      // identity address (bond key); = conn_addr until known
    uint8_t id_atype;
    uint16_t hids_cid;
    bool hids_started;
    bool new_pairing;       // SM pairing ran on this link (not just re-encryption)
    uint32_t link_ms;       // connection complete (reconnect latency)
} le_link_t;

static le_link_t s_links[BRIDGE_MAX_DEVICES + 1u];
static uint8_t s_hid_descriptors[1024]; // report maps, shared by all HIDS clients
static uint8_t s_led_tx[BRIDGE_MAX_DEVICES]; // stable buffers: BTstack keeps the pointer
static btstack_packet_callback_registration_t s_sm_cb;
static bool s_direct_connecting; // pairing: gap_connect to one device
static bool s_scanning;
static bool s_slot_free = true; // device table had room at the last refresh

// Minimal GATT server (GAP device name): some keyboards read it after
// connecting and give up if nobody answers.
#include "bt_gatt_db.h"

// --- address types ------------------------------------------------------------

static uint8_t atype_from_btstack(uint8_t t) {
    // Resolved identity types (0x02/0x03) map onto the identity's own type.
    return (t == BD_ADDR_TYPE_LE_PUBLIC || t == BD_ADDR_TYPE_LE_PUBLIC_IDENTITY)
               ? (uint8_t)BT_ATYPE_LE_PUBLIC
               : (uint8_t)BT_ATYPE_LE_RANDOM;
}

static bd_addr_type_t atype_to_btstack(uint8_t atype) {
    return atype == BT_ATYPE_LE_PUBLIC ? BD_ADDR_TYPE_LE_PUBLIC : BD_ADDR_TYPE_LE_RANDOM;
}

static le_link_t *link_by_handle(hci_con_handle_t h) {
    for (size_t i = 0; i < sizeof s_links / sizeof s_links[0]; i++) {
        if (s_links[i].used && s_links[i].handle == h) return &s_links[i];
    }
    return NULL;
}

static le_link_t *link_by_hids_cid(uint16_t cid) {
    for (size_t i = 0; i < sizeof s_links / sizeof s_links[0]; i++) {
        if (s_links[i].used && s_links[i].hids_started && s_links[i].hids_cid == cid) {
            return &s_links[i];
        }
    }
    return NULL;
}

static bool link_to_addr(const uint8_t addr[6]) {
    for (size_t i = 0; i < sizeof s_links / sizeof s_links[0]; i++) {
        const le_link_t *l = &s_links[i];
        if (l->used && (memcmp(l->id_addr, addr, 6) == 0 || memcmp(l->conn_addr, addr, 6) == 0)) {
            return true;
        }
    }
    return false;
}

// --- reconnect: filter accept list of bonded LE devices -------------------------

static bool table_has_room(void) {
    return devices_count(&bt_ctx.hub->devices) < BRIDGE_MAX_DEVICES;
}

void bt_le_refresh_reconnect(void) {
    // Paused while pairing scans or connects: not every controller can scan
    // and initiate at once, and BTstack allows one outgoing LE connect.
    if (bt_ctx.state != BT_STATE_WORKING || s_direct_connecting || s_scanning) return;
    gap_whitelist_clear();
    unsigned n = 0;
    // With the device table full a reconnect would only be refused, and the
    // device would advertise again at once: a connect/refuse loop. Wait
    // until a slot frees (bt_le_hid_task notices).
    s_slot_free = table_has_room();
    for (size_t i = 0; i < bt_ctx.bonds.count && s_slot_free; i++) {
        const bond_t *b = &bt_ctx.bonds.entry[i];
        if (!bt_atype_is_le(b->atype) || link_to_addr(b->addr)) continue;
        bd_addr_t a;
        memcpy(a, b->addr, 6);
        if (gap_whitelist_add(atype_to_btstack(b->atype), a) == ERROR_CODE_SUCCESS) n++;
    }
    if (n > 0u) {
        (void)gap_connect_with_whitelist(); // DISALLOWED if already running: fine
    } else {
        (void)gap_connect_cancel();
    }
    LOG_DEBUG("le: waiting for %u bonded device(s)", n);
}

// --- pairing io -----------------------------------------------------------------

bool bt_le_connect(const uint8_t addr[6], uint8_t atype) {
    bd_addr_t a;
    memcpy(a, addr, 6);
    // One outgoing LE connection at a time in BTstack: stop waiting for
    // bonded devices while this one connects.
    (void)gap_connect_cancel();
    s_direct_connecting = true;
    uint8_t st = gap_connect(a, atype_to_btstack(atype));
    if (st != ERROR_CODE_SUCCESS) {
        LOG_WARN("le: connect %s failed 0x%02x", bd_addr_to_str(a), st);
        s_direct_connecting = false;
        bt_le_refresh_reconnect();
        return false;
    }
    return true;
}

void bt_le_cancel(const uint8_t addr[6]) {
    if (s_direct_connecting) {
        (void)gap_connect_cancel();
        s_direct_connecting = false;
    }
    for (size_t i = 0; i < sizeof s_links / sizeof s_links[0]; i++) {
        le_link_t *l = &s_links[i];
        if (l->used && memcmp(l->conn_addr, addr, 6) == 0) gap_disconnect(l->handle);
    }
    bt_le_refresh_reconnect();
}

void bt_le_disconnect_addr(const uint8_t addr[6]) {
    for (size_t i = 0; i < sizeof s_links / sizeof s_links[0]; i++) {
        le_link_t *l = &s_links[i];
        if (l->used && (memcmp(l->id_addr, addr, 6) == 0 || memcmp(l->conn_addr, addr, 6) == 0)) {
            gap_disconnect(l->handle);
        }
    }
}

void bt_le_forget(const uint8_t addr[6], uint8_t atype) {
    bd_addr_t a;
    memcpy(a, addr, 6);
    bt_le_disconnect_addr(addr);
    gap_delete_bonding(atype_to_btstack(atype), a);
}

void bt_le_scan(bool on) {
    if (on == s_scanning) return;
    s_scanning = on;
    if (on) {
        (void)gap_connect_cancel(); // reconnect paused (see bt_le_refresh_reconnect)
        gap_set_scan_params(LE_SCAN_ACTIVE, LE_SCAN_INTERVAL, LE_SCAN_WINDOW, 0);
        gap_start_scan();
    } else {
        gap_stop_scan();
        bt_le_refresh_reconnect();
    }
}

// --- events -------------------------------------------------------------------

static void on_advertising_report(const uint8_t *packet) {
    bd_addr_t addr;
    gap_event_advertising_report_get_address(packet, addr);
    uint8_t atype = atype_from_btstack(gap_event_advertising_report_get_address_type(packet));
    bt_adv_t adv;
    memset(&adv, 0, sizeof adv);
    // Merge with what we already know about it (name from an earlier response).
    const pairing_seen_t *seen = pairing_seen(&bt_ctx.pairing, addr);
    if (seen != NULL && seen->name[0] != '\0') {
        memcpy(adv.name, seen->name, sizeof adv.name);
        adv.has_name = true;
    }
    (void)bt_adv_parse(gap_event_advertising_report_get_data(packet),
                       gap_event_advertising_report_get_data_length(packet), &adv);
    if (!pairing_scan_result_le(&bt_ctx.pairing, addr, atype, &adv)) return;
    seen = pairing_seen(&bt_ctx.pairing, addr);
    int8_t rssi = (int8_t)gap_event_advertising_report_get_rssi(packet);
    uint8_t p[PROTO_PAYLOAD_MAX];
    size_t len = proto_scan_result_encode(addr, atype, seen->cod, rssi, seen->name, p);
    if (bt_ctx.emit != NULL) bt_ctx.emit(PROTO_EVT_SCAN_RESULT, p, len);
    LOG_INFO("scan: LE %s %s appearance 0x%04lx %s", atype == BT_ATYPE_LE_PUBLIC ? "public" : "random",
             bd_addr_to_str(addr), (unsigned long)seen->cod, seen->name);
}

static void fail_pairing(const uint8_t addr[6], uint8_t status) {
    pairing_finished(&bt_ctx.pairing, addr, status);
}

static void on_le_connection_complete(const uint8_t *packet) {
    uint8_t status = gap_subevent_le_connection_complete_get_status(packet);
    bd_addr_t addr;
    gap_subevent_le_connection_complete_get_peer_address(packet, addr);
    uint8_t atype =
        atype_from_btstack(gap_subevent_le_connection_complete_get_peer_address_type(packet));
    bool was_direct = s_direct_connecting;
    s_direct_connecting = false;
    if (status != ERROR_CODE_SUCCESS) {
        // Also seen when a whitelist connect is cancelled to change the list.
        if (status != ERROR_CODE_UNKNOWN_CONNECTION_IDENTIFIER) {
            LOG_WARN("le: connect %s failed 0x%02x", bd_addr_to_str(addr), status);
        }
        if (was_direct) fail_pairing(addr, status);
        bt_le_refresh_reconnect();
        return;
    }
    hci_con_handle_t handle = gap_subevent_le_connection_complete_get_connection_handle(packet);
    if (gap_subevent_le_connection_complete_get_role(packet) != HCI_ROLE_MASTER) {
        // We never advertise, so nobody should be able to connect to us.
        LOG_WARN("le: unexpected incoming connection from %s", bd_addr_to_str(addr));
        gap_disconnect(handle);
        return;
    }
    le_link_t *l = NULL;
    for (size_t i = 0; i < sizeof s_links / sizeof s_links[0] && l == NULL; i++) {
        if (!s_links[i].used) l = &s_links[i];
    }
    if (l == NULL) {
        LOG_ERROR("le: no link slot for %s", bd_addr_to_str(addr));
        gap_disconnect(handle);
        if (was_direct) fail_pairing(addr, ERROR_CODE_CONNECTION_REJECTED_DUE_TO_LIMITED_RESOURCES);
        return;
    }
    memset(l, 0, sizeof *l);
    l->used = true;
    l->handle = handle;
    memcpy(l->conn_addr, addr, 6);
    memcpy(l->id_addr, addr, 6);
    l->conn_atype = l->id_atype = atype;
    l->link_ms = bt_now_ms();
    LOG_INFO("le: %s connected (handle 0x%04x, interval %u x 1.25 ms), securing",
             bd_addr_to_str(addr), handle,
             gap_subevent_le_connection_complete_get_conn_interval(packet));
    // Bonded: re-encrypts with the stored key. New: pairs (passkey/Just Works).
    sm_request_pairing(handle);
    bt_le_refresh_reconnect();
}

static void start_hids(le_link_t *l) {
    if (l->hids_started) return;
    uint8_t st = hids_client_connect(l->handle, bt_le_hids_handler, HID_PROTOCOL_MODE_BOOT,
                                     &l->hids_cid);
    if (st != ERROR_CODE_SUCCESS) {
        LOG_ERROR("le: HID service client failed 0x%02x", st);
        gap_disconnect(l->handle);
        return;
    }
    l->hids_started = true;
    LOG_INFO("le: %s secured, discovering HID service", bd_addr_to_str(l->id_addr));
}

static void on_disconnected(hci_con_handle_t handle, uint8_t reason) {
    le_link_t *l = link_by_handle(handle);
    if (l == NULL) return;
    bt_conn_t *c = bt_conn_by_handle(&bt_ctx.conns, handle);
    if (c != NULL && c->le) {
        // Releases anything it held (stuck-key prevention, SPEC §5.4).
        hub_disconnect(bt_ctx.hub, c->slot);
        bt_emit_device_state(c->addr, DEV_STATE_DISCONNECTED, reason, c->slot);
        bt_conn_close(c);
    }
    LOG_INFO("le: %s disconnected, reason 0x%02x", bd_addr_to_str(l->id_addr), reason);
    fail_pairing(l->conn_addr, reason == 0 ? ERROR_CODE_REMOTE_USER_TERMINATED_CONNECTION : reason);
    memset(l, 0, sizeof *l);
    bt_le_refresh_reconnect();
}

void bt_le_hci_event(const uint8_t *packet) {
    switch (hci_event_packet_get_type(packet)) {
    case GAP_EVENT_ADVERTISING_REPORT:
        if (s_scanning) on_advertising_report(packet);
        break;
    case HCI_EVENT_META_GAP:
        if (hci_event_gap_meta_get_subevent_code(packet) == GAP_SUBEVENT_LE_CONNECTION_COMPLETE) {
            on_le_connection_complete(packet);
        }
        break;
    case HCI_EVENT_DISCONNECTION_COMPLETE:
        on_disconnected(hci_event_disconnection_complete_get_connection_handle(packet),
                        hci_event_disconnection_complete_get_reason(packet));
        break;
    default: break;
    }
}

static void set_identity(le_link_t *l, uint8_t btstack_type, const bd_addr_t id) {
    memcpy(l->id_addr, id, 6);
    l->id_atype = atype_from_btstack(btstack_type);
}

static void sm_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size) {
    (void)channel;
    (void)size;
    if (packet_type != HCI_EVENT_PACKET) return;
    le_link_t *l;
    bd_addr_t id;
    switch (hci_event_packet_get_type(packet)) {
    case SM_EVENT_JUST_WORKS_REQUEST:
        LOG_INFO("le: pairing (Just Works)");
        sm_just_works_confirm(sm_event_just_works_request_get_handle(packet));
        break;
    case SM_EVENT_NUMERIC_COMPARISON_REQUEST:
        // DisplayOnly shouldn't get here; the user can't compare anything.
        LOG_INFO("le: numeric comparison %06lu accepted",
                 (unsigned long)sm_event_numeric_comparison_request_get_passkey(packet));
        sm_numeric_comparison_confirm(sm_event_numeric_comparison_request_get_handle(packet));
        break;
    case SM_EVENT_PASSKEY_DISPLAY_NUMBER: {
        l = link_by_handle(sm_event_passkey_display_number_get_handle(packet));
        if (l == NULL) break;
        uint32_t passkey = sm_event_passkey_display_number_get_passkey(packet);
        uint8_t p[PROTO_PAYLOAD_MAX];
        size_t len = proto_passkey_encode(l->conn_addr, passkey, p);
        if (bt_ctx.emit != NULL) bt_ctx.emit(PROTO_EVT_PAIRING_PASSKEY, p, len);
        LOG_INFO("pairing: type %06lu + Enter on %s", (unsigned long)passkey,
                 bd_addr_to_str(l->conn_addr));
        break;
    }
    case SM_EVENT_IDENTITY_CREATED:
        l = link_by_handle(sm_event_identity_created_get_handle(packet));
        if (l == NULL) break;
        sm_event_identity_created_get_identity_address(packet, id);
        set_identity(l, sm_event_identity_created_get_identity_addr_type(packet), id);
        break;
    case SM_EVENT_IDENTITY_RESOLVING_SUCCEEDED:
        l = link_by_handle(sm_event_identity_resolving_succeeded_get_handle(packet));
        if (l == NULL) break;
        sm_event_identity_resolving_succeeded_get_identity_address(packet, id);
        set_identity(l, sm_event_identity_resolving_succeeded_get_identity_addr_type(packet), id);
        break;
    case SM_EVENT_PAIRING_COMPLETE: {
        l = link_by_handle(sm_event_pairing_complete_get_handle(packet));
        if (l == NULL) break;
        uint8_t st = sm_event_pairing_complete_get_status(packet);
        if (st != ERROR_CODE_SUCCESS) {
            LOG_WARN("le: pairing %s failed 0x%02x reason %u", bd_addr_to_str(l->conn_addr), st,
                     sm_event_pairing_complete_get_reason(packet));
            fail_pairing(l->conn_addr, st);
            gap_disconnect(l->handle);
            break;
        }
        l->new_pairing = true;
        start_hids(l);
        break;
    }
    case SM_EVENT_REENCRYPTION_COMPLETE: {
        l = link_by_handle(sm_event_reencryption_complete_get_handle(packet));
        if (l == NULL) break;
        uint8_t st = sm_event_reencryption_complete_get_status(packet);
        if (st != ERROR_CODE_SUCCESS) {
            // Typically the keyboard lost its bond: forget it and pair again.
            LOG_WARN("le: re-encryption with %s failed 0x%02x", bd_addr_to_str(l->id_addr), st);
            gap_disconnect(l->handle);
            break;
        }
        start_hids(l);
        break;
    }
    default: break;
    }
}

// --- HID service client -----------------------------------------------------------

static void on_hids_connected(const uint8_t *packet) {
    uint16_t cid = gattservice_subevent_hid_service_connected_get_hids_cid(packet);
    le_link_t *l = link_by_hids_cid(cid);
    if (l == NULL) return;
    uint8_t status = gattservice_subevent_hid_service_connected_get_status(packet);
    if (status != ERROR_CODE_SUCCESS) {
        // No HID service, or no boot reports (needs report protocol, M6).
        LOG_WARN("le: %s HID service unusable, status 0x%02x", bd_addr_to_str(l->id_addr), status);
        fail_pairing(l->conn_addr, status);
        gap_disconnect(l->handle);
        return;
    }
    int slot = hub_connect(bt_ctx.hub, DEV_KIND_BLE);
    bt_conn_t *c = slot >= 0 ? bt_conn_open(&bt_ctx.conns, true, cid, l->id_addr, (uint8_t)slot)
                             : NULL;
    if (c == NULL) {
        LOG_ERROR("le: no free slot for %s", bd_addr_to_str(l->id_addr));
        if (slot >= 0) hub_disconnect(bt_ctx.hub, (uint8_t)slot);
        fail_pairing(l->conn_addr, ERROR_CODE_CONNECTION_REJECTED_DUE_TO_LIMITED_RESOURCES);
        gap_disconnect(l->handle);
        return;
    }
    c->con_handle = l->handle;
    c->link_ms = l->link_ms;
    c->open_ms = bt_now_ms();
    // Push the host's lock-key state on (re)connect (SPEC §5.5).
    bt_conn_led_request(c, bt_ctx.hub->usb.leds);
    bt_remember_bond(l->id_addr, l->id_atype, l->conn_addr, l->new_pairing);
    pairing_finished(&bt_ctx.pairing, l->conn_addr, 0);
    bt_emit_device_state(l->id_addr, DEV_STATE_CONNECTED, 0, c->slot);
    (void)hids_client_get_protocol_mode(cid, 0); // logged when it arrives (diagnostics)
    LOG_INFO("le: %s connected, slot %u (boot protocol, %u service(s))",
             bd_addr_to_str(l->id_addr), c->slot,
             gattservice_subevent_hid_service_connected_get_num_instances(packet));
}

#define RAW_REPORTS_LOGGED 8u // per connection, for diagnosing report layouts

static void log_raw(bt_conn_t *c, uint8_t id, const uint8_t *rep, uint16_t len) {
    if (c->raw_logged >= RAW_REPORTS_LOGGED) return;
    c->raw_logged++;
    char hex[3 * 16 + 1] = {0};
    for (uint16_t i = 0; i < len && i < 16u; i++) snprintf(hex + 3 * i, 4, "%02x ", rep[i]);
    LOG_INFO("le: slot %u report id %u (%u): %s", c->slot, id, len, hex);
}

static void on_hids_report(const uint8_t *packet) {
    bt_conn_t *c = bt_conn_by_cid(&bt_ctx.conns, true,
                                  gattservice_subevent_hid_report_get_hids_cid(packet));
    if (c == NULL) return;
    uint8_t id = gattservice_subevent_hid_report_get_report_id(packet);
    const uint8_t *rep = gattservice_subevent_hid_report_get_report(packet);
    uint16_t len = gattservice_subevent_hid_report_get_report_len(packet);
    log_raw(c, id, rep, len);
    bt_le_boot_t r;
    switch (bt_le_boot_parse(id, rep, len, &r)) {
    case BT_LE_BOOT_KEYBOARD:
        hub_keyboard(bt_ctx.hub, c->slot, r.kbd.mods, r.kbd.keys, BT_BOOT_KEYS, bt_now_ms());
        bt_note_first_report(c);
        break;
    case BT_LE_BOOT_MOUSE:
        // Not used until M6 (report mode): the one BLE mouse tested (Dell
        // Mouse) accepts boot protocol but its boot reports are a fixed
        // value, which moved the cursor by itself (docs/hw-tests/M4.md).
        hub_report_ignored(bt_ctx.hub);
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

void bt_le_hid_task(uint32_t now_ms) {
    if (table_has_room() != s_slot_free) bt_le_refresh_reconnect();
    for (size_t i = 0; i < BRIDGE_MAX_DEVICES; i++) {
        bt_conn_t *c = &bt_ctx.conns.conn[i];
        if (!c->used || !c->le || !bt_conn_led_due(c, now_ms, &s_led_tx[i])) continue;
        uint8_t st = hids_client_send_write_report(c->cid, HID_BOOT_MODE_KEYBOARD_ID,
                                                   HID_REPORT_TYPE_OUTPUT, &s_led_tx[i], 1);
        if (st == ERROR_CODE_UNSUPPORTED_FEATURE_OR_PARAMETER_VALUE) {
            // No boot keyboard output report (e.g. a mouse): nothing to light.
            bt_conn_led_sent(c, true, now_ms);
            bt_conn_led_done(c);
            continue;
        }
        bt_conn_led_sent(c, st == ERROR_CODE_SUCCESS, now_ms);
        LOG_DEBUG("le: slot %u leds 0x%02x -> %s", c->slot, s_led_tx[i],
                  st == ERROR_CODE_SUCCESS ? "sent" : "busy, retry");
    }
}

// --- init / settings ---------------------------------------------------------------

void bt_le_apply_settings(void) {
    // New links only; a keyboard may later ask for its own parameters.
    uint16_t lsto = (uint16_t)(bt_ctx.settings->ble_supervision_ms / 10u);
    gap_set_connection_parameters(LE_SCAN_INTERVAL, LE_SCAN_WINDOW, LE_CONN_INTERVAL_MIN,
                                  LE_CONN_INTERVAL_MAX, 0, lsto, 0, 0);
}

void bt_le_init(void) {
    memset(s_links, 0, sizeof s_links);
    s_direct_connecting = s_scanning = false;
    gatt_client_init();
    hids_client_init(s_hid_descriptors, sizeof s_hid_descriptors);
    att_server_init(profile_data, NULL, NULL);
    // DisplayOnly: keyboards with keys get passkey entry, others Just Works.
    sm_set_io_capabilities(IO_CAPABILITY_DISPLAY_ONLY);
    sm_set_authentication_requirements(SM_AUTHREQ_SECURE_CONNECTION | SM_AUTHREQ_BONDING);
    s_sm_cb.callback = sm_handler;
    sm_add_event_handler(&s_sm_cb);
    bt_le_apply_settings();
}
