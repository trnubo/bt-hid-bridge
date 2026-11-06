// What a bond's pairing achieved, and what to do when a live link's
// encryption changes (SECURITY.md SEC-16, SEC-19; audit G9, G10, G22).
// Inputs are plain numbers from the HCI spec, so core/ stays free of
// BTstack headers.
#ifndef CORE_LINK_SEC_H
#define CORE_LINK_SEC_H

#include <stdbool.h>
#include <stdint.h>

// LIST_DEVICES security byte (PROTOCOL.md "Device entry").
#define LINK_SEC_KNOWN 0x01u         // the rest is valid (a key is stored)
#define LINK_SEC_SC 0x02u            // Secure Connections (P-256)
#define LINK_SEC_AUTHENTICATED 0x04u // MITM-protected: passkey or number compared
#define LINK_SEC_LEGACY 0x08u        // legacy PIN pairing (pre-2.1 keyboard)

// Classic link key types (HCI Link Key Notification).
#define LINK_KEY_COMBINATION 0u
#define LINK_KEY_LOCAL_UNIT 1u
#define LINK_KEY_REMOTE_UNIT 2u
#define LINK_KEY_DEBUG 3u
#define LINK_KEY_UNAUTH_P192 4u
#define LINK_KEY_AUTH_P192 5u
#define LINK_KEY_CHANGED 6u
#define LINK_KEY_UNAUTH_P256 7u
#define LINK_KEY_AUTH_P256 8u

// Security byte of a Classic bond from its link key type.
uint8_t link_sec_from_key_type(uint8_t key_type);
// Security byte of a BLE bond from its stored key's flags.
uint8_t link_sec_from_le(bool authenticated, bool secure_connections);
// Weak: unauthenticated (Just Works) or legacy PIN (SEC-16). False if unknown.
bool link_sec_weak(uint8_t sec);

typedef enum {
    LINK_ENC_OK = 0,
    LINK_ENC_OFF,       // encryption switched off on a live link (G22)
    LINK_ENC_DOWNGRADE, // a Secure Connections bond encrypted without AES-CCM (G10)
} link_enc_t;

// Classic Encryption Change: `enabled` as the HCI event reports it (0 off,
// 1 E0, 2 AES-CCM); `sc_bond`: the link key came from Secure Connections.
link_enc_t link_sec_encryption_change(uint8_t enabled, bool sc_bond);

#endif
