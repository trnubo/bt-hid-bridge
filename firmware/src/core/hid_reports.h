// USB HID interface numbers, report IDs and report sizes (SPEC §5, §5.1).
#ifndef CORE_HID_REPORTS_H
#define CORE_HID_REPORTS_H

// HID interfaces, in descriptor order. HID instance == interface number.
#define HID_ITF_KEYBOARD 0u // boot keyboard, no report IDs
#define HID_ITF_EXTENDED 1u // NKRO, consumer, mouse (report IDs)
#define HID_ITF_CONFIG 2u   // vendor config channel
#define HID_ITF_COUNT 3u

// Interface 1 report IDs
#define HID_REPORT_ID_KEYBOARD 1u
#define HID_REPORT_ID_CONSUMER 2u
#define HID_REPORT_ID_MOUSE 3u

// Input report sizes, including the report ID byte where there is one.
#define HID_BOOT_KBD_SIZE 8u   // mods, reserved, k1..k6
#define HID_NKRO_BITMAP_SIZE 16u // usages 0x00..0x7F
#define HID_NKRO_SIZE (2u + HID_NKRO_BITMAP_SIZE) // id, mods, bitmap
#define HID_CONSUMER_SIZE 3u   // id, usage lo, usage hi
#define HID_MOUSE_SIZE 8u      // id, buttons, x lo/hi, y lo/hi, wheel, pan

#define HID_CONFIG_REPORT_SIZE 64u

// Endpoint sizes
#define HID_KBD_EP_SIZE 8u
#define HID_EXT_EP_SIZE 32u
#define HID_CONFIG_EP_SIZE 64u

#endif
