// HID report descriptor parser (SPEC §6.3, M6): reduces a Bluetooth device's
// report descriptor (Classic SDP) or report map (BLE) to the few input fields
// the bridge translates: keyboard keys, consumer keys, mouse buttons and
// motion, Apple's Fn key, and the keyboard LED output report.
//
// Pure, bounded and fuzzed: the descriptor comes from the radio. Anything the
// parser doesn't use (vendor pages, features, absolute pointers, joysticks)
// only advances the report's bit offset.
#ifndef CORE_HID_DESC_H
#define CORE_HID_DESC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HID_FIELDS_MAX 40u
// A report is at most this long (bits past it are never read).
#define HID_REPORT_BITS_MAX 512u

typedef enum {
    HID_F_KEY_BITS = 1,  // keyboard page, 1-bit variables: usage..usage+count-1
    HID_F_KEY_ARRAY,     // keyboard page array: value v -> usage + (v - lmin)
    HID_F_CONSUMER_BIT,  // consumer page, one 1-bit variable (count 1)
    HID_F_CONSUMER_ARRAY,
    HID_F_BUTTONS,       // button page 1-bit variables, first button = usage
    HID_F_X,             // relative axes in a mouse/pointer collection
    HID_F_Y,
    HID_F_WHEEL,
    HID_F_PAN,           // consumer AC Pan
    HID_F_APPLE_FN,      // Apple's Fn key (vendor page 0xFF01/0x00FF/0xFF00, usage 0x03)
    HID_F_BATTERY_PCT,   // Battery System 0x85:0x65 Absolute State Of Charge (percent)
    HID_F_BATTERY_SCALED, // Generic Device Controls 0x06:0x20 Battery Strength (logical range)
    HID_F_CHARGING,      // Battery System 0x85:0x44 Charging (1 bit)
} hid_field_kind_t;

typedef struct {
    uint8_t kind;      // hid_field_kind_t
    uint8_t service;   // BLE HID service index (0 for Classic)
    uint8_t report_id; // 0 = the descriptor has no report IDs
    uint8_t size;      // bits per element, 1..32
    uint8_t count;     // elements
    bool is_signed;    // logical minimum < 0
    uint16_t offset;   // bit offset in the report body (after the ID byte)
    uint16_t usage;    // first usage (bits, buttons) or usage minimum (arrays)
    int32_t lmin, lmax;
} hid_field_t;

// What a layout can deliver (LIST_DEVICES, logs).
#define HID_CAP_KEYBOARD 0x01u
#define HID_CAP_CONSUMER 0x02u
#define HID_CAP_MOUSE 0x04u  // buttons and X/Y
#define HID_CAP_APPLE_FN 0x08u
#define HID_CAP_LEDS 0x10u
#define HID_CAP_BATTERY 0x20u

typedef struct {
    hid_field_t field[HID_FIELDS_MAX];
    uint8_t n_fields;
    uint8_t caps;
    bool uses_ids;         // reports start with a report ID byte
    uint8_t fields_lost;   // usable fields that didn't fit (diagnostics)
    // Apple's vendor feature report (ID 0x55, page 0xFF02 usage 0x55): part of
    // the Magic Mouse 2 fingerprint (core/magic_mouse.h).
    bool apple_cfg_feature;
    // Keyboard LED output report: LED usage n (1 Num Lock .. 5 Kana) is bit
    // led_offset + n - led_first of a body of led_bytes bytes.
    uint8_t led_service;
    uint8_t led_report_id;
    uint8_t led_bytes;
    uint8_t led_first;     // first LED usage present (1 = Num Lock), 0 = none
    uint8_t led_count;     // consecutive LED usages from led_first
    uint16_t led_offset;   // bit of LED usage led_first
} hid_layout_t;

void hid_layout_init(hid_layout_t *l);

typedef enum {
    HID_DESC_OK = 0,
    HID_DESC_TRUNCATED,   // an item runs past the end
    HID_DESC_BAD_ITEM,    // push/pop or collection stack over/underflow
} hid_desc_status_t;

// Adds the fields of one descriptor (one BLE HID service) to `l`. On an error
// the fields found so far are kept, so a caller can still decide to use them;
// callers in this firmware treat any error as "unusable, fall back to boot".
hid_desc_status_t hid_desc_parse(hid_layout_t *l, uint8_t service, const uint8_t *d, size_t len);

// A layout worth using instead of boot protocol: keyboard keys, consumer
// keys or a mouse.
bool hid_layout_usable(const hid_layout_t *l);

// Report carrying the battery level, for a GET_REPORT; false if none.
bool hid_layout_battery_report(const hid_layout_t *l, uint8_t *report_id);

#endif
