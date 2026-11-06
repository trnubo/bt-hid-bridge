#include "core/link_sec.h"

uint8_t link_sec_from_key_type(uint8_t key_type) {
    switch (key_type) {
    case LINK_KEY_COMBINATION:
    case LINK_KEY_LOCAL_UNIT:
    case LINK_KEY_REMOTE_UNIT: return LINK_SEC_KNOWN | LINK_SEC_LEGACY;
    case LINK_KEY_UNAUTH_P192: return LINK_SEC_KNOWN;
    case LINK_KEY_AUTH_P192: return LINK_SEC_KNOWN | LINK_SEC_AUTHENTICATED;
    case LINK_KEY_UNAUTH_P256: return LINK_SEC_KNOWN | LINK_SEC_SC;
    case LINK_KEY_AUTH_P256: return LINK_SEC_KNOWN | LINK_SEC_SC | LINK_SEC_AUTHENTICATED;
    default: return 0; // debug or changed keys: nothing to vouch for
    }
}

uint8_t link_sec_from_le(bool authenticated, bool secure_connections) {
    uint8_t s = LINK_SEC_KNOWN;
    if (authenticated) s |= LINK_SEC_AUTHENTICATED;
    if (secure_connections) s |= LINK_SEC_SC;
    return s;
}

bool link_sec_weak(uint8_t sec) {
    if ((sec & LINK_SEC_KNOWN) == 0u) return false;
    return (sec & LINK_SEC_LEGACY) != 0u || (sec & LINK_SEC_AUTHENTICATED) == 0u;
}

link_enc_t link_sec_encryption_change(uint8_t enabled, bool sc_bond) {
    if (enabled == 0u) return LINK_ENC_OFF;
    if (sc_bond && enabled != 2u) return LINK_ENC_DOWNGRADE;
    return LINK_ENC_OK;
}
