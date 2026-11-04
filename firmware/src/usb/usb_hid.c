// TinyUSB device and HID callbacks: translate into core/app calls only.
#include "usb/usb_hid.h"

#include <string.h>

#include "app/app.h"
#include "core/hid_reports.h"
#include "tusb.h"

void tud_mount_cb(void) {
    hub_usb_mount(app_hub());
    app_on_usb_reset();
}

void tud_umount_cb(void) {
    hub_usb_unmount(app_hub());
    app_on_usb_reset();
}

void tud_suspend_cb(bool remote_wakeup_en) {
    hub_usb_suspend(app_hub(), remote_wakeup_en);
    LOG_INFO("usb suspended, remote wakeup %s", remote_wakeup_en ? "enabled" : "disabled");
}

void tud_resume_cb(void) {
    hub_usb_resume(app_hub());
    LOG_INFO("usb resumed");
}

void tud_hid_set_protocol_cb(uint8_t instance, uint8_t protocol) {
    hub_usb_set_protocol(app_hub(), instance, protocol);
    LOG_INFO("if%u protocol %s", instance, protocol == 0 ? "boot" : "report");
}

// GET_REPORT(Input): the current state. Returning 0 stalls the request.
uint16_t tud_hid_get_report_cb(uint8_t instance, uint8_t report_id,
                               hid_report_type_t report_type, uint8_t *buffer,
                               uint16_t reqlen) {
    if (report_type != HID_REPORT_TYPE_INPUT) return 0;
    uint8_t body[HID_REPORT_BODY_MAX];
    uint16_t n = hub_get_report(app_hub(), instance, report_id, body);
    if (n > reqlen) n = reqlen;
    memcpy(buffer, body, n);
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
    hub_usb_led_report(app_hub(), instance, report_id, buffer, bufsize);
}

static void send_due(hub_t *hub, uint8_t iface) {
    hid_report_t rep;
    if (!tud_hid_n_ready(iface) || !hub_next_report(hub, iface, &rep)) return;
    if (tud_hid_n_report(iface, rep.report_id, rep.data, rep.len)) {
        hub_report_sent(hub, &rep);
    }
}

void usb_hid_task(hub_t *hub) {
    send_due(hub, HID_ITF_KEYBOARD);
    send_due(hub, HID_ITF_EXTENDED);
}
