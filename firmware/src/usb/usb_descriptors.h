#ifndef USB_DESCRIPTORS_H
#define USB_DESCRIPTORS_H

#include "core/hid_reports.h"

#define USB_VID 0x2E8A
#ifndef BRIDGE_USB_PID
#error "BRIDGE_USB_PID must be set by the build"
#endif

// Interface numbers (SPEC §5). The boot keyboard must be interface 0; the
// picotool reset interface is last.
enum {
    USB_ITF_KEYBOARD = HID_ITF_KEYBOARD,
    USB_ITF_EXTENDED = HID_ITF_EXTENDED,
    USB_ITF_CONFIG = HID_ITF_CONFIG,
#if BRIDGE_ENABLE_RESET_IFACE
    USB_ITF_RESET,
#endif
    USB_ITF_COUNT
};

enum {
    USB_STR_LANGID = 0,
    USB_STR_MANUFACTURER,
    USB_STR_PRODUCT,
    USB_STR_SERIAL,
    USB_STR_KEYBOARD,
    USB_STR_EXTENDED,
    USB_STR_CONFIG,
    USB_STR_RESET_IFACE,
    USB_STR_COUNT
};

#endif
