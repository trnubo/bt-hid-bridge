#ifndef USB_USB_HID_H
#define USB_USB_HID_H

#include "core/hub.h"

// Sends whatever reports the hub has due on interfaces 0 and 1.
void usb_hid_task(hub_t *hub);

#endif
