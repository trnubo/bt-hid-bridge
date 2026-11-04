// Payloads of the Bluetooth commands and events (protocol v3, PROTOCOL.md).
// Addresses are 6 bytes, most significant first (as displayed).
#ifndef CORE_PROTO_BT_H
#define CORE_PROTO_BT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/bonds.h"

#define PROTO_ADDR_LEN 6u
#define PROTO_SCAN_NAME_MAX 49u // 59 - addr 6 - cod 3 - rssi 1
#define PROTO_RSSI_UNKNOWN 127

// SCAN_RESULT: [addr][cod u24][rssi i8][name...]
size_t proto_scan_result_encode(const uint8_t addr[6], uint32_t cod, int8_t rssi,
                                const char *name, uint8_t *out);
// PAIRING_PASSKEY: [addr][passkey u32]
size_t proto_passkey_encode(const uint8_t addr[6], uint32_t passkey, uint8_t *out);
// PAIRING_PIN: [addr][pin ascii]
size_t proto_pin_encode(const uint8_t addr[6], const char *pin, uint8_t *out);
// DEVICE_STATE: [addr][state][status][slot, 0xFF = none]
size_t proto_device_state_encode(const uint8_t addr[6], uint8_t state, uint8_t status,
                                 uint8_t slot, uint8_t *out);

#define PROTO_DEVICE_CONNECTED 0x01u
// LIST_DEVICES response: [total][index][addr][cod u24][flags][slot][name...]
size_t proto_device_entry_encode(uint8_t total, uint8_t index, const bond_t *b,
                                 bool connected, uint8_t slot, uint8_t *out);

#endif
