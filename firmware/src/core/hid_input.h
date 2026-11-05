// Decoding one input report with a parsed layout (core/hid_desc.h). Pure and
// fuzzed: the report comes from the radio.
#ifndef CORE_HID_INPUT_H
#define CORE_HID_INPUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/hid_desc.h"

#define HID_INPUT_KEYS_MAX 32u // pressed keys kept per report (NKRO bitmaps)

// Which parts the report carried. Parts it didn't carry are left alone by
// the caller (devices often split keyboard, consumer and mouse over report IDs).
#define HID_IN_KEYBOARD 0x01u
#define HID_IN_CONSUMER 0x02u
#define HID_IN_MOUSE 0x04u
#define HID_IN_BATTERY 0x08u // battery level and/or charging state

typedef struct {
    uint8_t parts;
    // Keyboard: modifier bits, other pressed usages (0x04..0xFF, no
    // modifiers), rollover (an error usage: keep the previous keys).
    uint8_t mods;
    uint8_t keys[HID_INPUT_KEYS_MAX];
    uint8_t n_keys;
    bool rollover;
    bool fn; // Apple Fn held
    // Consumer: first pressed usage, 0 = none.
    uint16_t consumer;
    // Mouse. Devices may split buttons and motion over two reports (Dell
    // Mouse): has_buttons says whether `buttons` is this report's to set.
    bool has_buttons;
    uint8_t buttons;
    int16_t dx, dy;
    int8_t wheel, pan;
    // Battery: percent (BATTERY_UNKNOWN if the report had no level field).
    uint8_t battery;
    bool charging;
} hid_input_t;

// Decodes `body` (the report without its ID byte) of report `report_id` from
// HID service `service` (0 for Classic). Fields that run past `len` read as
// zero. Returns false (out->parts 0) if the layout has nothing for this report.
bool hid_input_decode(const hid_layout_t *l, uint8_t service, uint8_t report_id,
                      const uint8_t *body, size_t len, hid_input_t *out);

// Reads `size` bits (1..32) at bit `offset`, little-endian as HID packs them;
// bits past `len` bytes read as zero. Sign-extends when `is_signed`.
int32_t hid_bits(const uint8_t *body, size_t len, uint32_t offset, uint8_t size, bool is_signed);

#endif
