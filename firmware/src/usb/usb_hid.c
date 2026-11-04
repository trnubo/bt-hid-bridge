// TinyUSB device and HID callbacks: translate into core/app calls only.
#include <string.h>

#include "app/app.h"
#include "core/hid_reports.h"
#include "core/usb_state.h"
#include "tusb.h"

void tud_mount_cb(void) {
    usb_state_on_mount(app_usb_state());
    app_on_usb_reset();
}

void tud_umount_cb(void) {
    usb_state_on_unmount(app_usb_state());
    app_on_usb_reset();
}

void tud_suspend_cb(bool remote_wakeup_en) {
    usb_state_on_suspend(app_usb_state(), remote_wakeup_en);
}

void tud_resume_cb(void) {
    usb_state_on_resume(app_usb_state());
}

void tud_hid_set_protocol_cb(uint8_t instance, uint8_t protocol) {
    (void)usb_state_on_set_protocol(app_usb_state(), instance, protocol);
}

static uint16_t input_report_size(uint8_t instance, uint8_t report_id) {
    if (instance == HID_ITF_KEYBOARD) return HID_BOOT_KBD_SIZE;
    if (instance != HID_ITF_EXTENDED) return 0;
    // TinyUSB writes the report ID itself; sizes here exclude it.
    switch (report_id) {
    case HID_REPORT_ID_KEYBOARD: return HID_NKRO_SIZE - 1u;
    case HID_REPORT_ID_CONSUMER: return HID_CONSUMER_SIZE - 1u;
    case HID_REPORT_ID_MOUSE: return HID_MOUSE_SIZE - 1u;
    default: return 0;
    }
}

// GET_REPORT(Input): an idle report until M2 tracks real key state.
// Returning 0 stalls the request (unknown report or not an input report).
uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t report_id,
                               hid_report_type_t report_type, uint8_t *buffer,
                               uint16_t reqlen) {
    if (report_type != HID_REPORT_TYPE_INPUT) return 0;
    uint16_t n = input_report_size(instance, report_id);
    if (n > reqlen) n = reqlen;
    memset(buffer, 0, n);
    return n;
}

void tud_hid_set_report_cb(uint8_t instance, uint8_t report_id,
                           hid_report_type_t report_type, uint8_t const *buffer,
                           uint16_t bufsize) {
    if (instance == HID_ITF_CONFIG) {
        app_config_rx(buffer, bufsize);
        return;
    }
    if (report_type != HID_REPORT_TYPE_OUTPUT) return;
    if (usb_state_on_led_report(app_usb_state(), instance, report_id, buffer, bufsize)) {
        app_on_leds_changed();
    }
}
