#include "core/hub.h"

#include <string.h>

void hub_init(hub_t *h, const settings_t *settings, const hub_io_t *io) {
    memset(h, 0, sizeof *h);
    devices_init(&h->devices);
    usb_state_init(&h->usb);
    router_init(&h->router);
    h->settings = settings;
    if (io != NULL) h->io = *io;
}

static void remerge(hub_t *h) {
    merge_devices(&h->devices, &h->merged);
}

// A press while the host is suspended: ask it to wake (if it allowed us to),
// at most once per HUB_WAKEUP_RETRY_MS. The press itself is suppressed by
// the caller so it never types.
static void maybe_wakeup(hub_t *h, uint32_t now_ms) {
    if (!h->usb.suspended || !h->usb.remote_wakeup_en) return;
    if (h->wakeup_requested && now_ms - h->wakeup_at_ms < HUB_WAKEUP_RETRY_MS) return;
    h->wakeup_requested = true;
    h->wakeup_at_ms = now_ms;
    h->counters.wakeups++;
    if (h->io.remote_wakeup != NULL) h->io.remote_wakeup();
}

static device_t *accept(hub_t *h, uint8_t id) {
    device_t *d = devices_get(&h->devices, id);
    if (d == NULL) {
        h->counters.reports_dropped++;
        return NULL;
    }
    h->counters.reports_in++;
    return d;
}

int hub_connect(hub_t *h, dev_kind_t kind) {
    int id = devices_alloc(&h->devices, kind);
    if (id >= 0) leds_on_connect(&h->devices, (uint8_t)id, h->usb.leds, h->io.set_device_leds);
    return id;
}

// Stuck-key prevention (SPEC §5.4): the device's keys vanish from the merge,
// so the next report releases them.
bool hub_disconnect(hub_t *h, uint8_t id) {
    if (!devices_free(&h->devices, id)) return false;
    remerge(h);
    return true;
}

// The NKRO report covers usages 0x00..0x7F only (SPEC §5.1); higher keys
// (e.g. JIS International/Lang) can't reach the host on that route.
static bool nkro_unrepresentable(const uint8_t *keys, size_t n) {
    for (size_t i = 0; i < n; i++) {
        if (keys[i] > 0x7Fu && (keys[i] < 0xE0u || keys[i] > 0xE7u)) return true;
    }
    return false;
}

bool hub_keyboard(hub_t *h, uint8_t id, uint8_t mods, const uint8_t *keys, size_t n,
                  uint32_t now_ms) {
    device_t *d = accept(h, id);
    if (d == NULL) return false;
    if (!hub_boot_route(h) && nkro_unrepresentable(keys, n)) h->counters.reports_dropped++;
    if (device_keyboard(d, mods, keys, n, h->usb.suspended)) maybe_wakeup(h, now_ms);
    remerge(h);
    return true;
}

bool hub_consumer(hub_t *h, uint8_t id, uint16_t usage, uint32_t now_ms) {
    device_t *d = accept(h, id);
    if (d == NULL) return false;
    if (device_consumer(&h->devices, d, usage, h->usb.suspended)) maybe_wakeup(h, now_ms);
    remerge(h);
    return true;
}

// Mice don't wake the host. While suspended, motion is discarded and only
// button releases are taken, so nothing clicks on resume.
bool hub_mouse(hub_t *h, uint8_t id, uint8_t buttons, int16_t dx, int16_t dy, int8_t wheel,
               int8_t pan) {
    device_t *d = accept(h, id);
    if (d == NULL) return false;
    if (h->usb.suspended || !h->usb.mounted) {
        d->mouse_buttons &= buttons;
    } else {
        d->mouse_buttons = buttons;
        router_add_motion(&h->router, dx, dy, wheel, pan);
    }
    remerge(h);
    return true;
}

void hub_usb_mount(hub_t *h) {
    usb_state_on_mount(&h->usb);
    router_host_reset(&h->router);
    h->wakeup_requested = false;
}

void hub_usb_unmount(hub_t *h) {
    usb_state_on_unmount(&h->usb);
    router_host_reset(&h->router);
    h->wakeup_requested = false;
}

void hub_usb_suspend(hub_t *h, bool remote_wakeup_en) {
    usb_state_on_suspend(&h->usb, remote_wakeup_en);
    h->wakeup_requested = false;
}

void hub_usb_resume(hub_t *h) {
    usb_state_on_resume(&h->usb);
    router_drop_motion(&h->router);
    router_resend(&h->router, hub_boot_route(h));
    h->wakeup_requested = false;
}

void hub_usb_set_protocol(hub_t *h, uint8_t iface, uint8_t protocol) {
    if (usb_state_on_set_protocol(&h->usb, iface, protocol) &&
        iface == HID_ITF_KEYBOARD && protocol == USB_PROTOCOL_BOOT) {
        h->counters.boot_protocol_sets++;
    }
}

void hub_usb_led_report(hub_t *h, uint8_t iface, uint8_t report_id, const uint8_t *buf,
                        size_t len) {
    if (usb_state_on_led_report(&h->usb, iface, report_id, buf, len)) {
        leds_fan_out(&h->devices, h->usb.leds, h->io.set_device_leds);
    }
}

bool hub_boot_route(const hub_t *h) {
    return h->usb.protocol[HID_ITF_KEYBOARD] == USB_PROTOCOL_BOOT ||
           (h->settings != NULL && h->settings->force_6kro);
}

bool hub_next_report(hub_t *h, uint8_t iface, hid_report_t *out) {
    if (!h->usb.mounted || h->usb.suspended) return false;
    return router_next(&h->router, &h->merged, hub_boot_route(h), iface, out);
}

void hub_report_sent(hub_t *h, const hid_report_t *rep) {
    router_sent(&h->router, rep);
    h->counters.reports_out++;
}

void hub_report_dropped(hub_t *h) {
    h->counters.reports_dropped++;
}

uint8_t hub_get_report(const hub_t *h, uint8_t iface, uint8_t report_id, uint8_t *out) {
    return router_current(&h->merged, hub_boot_route(h), iface, report_id, out);
}
