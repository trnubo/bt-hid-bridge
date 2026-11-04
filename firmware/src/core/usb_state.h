// Host-facing USB state: mount/suspend, wakeup permission, protocol per HID
// interface and the lock-key LED state the host last sent.
#ifndef CORE_USB_STATE_H
#define CORE_USB_STATE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define USB_PROTOCOL_BOOT 0u
#define USB_PROTOCOL_REPORT 1u

// HID interfaces whose protocol/LEDs we track (0 = boot kbd, 1 = extended).
#define USB_KBD_IFACES 2u

#define USB_LED_MASK 0x1Fu // Num, Caps, Scroll, Compose, Kana

typedef struct {
    bool mounted;
    bool suspended;
    bool remote_wakeup_en;
    uint8_t protocol[USB_KBD_IFACES];
    uint8_t leds;
} usb_state_t;

void usb_state_init(usb_state_t *u);
void usb_state_on_mount(usb_state_t *u);
void usb_state_on_unmount(usb_state_t *u);
void usb_state_on_suspend(usb_state_t *u, bool remote_wakeup_en);
void usb_state_on_resume(usb_state_t *u);

// Returns false for an invalid interface or protocol value (ignored).
bool usb_state_on_set_protocol(usb_state_t *u, uint8_t iface, uint8_t protocol);

// LED output report from interface 0 (report_id 0) or 1 (report_id 1),
// report ID already stripped. Returns true if the LED state changed.
bool usb_state_on_led_report(usb_state_t *u, uint8_t iface, uint8_t report_id,
                             const uint8_t *buf, size_t len);

#endif
