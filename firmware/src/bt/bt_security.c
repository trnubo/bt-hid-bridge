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
    LOG_WARN("pairing: refused %s (no pairing window for it)", bd_addr_to_str(addr));
    gap_ssp_io_capabilities_negative(addr);
}

// Legacy (pre-2.1) PIN pairing: only for the target, only if the user opted
// in for it, and with a random PIN they type on the keyboard (SECURITY.md §5.4).
void bt_security_on_pin_request(const uint8_t *packet) {
    bd_addr_t addr;
    hci_event_pin_code_request_get_bd_addr(packet, addr);
    if (!pairing_may_use_legacy_pin(&bt_ctx.pairing, addr)) {
        LOG_WARN("pairing: legacy PIN refused for %s (%s)", bd_addr_to_str(addr),
                 pairing_may_pair(&bt_ctx.pairing, addr) ? "not allowed for this pairing"
                                                         : "no pairing window for it");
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
