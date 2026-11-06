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
// Magic Mouse 2 multitouch (low nibble of the entry's mm byte); bit 7: reports
// in multitouch format are arriving.
#define PROTO_MM_NONE 0u     // not a Magic Mouse 2, or not connected
#define PROTO_MM_ENABLING 1u // enable sent or about to be
#define PROTO_MM_ON 2u       // the mouse accepted it
#define PROTO_MM_REFUSED 3u  // refused twice: points and clicks only
#define PROTO_MM_NOT_SENT 4u // control channel stayed busy
#define PROTO_MM_OFF 5u      // settings 9 and 10 are both 0
#define PROTO_MM_REPORTS 0x80u

typedef struct {
    uint8_t flags;          // PROTO_DEVICE_*
    uint8_t slot;           // 0xFF = none
    uint8_t battery;        // %, 0xFF unknown
    uint16_t battery_age_s; // 0xFFFF unknown
    uint8_t security;       // LINK_SEC_* (core/link_sec.h)
    uint8_t key_size;       // bytes, 0 = unknown
    uint8_t mm;             // PROTO_MM_*
} proto_device_info_t;

// LIST_DEVICES response (v10): [total][index][addr][atype][class u24][flags]
// [slot][battery][battery age u16][security][key size][mm][name...]
size_t proto_device_entry_encode(uint8_t total, uint8_t index, const bond_t *b,
                                 const proto_device_info_t *info, uint8_t *out);
// BATTERY event: [addr][level %][flags: bit 0 charging]
#define PROTO_BATTERY_CHARGING 0x01u
size_t proto_battery_encode(const uint8_t addr[6], uint8_t level, bool charging, uint8_t *out);

#endif
