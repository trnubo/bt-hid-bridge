// LE advertising / scan response data (Core Spec Supplement, Part A): the
// fields pairing needs. Pure function over radio bytes; fuzzed.
#ifndef CORE_BT_ADV_H
#define CORE_BT_ADV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/bonds.h"

#define BT_UUID16_HID 0x1812u
// GAP appearance values (Assigned Numbers 2.6): category 0x00F = HID.
#define BT_APPEARANCE_HID_GENERIC 0x03C0u
#define BT_APPEARANCE_KEYBOARD 0x03C1u
#define BT_APPEARANCE_MOUSE 0x03C2u

// AD Flags: LE Limited / General Discoverable mode.
#define BT_AD_FLAGS_DISCOVERABLE 0x03u

typedef struct {
    bool has_flags;
    uint8_t flags;      // AD type 0x01
    bool has_hid_uuid;  // 0x1812 in a 16-bit service UUID list
    bool has_appearance;
    uint16_t appearance;
    bool has_name;
    char name[BOND_NAME_MAX + 1u]; // complete or shortened local name, cut at NUL
} bt_adv_t;

// Merges the fields found in `data` into `out` (call once per advertising
// report and once per scan response; start from a zeroed bt_adv_t). Stops at
// the first malformed structure, keeping what came before. Returns false if
// the data was malformed.
bool bt_adv_parse(const uint8_t *data, size_t len, bt_adv_t *out);

// Appearance category 0x00F (HID): keyboards, mice, gamepads, ...
bool bt_appearance_is_hid(uint16_t appearance);

// A scan result is offered for pairing if it advertises the HID service, or
// (when the service list didn't fit in the advertisement) a HID appearance.
bool bt_adv_is_hid(const bt_adv_t *adv);

// In pairing mode (Limited or General Discoverable flag). A bonded device
// advertising to reconnect usually isn't.
bool bt_adv_is_discoverable(const bt_adv_t *adv);

#endif
