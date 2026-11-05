// A Bluetooth device in report protocol (M6): its parsed layout plus the
// state that spans reports, feeding the hub.
//
// Devices often describe their keyboard in more than one report (e.g. a 6KRO
// report and an NKRO bitmap, or several consumer reports); each report only
// says what *its* keys are doing. The device's keyboard is the OR of the
// latest state of each keyboard report, as Linux treats them, so a report
// for one ID never releases keys held in another.
#ifndef CORE_HID_DEV_H
#define CORE_HID_DEV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/apple_fn.h"
#include "core/devices.h"
#include "core/hid_desc.h"
#include "core/hub.h"

#define HID_DEV_SNAPS 3u // keyboard / consumer reports tracked per device

typedef struct {
    bool used;
    uint8_t service, report_id;
    uint8_t mods;
    bool fn;
    uint8_t keys[KB_BITMAP_BYTES]; // bitmap of usages 0x00..0xFF
} hid_kb_snap_t;

typedef struct {
    bool used;
    uint8_t service, report_id;
    uint16_t usage;
} hid_consumer_snap_t;

typedef struct {
    hid_layout_t layout;
    hid_kb_snap_t kb[HID_DEV_SNAPS];
    hid_consumer_snap_t consumer[HID_DEV_SNAPS];
    apple_fn_t fn;
    uint8_t buttons; // last reported mouse buttons (motion reports may not carry them)
} hid_dev_t;

void hid_dev_init(hid_dev_t *d); // empty layout

// Decodes one input report (`body` without the ID byte) and applies it to
// hub device `slot`. Returns false, and counts it ignored, when the layout
// has nothing for this report.
bool hid_dev_report(hid_dev_t *d, hub_t *h, uint8_t slot, uint8_t service, uint8_t report_id,
                    const uint8_t *body, size_t len, uint32_t now_ms);

// Builds the LED output report body for host LED bits `leds` (bit 0 Num
// Lock .. bit 4 Kana). Returns the body length, 0 if the device has no LEDs.
size_t hid_dev_led_report(const hid_dev_t *d, uint8_t leds, uint8_t *out, size_t cap);

#endif
