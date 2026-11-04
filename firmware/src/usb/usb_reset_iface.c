// picotool reset interface as a TinyUSB application class driver.
//
// Equivalent to pico-sdk's pico_stdio_usb/reset_interface.c (BSD-3-Clause,
// Copyright (c) 2021 Raspberry Pi (Trading) Ltd.), which we can't link because
// we don't use stdio over USB.
#include "usb/usb_descriptors.h"

#if BRIDGE_ENABLE_RESET_IFACE

#include "device/usbd_pvt.h"
#include "hardware/watchdog.h"
#include "pico/bootrom.h"
#include "pico/usb_reset_interface.h"
#include "tusb.h"

#define RESET_TO_FLASH_DELAY_MS 100u

static uint8_t s_itf_num;

static void resetd_init(void) {
}

static void resetd_reset(uint8_t rhport) {
    (void)rhport;
    s_itf_num = 0;
}

static uint16_t resetd_open(uint8_t rhport, tusb_desc_interface_t const *itf_desc,
                            uint16_t max_len) {
    (void)rhport;
    TU_VERIFY(itf_desc->bInterfaceClass == TUSB_CLASS_VENDOR_SPECIFIC &&
                  itf_desc->bInterfaceSubClass == RESET_INTERFACE_SUBCLASS &&
                  itf_desc->bInterfaceProtocol == RESET_INTERFACE_PROTOCOL,
              0);
    const uint16_t drv_len = sizeof(tusb_desc_interface_t);
    TU_VERIFY(max_len >= drv_len, 0);
    s_itf_num = itf_desc->bInterfaceNumber;
    return drv_len;
}

static bool resetd_control_xfer_cb(uint8_t rhport, uint8_t stage,
                                   tusb_control_request_t const *request) {
    (void)rhport;
    if (stage != CONTROL_STAGE_SETUP) return true;
    if (request->wIndex != s_itf_num) return false;

    if (request->bRequest == RESET_REQUEST_BOOTSEL) {
        // wValue bit 8: activity LED GPIO in bits 9+ (unused: the Pico 2 W
        // LED is on the CYW43). Low 7 bits: BOOTSEL interface disable mask.
        rom_reset_usb_boot_extra(-1, request->wValue & 0x7fu, false);
        // does not return
    }
    if (request->bRequest == RESET_REQUEST_FLASH) {
        watchdog_reboot(0, 0, RESET_TO_FLASH_DELAY_MS);
        return true;
    }
    return false;
}

static bool resetd_xfer_cb(uint8_t rhport, uint8_t ep_addr, xfer_result_t result,
                           uint32_t xferred_bytes) {
    (void)rhport;
    (void)ep_addr;
    (void)result;
    (void)xferred_bytes;
    return true;
}

static bool resetd_deinit(void) {
    return true;
}

static const usbd_class_driver_t k_resetd_driver = {
    .name = "RESET",
    .init = resetd_init,
    .deinit = resetd_deinit,
    .reset = resetd_reset,
    .open = resetd_open,
    .control_xfer_cb = resetd_control_xfer_cb,
    .xfer_cb = resetd_xfer_cb,
    .sof = NULL,
};

usbd_class_driver_t const *usbd_app_driver_get_cb(uint8_t *driver_count) {
    *driver_count = 1;
    return &k_resetd_driver;
}

#endif
