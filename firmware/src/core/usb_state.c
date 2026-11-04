#include "core/usb_state.h"

#include <string.h>

#include "core/hid_reports.h"

static void reset_protocols(usb_state_t *u) {
    for (size_t i = 0; i < USB_KBD_IFACES; i++) {
        u->protocol[i] = USB_PROTOCOL_REPORT;
    }
}

void usb_state_init(usb_state_t *u) {
    memset(u, 0, sizeof *u);
    reset_protocols(u);
}

// Bus reset or (re-)enumeration: protocol returns to report mode (§5.2).
// The LED state is kept: the host re-sends it, and keyboards keep theirs.
void usb_state_on_mount(usb_state_t *u) {
    u->mounted = true;
    u->suspended = false;
    u->remote_wakeup_en = false;
    reset_protocols(u);
}

void usb_state_on_unmount(usb_state_t *u) {
    u->mounted = false;
    u->suspended = false;
    u->remote_wakeup_en = false;
    reset_protocols(u);
}

void usb_state_on_suspend(usb_state_t *u, bool remote_wakeup_en) {
    u->suspended = true;
    u->remote_wakeup_en = remote_wakeup_en;
}

void usb_state_on_resume(usb_state_t *u) {
    u->suspended = false;
}

bool usb_state_on_set_protocol(usb_state_t *u, uint8_t iface, uint8_t protocol) {
    if (iface >= USB_KBD_IFACES) return false;
    if (protocol != USB_PROTOCOL_BOOT && protocol != USB_PROTOCOL_REPORT) return false;
    u->protocol[iface] = protocol;
    return true;
}

bool usb_state_on_led_report(usb_state_t *u, uint8_t iface, uint8_t report_id,
                             const uint8_t *buf, size_t len) {
    if (len < 1u) return false;
    if (iface == HID_ITF_KEYBOARD && report_id != 0u) return false;
    if (iface == HID_ITF_EXTENDED && report_id != HID_REPORT_ID_KEYBOARD) return false;
    if (iface != HID_ITF_KEYBOARD && iface != HID_ITF_EXTENDED) return false;

    uint8_t leds = buf[0] & USB_LED_MASK;
    if (leds == u->leds) return false;
    u->leds = leds;
    return true;
}
