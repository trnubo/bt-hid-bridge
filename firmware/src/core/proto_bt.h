// Payloads of the Bluetooth commands and events (PROTOCOL.md).
// Addresses are 6 bytes, most significant first (as displayed).
#ifndef CORE_PROTO_BT_H
#define CORE_PROTO_BT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/bonds.h"

#define PROTO_ADDR_LEN 6u
#define PROTO_SCAN_NAME_MAX 48u // 59 - addr 6 - atype 1 - class 3 - rssi 1
#define PROTO_RSSI_UNKNOWN 127

// SCAN_RESULT: [addr][atype][class u24][rssi i8][name...]. atype: bt_atype_t;
// class: Classic class of device, or LE appearance (0 = unknown).
size_t proto_scan_result_encode(const uint8_t addr[6], uint8_t atype, uint32_t cod, int8_t rssi,
                                const char *name, uint8_t *out);
// PAIRING_PASSKEY: [addr][passkey u32]
size_t proto_passkey_encode(const uint8_t addr[6], uint32_t passkey, uint8_t *out);
// PAIRING_PIN: [addr][pin ascii]
size_t proto_pin_encode(const uint8_t addr[6], const char *pin, uint8_t *out);
// DEVICE_STATE: [addr][state][status][slot, 0xFF = none]
size_t proto_device_state_encode(const uint8_t addr[6], uint8_t state, uint8_t status,
                                 uint8_t slot, uint8_t *out);

// LIST_DEVICES flags
#define PROTO_DEVICE_CONNECTED 0x01u
#define PROTO_DEVICE_REPORT_PROTOCOL 0x02u // input parsed with the device's descriptor (M6)
#define PROTO_DEVICE_CAPS_SHIFT 2u         // bits 2..6: HID_CAP_* (first 5) of that descriptor
#define PROTO_DEVICE_CAPS_MASK 0x1Fu
#define PROTO_DEVICE_CHARGING 0x80u        // battery is charging (with a known level)
// LIST_DEVICES response (v7): [total][index][addr][atype][class u24][flags][slot]
// [battery %, 0xFF unknown][battery age s u16, 0xFFFF unknown][name...]
size_t proto_device_entry_encode(uint8_t total, uint8_t index, const bond_t *b, uint8_t flags,
                                 uint8_t slot, uint8_t battery, uint16_t battery_age_s,
                                 uint8_t *out);
// BATTERY event: [addr][level %][flags: bit 0 charging]
#define PROTO_BATTERY_CHARGING 0x01u
size_t proto_battery_encode(const uint8_t addr[6], uint8_t level, bool charging, uint8_t *out);

#endif
