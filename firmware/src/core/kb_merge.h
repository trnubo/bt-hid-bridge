// Merging every device into the one keyboard / consumer / mouse-button state
// the host sees (SPEC §5.3), and encoding the keyboard reports.
#ifndef CORE_KB_MERGE_H
#define CORE_KB_MERGE_H

#include <stdbool.h>
#include <stdint.h>

#include "core/devices.h"
#include "core/hid_reports.h"

typedef struct {
    uint8_t mods;
    uint8_t keys[KB_BITMAP_BYTES];
    uint16_t consumer;
    uint8_t mouse_buttons;
} merged_t;

// OR of modifiers, keys and mouse buttons over all devices (suppressed keys
// excluded); consumer = the most recently pressed usage still held.
void merge_devices(const devices_t *t, merged_t *out);

// Boot report [mods][0][k1..k6]. More than six keys -> ErrorRollOver (0x01)
// in all six slots.
void merge_boot_report(const merged_t *m, uint8_t out[HID_BOOT_KBD_SIZE]);

// NKRO report body (without report ID): [mods][bitmap 0x00..0x7F]. Returns
// false if a pressed key above 0x7F had to be left out.
bool merge_nkro_report(const merged_t *m, uint8_t out[HID_NKRO_SIZE - 1u]);

#endif
