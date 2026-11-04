#include "core/router.h"

#include <string.h>

#define MOUSE_BODY_SIZE (HID_MOUSE_SIZE - 1u)
#define CONSUMER_BODY_SIZE (HID_CONSUMER_SIZE - 1u)
#define NKRO_BODY_SIZE (HID_NKRO_SIZE - 1u)

void router_init(router_t *r) {
    memset(r, 0, sizeof *r);
}

void router_host_reset(router_t *r) {
    router_init(r);
}

void router_resend(router_t *r, bool boot_route) {
    r->force[CH_BOOT_KBD] = boot_route;
    r->force[CH_NKRO] = !boot_route;
    r->force[CH_CONSUMER] = true;
    r->force[CH_MOUSE] = true;
}

static int32_t clamp(int32_t v, int32_t limit) {
    return v > limit ? limit : (v < -limit ? -limit : v);
}

void router_add_motion(router_t *r, int32_t dx, int32_t dy, int32_t wheel, int32_t pan) {
    // Bounded so a flood of motion while the endpoint is busy can't overflow.
    const int32_t cap = 1 << 20;
    r->dx = clamp(r->dx + dx, cap);
    r->dy = clamp(r->dy + dy, cap);
    r->wheel = clamp(r->wheel + wheel, cap);
    r->pan = clamp(r->pan + pan, cap);
}

void router_drop_motion(router_t *r) {
    r->dx = r->dy = r->wheel = r->pan = 0;
}

static void begin(hid_report_t *out, uint8_t iface, uint8_t id, report_ch_t ch, uint8_t len) {
    memset(out, 0, sizeof *out);
    out->iface = iface;
    out->report_id = id;
    out->channel = (uint8_t)ch;
    out->len = len;
}

static bool next_mouse(const router_t *r, const merged_t *m, hid_report_t *out) {
    bool moved = r->dx != 0 || r->dy != 0 || r->wheel != 0 || r->pan != 0;
    if (!moved && m->mouse_buttons == r->sent_buttons && !r->force[CH_MOUSE]) return false;
    begin(out, HID_ITF_EXTENDED, HID_REPORT_ID_MOUSE, CH_MOUSE, MOUSE_BODY_SIZE);
    out->dx = clamp(r->dx, 32767);
    out->dy = clamp(r->dy, 32767);
    out->wheel = clamp(r->wheel, 127);
    out->pan = clamp(r->pan, 127);
    out->data[0] = m->mouse_buttons;
    out->data[1] = (uint8_t)(out->dx & 0xFF);
    out->data[2] = (uint8_t)((out->dx >> 8) & 0xFF);
    out->data[3] = (uint8_t)(out->dy & 0xFF);
    out->data[4] = (uint8_t)((out->dy >> 8) & 0xFF);
    out->data[5] = (uint8_t)(out->wheel & 0xFF);
    out->data[6] = (uint8_t)(out->pan & 0xFF);
    return true;
}

static uint8_t keyboard_body(const merged_t *m, bool active, report_ch_t ch, uint8_t *out) {
    static const merged_t released = {0};
    const merged_t *src = active ? m : &released;
    if (ch == CH_BOOT_KBD) {
        merge_boot_report(src, out);
        return HID_BOOT_KBD_SIZE;
    }
    (void)merge_nkro_report(src, out); // keys > 0x7F are counted at ingest (hub)
    return NKRO_BODY_SIZE;
}

bool router_next(const router_t *r, const merged_t *m, bool boot_route, uint8_t iface,
                 hid_report_t *out) {
    if (iface == HID_ITF_KEYBOARD) {
        begin(out, iface, 0, CH_BOOT_KBD, HID_BOOT_KBD_SIZE);
        keyboard_body(m, boot_route, CH_BOOT_KBD, out->data);
        return r->force[CH_BOOT_KBD] || memcmp(out->data, r->sent_boot, HID_BOOT_KBD_SIZE) != 0;
    }
    if (iface != HID_ITF_EXTENDED) return false;

    begin(out, iface, HID_REPORT_ID_KEYBOARD, CH_NKRO, NKRO_BODY_SIZE);
    keyboard_body(m, !boot_route, CH_NKRO, out->data);
    if (r->force[CH_NKRO] || memcmp(out->data, r->sent_nkro, NKRO_BODY_SIZE) != 0) return true;

    if (r->force[CH_CONSUMER] || m->consumer != r->sent_consumer) {
        begin(out, iface, HID_REPORT_ID_CONSUMER, CH_CONSUMER, CONSUMER_BODY_SIZE);
        out->data[0] = (uint8_t)(m->consumer & 0xFF);
        out->data[1] = (uint8_t)(m->consumer >> 8);
        return true;
    }
    return next_mouse(r, m, out);
}

void router_sent(router_t *r, const hid_report_t *rep) {
    r->force[rep->channel] = false;
    switch (rep->channel) {
    case CH_BOOT_KBD: memcpy(r->sent_boot, rep->data, HID_BOOT_KBD_SIZE); break;
    case CH_NKRO: memcpy(r->sent_nkro, rep->data, NKRO_BODY_SIZE); break;
    case CH_CONSUMER: r->sent_consumer = (uint16_t)(rep->data[0] | (rep->data[1] << 8)); break;
    case CH_MOUSE:
        r->sent_buttons = rep->data[0];
        r->dx -= rep->dx;
        r->dy -= rep->dy;
        r->wheel -= rep->wheel;
        r->pan -= rep->pan;
        break;
    default: break;
    }
}

uint8_t router_current(const merged_t *m, bool boot_route, uint8_t iface, uint8_t report_id,
                       uint8_t *out) {
    if (iface == HID_ITF_KEYBOARD && report_id == 0) {
        return keyboard_body(m, boot_route, CH_BOOT_KBD, out);
    }
    if (iface != HID_ITF_EXTENDED) return 0;
    switch (report_id) {
    case HID_REPORT_ID_KEYBOARD: return keyboard_body(m, !boot_route, CH_NKRO, out);
    case HID_REPORT_ID_CONSUMER:
        out[0] = (uint8_t)(m->consumer & 0xFF);
        out[1] = (uint8_t)(m->consumer >> 8);
        return CONSUMER_BODY_SIZE;
    case HID_REPORT_ID_MOUSE:
        memset(out, 0, MOUSE_BODY_SIZE);
        out[0] = m->mouse_buttons;
        return MOUSE_BODY_SIZE;
    default: return 0;
    }
}
