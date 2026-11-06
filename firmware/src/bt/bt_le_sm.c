// BLE Security Manager events: pairing and re-encryption of LE links, then
// the HID service client (bt_le_hids.c). New keys only for the target of an
// open pairing window (core/pairing.c, SECURITY.md SEC-11): a device
// advertising with a bonded address must re-encrypt with the stored key, it
// can't pair afresh and take the bond over. Translation only.
#include <string.h>

#include "bt/bt_le_internal.h"
#include "btstack.h"
#include "core/link_sec.h"
#include "core/log.h"
#include "core/proto_bt.h"

#define KEY_SIZE_MIN 16u // SECURITY.md SEC-18 (KNOB)

static btstack_packet_callback_registration_t s_sm_cb;

static void set_identity(le_link_t *l, uint8_t btstack_type, const bd_addr_t id) {
    memcpy(l->id_addr, id, 6);
    l->id_atype = le_atype_from_btstack(btstack_type);
}

// Pairing on this link is allowed only for the pairing target; otherwise it
// is declined (and logged: a bonded keyboard that lost its keys looks like
// this too, and needs forgetting and pairing again).
static bool may_pair(hci_con_handle_t handle) {
    const le_link_t *l = le_link_by_handle(handle);
    if (l != NULL && pairing_may_pair(&bt_ctx.pairing, l->conn_addr)) return true;
    if (l != NULL) bt_security_auth_failed(l->conn_addr, "le: pairing refused (no pairing window) for");
    sm_bonding_decline(handle);
    return false;
}

static void on_passkey(const uint8_t *packet) {
    hci_con_handle_t handle = sm_event_passkey_display_number_get_handle(packet);
    if (!may_pair(handle)) return;
    const le_link_t *l = le_link_by_handle(handle);
    uint8_t p[PROTO_PAYLOAD_MAX];
    size_t len = proto_passkey_encode(l->conn_addr, sm_event_passkey_display_number_get_passkey(packet), p);
    if (bt_ctx.emit != NULL) bt_ctx.emit(PROTO_EVT_PAIRING_PASSKEY, p, len);
    // The number goes only to the config interface (SEC-15).
    LOG_INFO("pairing: passkey shown for %s", bd_addr_to_str(l->conn_addr));
}

static void on_pairing_complete(const uint8_t *packet) {
    le_link_t *l = le_link_by_handle(sm_event_pairing_complete_get_handle(packet));
    if (l == NULL) return;
    uint8_t st = sm_event_pairing_complete_get_status(packet);
    if (st != ERROR_CODE_SUCCESS) {
        LOG_WARN("le: pairing %s failed 0x%02x reason %u", bd_addr_to_str(l->conn_addr), st,
                 sm_event_pairing_complete_get_reason(packet));
        le_fail_pairing(l->conn_addr, st);
        bt_security_auth_failed(l->conn_addr, "le: pairing failed for");
        gap_disconnect(l->handle);
        return;
    }
    if (!pairing_may_pair(&bt_ctx.pairing, l->conn_addr)) { // declined above; never trust it
        LOG_WARN("le: unexpected pairing with %s, disconnecting", bd_addr_to_str(l->conn_addr));
        gap_disconnect(l->handle);
        return;
    }
    bt_security_auth_ok(l->conn_addr);
    l->new_pairing = true;
    le_start_hids(l);
}

static void on_reencryption_complete(const uint8_t *packet) {
    le_link_t *l = le_link_by_handle(sm_event_reencryption_complete_get_handle(packet));
    if (l == NULL) return;
    uint8_t st = sm_event_reencryption_complete_get_status(packet);
    if (st != ERROR_CODE_SUCCESS) {
        // Typically the keyboard lost its bond: forget it and pair again.
        LOG_WARN("le: re-encryption with %s failed 0x%02x", bd_addr_to_str(l->id_addr), st);
        bt_security_auth_failed(l->conn_addr, "le: re-encryption failed for");
        gap_disconnect(l->handle);
        return;
    }
    bt_security_auth_ok(l->conn_addr);
    le_start_hids(l);
}

static void sm_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size) {
    (void)channel;
    (void)size;
    if (packet_type != HCI_EVENT_PACKET) return;
    le_link_t *l;
    bd_addr_t id;
    switch (hci_event_packet_get_type(packet)) {
    case SM_EVENT_JUST_WORKS_REQUEST: {
        hci_con_handle_t h = sm_event_just_works_request_get_handle(packet);
        if (!may_pair(h)) break;
        LOG_INFO("le: pairing (Just Works)");
        sm_just_works_confirm(h);
        break;
    }
    case SM_EVENT_NUMERIC_COMPARISON_REQUEST: {
        // DisplayOnly shouldn't get here; the user can't compare anything.
        hci_con_handle_t h = sm_event_numeric_comparison_request_get_handle(packet);
        if (!may_pair(h)) break;
        LOG_INFO("le: numeric comparison accepted");
        sm_numeric_comparison_confirm(h);
        break;
    }
    case SM_EVENT_PASSKEY_DISPLAY_NUMBER: on_passkey(packet); break;
    case SM_EVENT_IDENTITY_CREATED:
        l = le_link_by_handle(sm_event_identity_created_get_handle(packet));
        if (l == NULL) break;
        sm_event_identity_created_get_identity_address(packet, id);
        set_identity(l, sm_event_identity_created_get_identity_addr_type(packet), id);
        break;
    case SM_EVENT_IDENTITY_RESOLVING_SUCCEEDED:
        l = le_link_by_handle(sm_event_identity_resolving_succeeded_get_handle(packet));
        if (l == NULL) break;
        sm_event_identity_resolving_succeeded_get_identity_address(packet, id);
        set_identity(l, sm_event_identity_resolving_succeeded_get_identity_addr_type(packet), id);
        break;
    case SM_EVENT_PAIRING_COMPLETE: on_pairing_complete(packet); break;
    case SM_EVENT_REENCRYPTION_COMPLETE: on_reencryption_complete(packet); break;
    default: break;
    }
}

void le_sm_init(void) {
    // DisplayOnly: keyboards with keys get passkey entry, others Just Works.
    sm_set_io_capabilities(IO_CAPABILITY_DISPLAY_ONLY);
    sm_set_authentication_requirements(SM_AUTHREQ_SECURE_CONNECTION | SM_AUTHREQ_BONDING);
    sm_set_encryption_key_size_range(KEY_SIZE_MIN, KEY_SIZE_MIN);
    s_sm_cb.callback = sm_handler;
    sm_add_event_handler(&s_sm_cb);
}

uint8_t bt_le_bond_security(const uint8_t addr[6], uint8_t *key_size) {
    *key_size = 0;
    for (int i = 0; i < le_device_db_max_count(); i++) {
        int type = BD_ADDR_TYPE_UNKNOWN;
        bd_addr_t a;
        sm_key_t irk;
        le_device_db_info(i, &type, a, irk);
        if (type == BD_ADDR_TYPE_UNKNOWN || memcmp(a, addr, 6) != 0) continue;
        int size = 0;
        int authenticated = 0;
        int authorized = 0;
        int sc = 0;
        le_device_db_encryption_get(i, NULL, NULL, NULL, &size, &authenticated, &authorized, &sc);
        *key_size = (uint8_t)size;
        return link_sec_from_le(authenticated != 0, sc != 0);
    }
    return 0;
}
