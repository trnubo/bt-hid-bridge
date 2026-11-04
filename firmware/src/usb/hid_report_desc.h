// HID report descriptors for interfaces 0..2. Plain bytes with no SDK or
// TinyUSB includes, so tests/tools/dump_report_desc can print them for the
// hid-decode check.
#ifndef USB_HID_REPORT_DESC_H
#define USB_HID_REPORT_DESC_H

#include <stddef.h>
#include <stdint.h>

#include "core/hid_reports.h"

// Lengths are needed as constants in the configuration descriptor;
// hid_report_desc.c asserts they match.
#define HID_DESC_KEYBOARD_LEN 65u
#define HID_DESC_EXTENDED_LEN 145u
#define HID_DESC_CONFIG_LEN 25u

typedef struct {
    const uint8_t *data;
    size_t len;
} hid_report_desc_t;

extern const hid_report_desc_t hid_report_descs[HID_ITF_COUNT];

#endif
