// Classic pairing security (SECURITY.md §4-§6, SPEC M10): who may pair,
// legacy PINs, passkeys, key size. Decisions in core/pairing.c.
//
// BTstack answers IO capability requests itself unless
// ENABLE_EXPLICIT_IO_CAPABILITIES_REPLY is set; with it, every Secure Simple
// Pairing goes through bt_security_on_io_cap_request, which lets only the
// pairing target pair. A device spoofing a bonded keyboard's address can
// therefore neither pair afresh (taking the keyboard's slot) nor fall back to
// a new key for one session; it has to authenticate with the stored key.
#include <string.h>

#include "bt/bt_internal.h"
#include "btstack.h"
#include "core/link_sec.h"
#include "core/log.h"
#include "core/proto_bt.h"
#include "pico/rand.h"

#define KEY_SIZE_MIN 16u // SECURITY.md SEC-18 (KNOB)

#ifndef ENABLE_EXPLICIT_IO_CAPABILITIES_REPLY
#error "pairing policy needs ENABLE_EXPLICIT_IO_CAPABILITIES_REPLY (btstack_config.h)"
#endif

static bool s_bondable;

void bt_security_init(void) {
    gap_set_required_encryption_key_size(KEY_SIZE_MIN);
    gap_set_bondable_mode(0);
    s_bondable = false;
    auth_backoff_init(&bt_ctx.backoff);
}

// Keys are stored only while a pairing window is open.
void bt_security_task(void) {
    bool open = bt_ctx.pairing.state == PAIRING_CONNECTING;
    if (open == s_bondable) return;
    s_bondable = open;
    gap_set_bondable_mode(open ? 1 : 0);
}

void bt_security_on_io_cap_request(const uint8_t *packet) {
    bd_addr_t addr;
    hci_event_io_capability_request_get_bd_addr(packet, addr);
    if (pairing_may_pair(&bt_ctx.pairing, addr)) {
        gap_ssp_io_capabilities_response(addr);
        return;
    }
    // Also what a bonded keyboard that lost its keys looks like: forget it
    // and pair it again.
    bt_security_auth_failed(addr, "pairing refused (no pairing window) for");
    gap_ssp_io_capabilities_negative(addr);
}

// Legacy (pre-2.1) PIN pairing: only for the target, only if the user opted
// in for it, and with a random PIN they type on the keyboard (SECURITY.md §5.4).
void bt_security_on_pin_request(const uint8_t *packet) {
    bd_addr_t addr;
    hci_event_pin_code_request_get_bd_addr(packet, addr);
    if (!pairing_may_use_legacy_pin(&bt_ctx.pairing, addr)) {
        if (pairing_may_pair(&bt_ctx.pairing, addr)) {
            LOG_WARN("pairing: legacy PIN refused for %s (not allowed for this pairing)",
                     bd_addr_to_str(addr));
        } else {
            bt_security_auth_failed(addr, "legacy PIN pairing refused (no pairing window) for");
        }
        gap_pin_code_negative(addr);
        return;
    }
    char pin[PAIRING_PIN_DIGITS + 1u];
    pairing_pin_from_random(get_rand_32(), pin);
    gap_pin_code_response(addr, pin);
    uint8_t p[PROTO_PAYLOAD_MAX];
    size_t len = proto_pin_encode(addr, pin, p);
    if (bt_ctx.emit != NULL) bt_ctx.emit(PROTO_EVT_PAIRING_PIN, p, len);
    LOG_INFO("pairing: legacy PIN shown for %s (weak pairing)", bd_addr_to_str(addr));
}

void bt_security_on_passkey(const uint8_t *packet) {
    bd_addr_t addr;
    hci_event_user_passkey_notification_get_bd_addr(packet, addr);
    uint32_t passkey = hci_event_user_passkey_notification_get_numeric_value(packet);
    uint8_t p[PROTO_PAYLOAD_MAX];
    size_t len = proto_passkey_encode(addr, passkey, p);
    if (bt_ctx.emit != NULL) bt_ctx.emit(PROTO_EVT_PAIRING_PASSKEY, p, len);
    // The number goes only to the config interface (SEC-15).
    LOG_INFO("pairing: passkey shown for %s", bd_addr_to_str(addr));
}

// --- links: backoff (G12), encryption changes (G10, G22) -------------------

static bool handle_addr(hci_con_handle_t h, bd_addr_t addr) {
    const hci_connection_t *conn = hci_connection_for_handle(h);
    if (conn == NULL) return false;
    memcpy(addr, conn->address, 6);
    return true;
}

void bt_security_auth_failed(const uint8_t addr[6], const char *what) {
    uint32_t wait = auth_backoff_failed(&bt_ctx.backoff, addr, bt_now_ms());
    LOG_WARN("security: %s %s; new connections from it refused for %u s", what, bd_addr_to_str(addr),
             (unsigned)(wait / 1000u));
}

void bt_security_auth_ok(const uint8_t addr[6]) {
    auth_backoff_succeeded(&bt_ctx.backoff, addr);
}

bool bt_security_blocked(const uint8_t addr[6]) {
    if (pairing_may_pair(&bt_ctx.pairing, addr)) return false; // being paired now
    if (!auth_backoff_blocked(&bt_ctx.backoff, addr, bt_now_ms())) return false;
    LOG_WARN("security: %s refused (failed to authenticate recently)", bd_addr_to_str(addr));
    return true;
}

void bt_security_on_connection_complete(const uint8_t *packet) {
    if (hci_event_connection_complete_get_status(packet) != ERROR_CODE_SUCCESS) return;
    bd_addr_t addr;
    hci_event_connection_complete_get_bd_addr(packet, addr);
    if (bt_security_blocked(addr)) {
        gap_disconnect(hci_event_connection_complete_get_connection_handle(packet));
    }
}

void bt_security_on_auth_complete(const uint8_t *packet) {
    bd_addr_t addr;
    if (!handle_addr(hci_event_authentication_complete_get_connection_handle(packet), addr)) return;
    uint8_t st = hci_event_authentication_complete_get_status(packet);
    if (st == ERROR_CODE_SUCCESS) {
        bt_security_auth_ok(addr);
    } else {
        bt_security_auth_failed(addr, st == ERROR_CODE_PIN_OR_KEY_MISSING ? "no key from"
                                                                         : "authentication failed for");
    }
}

// Classic only (an LE link can't switch encryption off; its re-encryption
// always uses the stored key). BTstack itself disconnects a Secure
// Connections bond that comes back with E0 encryption; this logs it as the
// attack it may be and makes sure the link goes.
void bt_security_on_encryption_change(const uint8_t *packet) {
    if (hci_event_encryption_change_get_status(packet) != ERROR_CODE_SUCCESS) return;
    hci_con_handle_t h = hci_event_encryption_change_get_connection_handle(packet);
    if (gap_get_connection_type(h) != GAP_CONNECTION_ACL) return;
    bd_addr_t addr;
    if (!handle_addr(h, addr)) return;
    link_key_t key;
    link_key_type_t type = INVALID_LINK_KEY;
    bool sc_bond = gap_get_link_key_for_bd_addr(addr, key, &type) &&
                   (link_sec_from_key_type((uint8_t)type) & LINK_SEC_SC) != 0u;
    link_enc_t act =
        link_sec_encryption_change(hci_event_encryption_change_get_encryption_enabled(packet), sc_bond);
    if (act == LINK_ENC_OK) return;
    bt_conn_t *c = bt_conn_by_handle(&bt_ctx.conns, h);
    if (c != NULL) c->insecure = true; // its reports are dropped from now on
    bt_security_auth_failed(addr, act == LINK_ENC_OFF
                                      ? "encryption switched off by"
                                      : "Secure Connections downgrade (BIAS/BLUFFS?) by");
    gap_disconnect(h);
}
