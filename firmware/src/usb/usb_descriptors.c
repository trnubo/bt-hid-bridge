#include "usb/usb_descriptors.h"

#include <string.h>

#include "pico/unique_id.h"
#include "pico/usb_reset_interface.h"
#include "tusb.h"

static const tusb_desc_device_t k_device = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = 0x00, // per interface
    .bDeviceSubClass = 0x00,
    .bDeviceProtocol = 0x00,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = USB_VID,
    .idProduct = BRIDGE_USB_PID,
    .bcdDevice = 0x0001,
    .iManufacturer = USB_STR_MANUFACTURER,
    .iProduct = USB_STR_PRODUCT,
    .iSerialNumber = USB_STR_SERIAL,
    .bNumConfigurations = 1,
};

#define RESET_IFACE_DESC_LEN 9u
#define CONFIG_TOTAL_LEN \
    (TUD_CONFIG_DESC_LEN + (BRIDGE_ENABLE_RESET_IFACE ? RESET_IFACE_DESC_LEN : 0u))

static const uint8_t k_config[] = {
    TUD_CONFIG_DESCRIPTOR(1, USB_ITF_COUNT, 0, CONFIG_TOTAL_LEN, 0x00, 100),
#if BRIDGE_ENABLE_RESET_IFACE
    // Interface with no endpoints; picotool talks to it with control requests.
    RESET_IFACE_DESC_LEN, TUSB_DESC_INTERFACE, USB_ITF_RESET, 0, 0,
    TUSB_CLASS_VENDOR_SPECIFIC, RESET_INTERFACE_SUBCLASS, RESET_INTERFACE_PROTOCOL,
    USB_STR_RESET_IFACE,
#endif
};
TU_VERIFY_STATIC(sizeof(k_config) == CONFIG_TOTAL_LEN, "config descriptor length");

static const char *const k_strings[USB_STR_COUNT] = {
    [USB_STR_MANUFACTURER] = "bt-hid-bridge",
    [USB_STR_PRODUCT] = "BT HID Bridge",
    [USB_STR_SERIAL] = NULL, // filled from the flash unique ID
    [USB_STR_RESET_IFACE] = "Reset",
};

uint8_t const *tud_descriptor_device_cb(void) {
    return (uint8_t const *)&k_device;
}

uint8_t const *tud_descriptor_configuration_cb(uint8_t index) {
    (void)index;
    return k_config;
}

// String descriptor buffer: header + up to 31 UTF-16 code units.
static uint16_t s_str_buf[32];

uint16_t const *tud_descriptor_string_cb(uint8_t index, uint16_t langid) {
    (void)langid;
    size_t chars;

    if (index == USB_STR_LANGID) {
        s_str_buf[1] = 0x0409; // English (US)
        chars = 1;
    } else if (index < USB_STR_COUNT) {
        char serial[2 * PICO_UNIQUE_BOARD_ID_SIZE_BYTES + 1];
        const char *str = k_strings[index];
        if (index == USB_STR_SERIAL) {
            pico_get_unique_board_id_string(serial, sizeof serial);
            str = serial;
        }
        chars = strlen(str);
        const size_t max_chars = TU_ARRAY_SIZE(s_str_buf) - 1u;
        if (chars > max_chars) chars = max_chars;
        for (size_t i = 0; i < chars; i++) {
            s_str_buf[1u + i] = (uint8_t)str[i];
        }
    } else {
        return NULL;
    }

    s_str_buf[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2u * chars + 2u));
    return s_str_buf;
}
