#ifndef USB_DESCRIPTORS_H
#define USB_DESCRIPTORS_H

#define USB_VID 0x2E8A
#ifndef BRIDGE_USB_PID
#error "BRIDGE_USB_PID must be set by the build"
#endif

// Interface numbers. M1 adds the HID interfaces (0..2) and moves the reset
// interface to the end (index 3).
enum {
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
    USB_STR_RESET_IFACE,
    USB_STR_COUNT
};

#endif
