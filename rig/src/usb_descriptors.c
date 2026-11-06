// USB descriptors: one CDC-ACM interface. The host tool finds the rig by its
// product string (tools/latency).
#include <string.h>

#include "pico/unique_id.h"
#include "tusb.h"

#define RIG_VID 0x2E8A // Raspberry Pi
#define RIG_PID 0x000A // pico-sdk's CDC stdio PID: what a Pico serial port normally is

static const tusb_desc_device_t k_device = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0200,
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = RIG_VID,
    .idProduct = RIG_PID,
    .bcdDevice = 0x0100,
    .iManufacturer = 1,
    .iProduct = 2,
    .iSerialNumber = 3,
    .bNumConfigurations = 1,
};

const uint8_t *tud_descriptor_device_cb(void) {
    return (const uint8_t *)&k_device;
}

enum { ITF_CDC = 0, ITF_CDC_DATA, ITF_COUNT };
#define EP_CDC_NOTIF 0x81
#define EP_CDC_OUT 0x02
#define EP_CDC_IN 0x82
#define CONFIG_LEN (TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN)

static const uint8_t k_config[] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_COUNT, 0, CONFIG_LEN, 0, 100),
    TUD_CDC_DESCRIPTOR(ITF_CDC, 4, EP_CDC_NOTIF, 8, EP_CDC_OUT, EP_CDC_IN, 64),
};

const uint8_t *tud_descriptor_configuration_cb(uint8_t index) {
    (void)index;
    return k_config;
}

static const char *const k_strings[] = {
    NULL, // 0: language, handled below
    "bt-hid-bridge project",
    "Latency rig",
    NULL, // 3: serial, the board's unique id
    "Latency rig control",
};

static uint16_t s_str[33];

const uint16_t *tud_descriptor_string_cb(uint8_t index, uint16_t langid) {
    (void)langid;
    char serial[2 * PICO_UNIQUE_BOARD_ID_SIZE_BYTES + 1];
    const char *text;
    size_t n;
    if (index == 0) {
        s_str[1] = 0x0409;
        n = 1;
    } else {
        if (index >= sizeof k_strings / sizeof k_strings[0]) return NULL;
        if (index == 3) {
            pico_get_unique_board_id_string(serial, sizeof serial);
            text = serial;
        } else {
            text = k_strings[index];
        }
        n = strlen(text);
        if (n > 32) n = 32;
        for (size_t i = 0; i < n; i++) s_str[1 + i] = (uint8_t)text[i];
    }
    s_str[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2 * n + 2));
    return s_str;
}
