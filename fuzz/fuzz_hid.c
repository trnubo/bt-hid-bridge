// libFuzzer harness: report descriptors and report-protocol input (M6), both
// from the radio, and Magic Mouse touch records (M9).
// Input: [flags][desc_len u16 LE][descriptor][reports...],
// reports as [service][id][len][body]. The decoded state goes through the
// hub to USB reports, and the LED output report is built.
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "core/hid_dev.h"
#include "core/hid_input.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (size < 3) return 0;
    static settings_t settings;
    static hub_t hub;
    static hid_dev_t dev;
    uint8_t flags = data[0];
    settings_defaults(&settings);
    settings.apple_fn_mode = (uint8_t)(data[0] % 3u);
    settings.magic_mouse_scroll = (uint8_t)((data[0] >> 1) & 0x3Fu);
    settings.magic_mouse_middle = (uint8_t)((data[0] >> 6) & 1u);
    hub_init(&hub, &settings, NULL);
    hub_usb_mount(&hub);
    if (data[0] & 0x80u) hub_usb_suspend(&hub, true);
    int slot = hub_connect(&hub, DEV_KIND_BLE);
    hid_dev_init(&dev);

    size_t desc_len = (size_t)data[1] | ((size_t)data[2] << 8);
    data += 3;
    size -= 3;
    if (desc_len > size) desc_len = size;
    // Two services sometimes, as BLE devices with several HID services.
    size_t split = desc_len > 1 && (data[0] & 1u) ? desc_len / 2 : desc_len;
    (void)hid_desc_parse(&dev.layout, 0, data, split);
    (void)hid_desc_parse(&dev.layout, 1, data + split, desc_len - split);
    if (dev.layout.n_fields > HID_FIELDS_MAX) __builtin_trap();
    dev.mm.active = mm_detect(&dev.layout) || (flags & 0x01u) != 0u;
    data += desc_len;
    size -= desc_len;

    uint8_t led[16];
    size_t n = hid_dev_led_report(&dev, (uint8_t)(size & 0x1Fu), led, sizeof led);
    if (n > sizeof led) __builtin_trap();

    while (size >= 3) {
        size_t len = data[2] < size - 3 ? data[2] : size - 3;
        (void)hid_dev_report(&dev, &hub, (uint8_t)slot, (uint8_t)(data[0] & 1u), data[1], data + 3,
                             len, 0);
        data += 3 + len;
        size -= 3 + len;
        hid_report_t rep;
        if (size & 1u) {
            while (hub_next_report(&hub, 1, &rep)) hub_report_sent(&hub, &rep);
        }
    }
    hub_disconnect(&hub, (uint8_t)slot);
    hid_report_t rep;
    int guard = 0;
    while (hub_next_report(&hub, 1, &rep) || hub_next_report(&hub, 0, &rep)) {
        hub_report_sent(&hub, &rep);
        if (++guard > 64) __builtin_trap(); // queue must drain
    }
    return 0;
}
