// Bluetooth bring-up, GAP (inquiry, pairing) and the config commands.
// Translation only: decisions are in core/pairing.c and core/bonds.c.
#include <string.h>

#include "bt/bt_internal.h"
#include "btstack.h"
#include "core/log.h"
#include "core/proto_bt.h"
#include "core/proto_payload.h"
#include "pico/time.h"
#include "platform/storage.h"

#define LEGACY_PIN "0000"
#define COD_COMPUTER_DESKTOP 0x000104u

bt_ctx_t bt_ctx;
static btstack_packet_callback_registration_t s_hci_cb;

uint32_t bt_now_ms(void) {
    return to_ms_since_boot(get_absolute_time());
}

void bt_note_first_report(bt_conn_t *c) {
    if (c->first_report_seen) return;
    c->first_report_seen = true;
    uint32_t now = bt_now_ms();
    LOG_INFO("latency: slot %u first report %lu ms after first contact (HID open at %lu ms)",
             c->slot, (unsigned long)(now - c->link_ms), (unsigned long)(c->open_ms - c->link_ms));
}

void bt_save_bonds(void) {
    uint8_t blob[BONDS_BLOB_MAX];
    size_t n = bonds_serialize(&bt_ctx.bonds, blob, sizeof blob);
    if (n == 0 || !storage_save(STORAGE_TAG_BONDS, blob, n)) LOG_ERROR("bonds: save failed");
}

void bt_emit_device_state(const uint8_t addr[6], uint8_t state, uint8_t status, uint8_t slot) {
    uint8_t p[PROTO_PAYLOAD_MAX];
    size_t n = proto_device_state_encode(addr, state, status, slot, p);
    if (bt_ctx.emit != NULL) bt_ctx.emit(PROTO_EVT_DEVICE_STATE, p, n);
}

static void forget_one(const uint8_t addr[6]);

void bt_remember_bond(const uint8_t addr[6], uint8_t atype, const uint8_t seen_addr[6],
                      bool new_pairing) {
    const pairing_seen_t *seen = pairing_seen(&bt_ctx.pairing, seen_addr);
    bool known = bonds_find(&bt_ctx.bonds, addr) != NULL;
    if (known && !new_pairing) return;
    const bond_t *victim = bonds_victim(&bt_ctx.bonds, addr);
    if (victim != NULL) {
        uint8_t v[6];
        memcpy(v, victim->addr, 6);
        LOG_WARN("bonds: full, forgetting the oldest");
        forget_one(v);
    }
    bonds_upsert(&bt_ctx.bonds, addr, atype, seen != NULL ? seen->cod : 0,
                 seen != NULL ? seen->name : NULL);
    bt_save_bonds();
}

// --- pairing_io_t ---------------------------------------------------------

static bool io_start_scan(uint8_t duration_s) {
    // Classic inquiry length is in 1.28 s units; pairing stops both scans at
    // its own deadline.
    uint8_t units = (uint8_t)((duration_s * 100u + 127u) / 128u);
    if (gap_inquiry_start(units) != 0) return false;
    bt_le_scan(true);
    return true;
}

static void io_stop_scan(void) {
    gap_inquiry_stop();
    bt_le_scan(false);
}

static bool io_connect(const uint8_t addr[6], uint8_t atype) {
    return bt_atype_is_le(atype) ? bt_le_connect(addr, atype) : bt_classic_hid_connect(addr);
}

static void io_cancel(const uint8_t addr[6], uint8_t atype) {
    if (bt_atype_is_le(atype)) {
        bt_le_cancel(addr);
    } else {
        bt_classic_hid_disconnect_addr(addr);
    }
}

static void io_set_discoverable(bool on) {
    gap_discoverable_control(on ? 1u : 0u);
}

static void io_device_state(const uint8_t addr[6], dev_state_t state, uint8_t status) {
    bt_emit_device_state(addr, (uint8_t)state, status, 0xFF);
}

// Button pairing has no screen for a passkey: claim no display or keyboard,
// so devices use Just Works. Read at the next pairing's IO capability
// exchange, Classic and LE.
static void io_set_just_works(bool on) {
    gap_ssp_set_io_capability(on ? SSP_IO_CAPABILITY_NO_INPUT_NO_OUTPUT
                                 : SSP_IO_CAPABILITY_DISPLAY_ONLY);
    sm_set_io_capabilities(on ? IO_CAPABILITY_NO_INPUT_NO_OUTPUT : IO_CAPABILITY_DISPLAY_ONLY);
    LOG_INFO("pairing: %s", on ? "button mode, Just Works" : "passkey display");
}

static const pairing_io_t k_pairing_io = {
    .start_scan = io_start_scan,
    .stop_scan = io_stop_scan,
    .set_discoverable = io_set_discoverable,
    .connect = io_connect,
    .cancel = io_cancel,
    .device_state = io_device_state,
    .set_just_works = io_set_just_works,
};

// --- HCI / GAP events -----------------------------------------------------

static void on_inquiry_result(const uint8_t *packet) {
    bd_addr_t addr;
    gap_event_inquiry_result_get_bd_addr(packet, addr);
    uint32_t cod = gap_event_inquiry_result_get_class_of_device(packet);
    char name[BOND_NAME_MAX + 1u] = {0};
    if (gap_event_inquiry_result_get_name_available(packet)) {
        size_t n = gap_event_inquiry_result_get_name_len(packet);
        if (n > BOND_NAME_MAX) n = BOND_NAME_MAX;
        memcpy(name, gap_event_inquiry_result_get_name(packet), n);
    }
    if (!pairing_scan_result(&bt_ctx.pairing, addr, cod, name)) return;
    int8_t rssi = gap_event_inquiry_result_get_rssi_available(packet)
                      ? (int8_t)gap_event_inquiry_result_get_rssi(packet)
                      : PROTO_RSSI_UNKNOWN;
    uint8_t p[PROTO_PAYLOAD_MAX];
    size_t len = proto_scan_result_encode(addr, BT_ATYPE_CLASSIC, cod, rssi, name, p);
    if (bt_ctx.emit != NULL) bt_ctx.emit(PROTO_EVT_SCAN_RESULT, p, len);
    LOG_INFO("scan: %s cod 0x%06lx %s", bd_addr_to_str(addr), (unsigned long)cod, name);
}

static void on_pin_request(const uint8_t *packet) {
    bd_addr_t addr;
    hci_event_pin_code_request_get_bd_addr(packet, addr);
    // Legacy pairing: we pick the PIN, the user types it on the keyboard.
    gap_pin_code_response(addr, LEGACY_PIN);
    uint8_t p[PROTO_PAYLOAD_MAX];
    size_t len = proto_pin_encode(addr, LEGACY_PIN, p);
    if (bt_ctx.emit != NULL) bt_ctx.emit(PROTO_EVT_PAIRING_PIN, p, len);
    LOG_INFO("pairing: legacy PIN for %s: type %s + Enter", bd_addr_to_str(addr), LEGACY_PIN);
}

static void on_passkey(const uint8_t *packet) {
    bd_addr_t addr;
    hci_event_user_passkey_notification_get_bd_addr(packet, addr);
    uint32_t passkey = hci_event_user_passkey_notification_get_numeric_value(packet);
    uint8_t p[PROTO_PAYLOAD_MAX];
    size_t len = proto_passkey_encode(addr, passkey, p);
    if (bt_ctx.emit != NULL) bt_ctx.emit(PROTO_EVT_PAIRING_PASSKEY, p, len);
    LOG_INFO("pairing: type %06lu + Enter on %s", (unsigned long)passkey, bd_addr_to_str(addr));
}

static void on_remote_name(const uint8_t *packet, uint16_t size) {
    if (hci_event_remote_name_request_complete_get_status(packet) != 0) return;
    bd_addr_t addr;
    hci_event_remote_name_request_complete_get_bd_addr(packet, addr);
    const bond_t *b = bonds_find(&bt_ctx.bonds, addr);
    if (b == NULL || b->name[0] != '\0') return;
    // Name field: up to 248 bytes, NUL-terminated only if shorter.
    const char *raw = hci_event_remote_name_request_complete_get_remote_name(packet);
    size_t avail = size > 9u ? size - 9u : 0u;
    size_t n = 0;
    while (n < avail && n < BOND_NAME_MAX && raw[n] != '\0') n++;
    char name[BOND_NAME_MAX + 1u];
    memcpy(name, raw, n);
    name[n] = '\0';
    bonds_upsert(&bt_ctx.bonds, addr, b->atype, 0, name);
    bt_save_bonds();
    LOG_INFO("bonds: %s is \"%s\"", bd_addr_to_str(addr), bonds_find(&bt_ctx.bonds, addr)->name);
}

static void on_state(const uint8_t *packet) {
    uint8_t state = btstack_event_state_get_state(packet);
    if (state == HCI_STATE_WORKING) {
        bt_ctx.state = BT_STATE_WORKING;
        bd_addr_t addr;
        gap_local_bd_addr(addr);
        LOG_INFO("bt working, addr %s", bd_addr_to_str(addr));
        bt_le_refresh_reconnect(); // wait for bonded LE devices to advertise
        bt_classic_hid_want_bonds(); // page Classic ones that don't come back
    } else if (state == HCI_STATE_OFF && bt_ctx.state == BT_STATE_WORKING) {
        bt_ctx.state = BT_STATE_FAILED;
        LOG_ERROR("bt stack went off");
    }
}

static void hci_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size) {
    (void)channel;
    (void)size;
    if (packet_type != HCI_EVENT_PACKET) return;
    bt_le_hci_event(packet);
    switch (hci_event_packet_get_type(packet)) {
    case BTSTACK_EVENT_STATE: on_state(packet); break;
    case GAP_EVENT_INQUIRY_RESULT: on_inquiry_result(packet); break;
    case HCI_EVENT_PIN_CODE_REQUEST: on_pin_request(packet); break;
    case HCI_EVENT_REMOTE_NAME_REQUEST_COMPLETE: on_remote_name(packet, size); break;
    case HCI_EVENT_CONNECTION_REQUEST: {
        bd_addr_t addr;
        hci_event_connection_request_get_bd_addr(packet, addr);
        bt_classic_hid_connection_request(addr);
        break;
    }
    case HCI_EVENT_USER_PASSKEY_NOTIFICATION: on_passkey(packet); break;
    case HCI_EVENT_ROLE_CHANGE:
        if (hci_event_role_change_get_status(packet) == 0) {
            bd_addr_t addr;
            hci_event_role_change_get_bd_addr(packet, addr);
            bt_classic_hid_role_change(addr, hci_event_role_change_get_role(packet));
        }
        break;
    case GAP_EVENT_PAIRING_COMPLETE:
        LOG_INFO("pairing complete, status 0x%02x", gap_event_pairing_complete_get_status(packet));
        break;
    default: break;
    }
}

// --- public ---------------------------------------------------------------

static void load_bonds(void) {
    uint8_t blob[BONDS_BLOB_MAX];
    size_t n = storage_load(STORAGE_TAG_BONDS, blob, sizeof blob);
    if (n > 0 && !bonds_deserialize(&bt_ctx.bonds, blob, n)) LOG_WARN("bonds: bad blob ignored");
    LOG_INFO("bonds: %u stored", bt_ctx.bonds.count);
}

uint16_t bt_lsto_slots(void) {
    // Supervision timeout is in 0.625 ms slots.
    return (uint16_t)(bt_ctx.settings->classic_supervision_ms * 8u / 5u);
}

void bt_apply_settings(const settings_t *settings) {
    bt_ctx.settings = settings;
    gap_set_link_supervision_timeout(bt_lsto_slots()); // links we create as central
    bt_classic_hid_reapply_lsto();                     // links already up
    bt_le_apply_settings();                            // new LE links
}

void bt_init(hub_t *hub, const settings_t *settings, bt_event_fn emit) {
    memset(&bt_ctx, 0, sizeof bt_ctx);
    bt_ctx.hub = hub;
    bt_ctx.settings = settings;
    bt_ctx.emit = emit;
    bt_ctx.state = BT_STATE_STARTING;
    pairing_init(&bt_ctx.pairing, &k_pairing_io);
    bt_conns_init(&bt_ctx.conns);
    bonds_init(&bt_ctx.bonds);
    reconnect_init(&bt_ctx.reconnect);
    load_bonds();

    bt_dump_init();
    l2cap_init();
    sm_init();
    bt_classic_hid_init();
    bt_le_init();

    gap_set_local_name("BT HID Bridge");
    gap_set_class_of_device(COD_COMPUTER_DESKTOP);
    hci_set_inquiry_mode(INQUIRY_MODE_RSSI_AND_EIR);
    // DisplayOnly: keyboards with a keypad get passkey entry, others Just Works.
    gap_ssp_set_io_capability(SSP_IO_CAPABILITY_DISPLAY_ONLY);
    gap_ssp_set_authentication_requirement(SSP_IO_AUTHREQ_MITM_PROTECTION_NOT_REQUIRED_GENERAL_BONDING);
    gap_ssp_set_auto_accept(1);
    gap_secure_connections_enable(true);
    gap_set_bondable_mode(1);
    gap_set_default_link_policy_settings(LM_LINK_POLICY_ENABLE_SNIFF_MODE |
                                         LM_LINK_POLICY_ENABLE_ROLE_SWITCH);
    hci_set_master_slave_policy(HCI_ROLE_MASTER);
    // Reconnect pages give up after 2.56 s, not 5.12 s: while paging, the
    // radio isn't page scanning, so other keyboards can't reconnect. Pairing
    // connects switch to 5.12 s for their page (bt_classic_hid.c).
    gap_set_page_timeout(BT_PAGE_TIMEOUT_RECONNECT);
    bt_apply_settings(settings);
    // Page scan on so bonded keyboards can reconnect; discoverable only
    // while pairing.
    gap_connectable_control(1);
    gap_discoverable_control(0);

    s_hci_cb.callback = hci_handler;
    hci_add_event_handler(&s_hci_cb);
    hci_power_control(HCI_POWER_ON);
}

void bt_task(uint32_t now_ms) {
    pairing_task(&bt_ctx.pairing, now_ms);
    bt_classic_hid_task(now_ms);
    bt_le_hid_task(now_ms);
}

bt_state_t bt_state(void) {
    return bt_ctx.state;
}

uint8_t bt_pairing_state(void) {
    return (uint8_t)bt_ctx.pairing.state;
}

static proto_st_t cmd_forget(const uint8_t addr[6]);

bool bt_button_pair(void) {
    if (bt_ctx.state != BT_STATE_WORKING) return false;
    proto_st_t st = pairing_auto_start(&bt_ctx.pairing, bt_now_ms());
    LOG_INFO("button: pairing the first device found in pairing mode (%s)",
             st == PROTO_ST_OK ? "scanning 30 s" : "busy");
    return st == PROTO_ST_OK;
}

void bt_button_forget_all(void) {
    static const uint8_t all[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    LOG_INFO("button: forgetting all %u device(s)", bt_ctx.bonds.count);
    (void)cmd_forget(all);
}

// --- cmd_bt_t ---------------------------------------------------------------

static proto_st_t cmd_scan_start(uint8_t duration_s) {
    if (bt_ctx.state != BT_STATE_WORKING) return PROTO_ST_BUSY;
    return pairing_scan_start(&bt_ctx.pairing, duration_s, bt_now_ms());
}

static proto_st_t cmd_scan_stop(void) {
    return pairing_scan_stop(&bt_ctx.pairing);
}

static proto_st_t cmd_pair(const uint8_t addr[6], uint8_t atype) {
    if (bt_ctx.state != BT_STATE_WORKING) return PROTO_ST_BUSY;
    if (bt_conn_by_addr(&bt_ctx.conns, addr) != NULL) return PROTO_ST_BAD_VALUE;
    proto_st_t st = pairing_pair(&bt_ctx.pairing, addr, atype, bt_now_ms());
    if (st != PROTO_ST_OK) return st;
    // PAIR always pairs afresh: a keyboard that was reset has lost its half
    // of the old keys, and re-encrypting with ours would fail. Also when no
    // bond record exists: an earlier attempt may have left a key behind.
    // (The link only comes up later in the run loop, before any security step.)
    bd_addr_t a;
    memcpy(a, addr, 6);
    if (bt_atype_is_le(bt_ctx.pairing.target_atype)) {
        gap_delete_bonding(bt_ctx.pairing.target_atype == BT_ATYPE_LE_PUBLIC
                               ? BD_ADDR_TYPE_LE_PUBLIC
                               : BD_ADDR_TYPE_LE_RANDOM,
                           a);
    } else {
        gap_drop_link_key_for_bd_addr(a);
    }
    LOG_INFO("pairing with %s", bd_addr_to_str(addr));
    return PROTO_ST_OK;
}

static void forget_one(const uint8_t addr[6]) {
    bd_addr_t a;
    memcpy(a, addr, 6);
    const bond_t *b = bonds_find(&bt_ctx.bonds, a);
    if (b != NULL && bt_atype_is_le(b->atype)) {
        bt_le_forget(a, b->atype);
    } else {
        bt_classic_hid_disconnect_addr(a);
        gap_drop_link_key_for_bd_addr(a);
    }
    bonds_remove(&bt_ctx.bonds, a);
    reconnect_cancel(&bt_ctx.reconnect, a);
    bt_le_refresh_reconnect();
    bt_emit_device_state(a, DEV_STATE_FORGOTTEN, 0, 0xFF);
    LOG_INFO("forgot %s", bd_addr_to_str(a));
}

static proto_st_t cmd_forget(const uint8_t addr[6]) {
    static const uint8_t all[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    if (memcmp(addr, all, 6) == 0) {
        while (bt_ctx.bonds.count > 0) forget_one(bt_ctx.bonds.entry[0].addr);
        gap_delete_all_link_keys();
    } else {
        if (bonds_find(&bt_ctx.bonds, addr) == NULL) return PROTO_ST_BAD_VALUE;
        forget_one(addr);
    }
    bt_save_bonds();
    return PROTO_ST_OK;
}

static proto_st_t cmd_list_device(uint8_t index, uint8_t *out, size_t *len) {
    if (index >= bt_ctx.bonds.count) {
        // Past the end (or no bonds): just the total.
        out[0] = bt_ctx.bonds.count;
        out[1] = index;
        *len = 2;
        return PROTO_ST_OK;
    }
    const bond_t *b = &bt_ctx.bonds.entry[index];
    const bt_conn_t *c = bt_conn_by_addr(&bt_ctx.conns, b->addr);
    uint8_t flags = 0;
    if (c != NULL) {
        flags = PROTO_DEVICE_CONNECTED;
        if (c->report_mode) {
            flags |= (uint8_t)(PROTO_DEVICE_REPORT_PROTOCOL |
                               (uint8_t)(c->hid.layout.caps << PROTO_DEVICE_CAPS_SHIFT));
        }
    }
    *len = proto_device_entry_encode(bt_ctx.bonds.count, index, b, flags,
                                     c != NULL ? c->slot : 0xFF, out);
    return PROTO_ST_OK;
}

const cmd_bt_t bt_commands = {
    .scan_start = cmd_scan_start,
    .scan_stop = cmd_scan_stop,
    .pair = cmd_pair,
    .forget = cmd_forget,
    .list_device = cmd_list_device,
};
