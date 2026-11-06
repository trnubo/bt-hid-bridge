#include "core/hub.h"

#include <string.h>

#include "core/log.h"

void hub_init(hub_t *h, const settings_t *settings, const hub_io_t *io) {
    memset(h, 0, sizeof *h);
    devices_init(&h->devices);
    usb_state_init(&h->usb);
    router_init(&h->router);
    h->settings = settings;
    h->kb_latest_sent = true; // nothing pressed, nothing to send
    if (io != NULL) h->io = *io;
}

static void kbq_clear(hub_t *h) {
    h->kbq_head = h->kbq_count = 0;
}

static void kbq_pop(hub_t *h) {
    h->kbq_head = (uint8_t)((h->kbq_head + 1u) % HUB_KB_QUEUE);
    h->kbq_count = (uint8_t)(h->kbq_count - 1u);
}

static bool kb_equal(const merged_t *a, const merged_t *b) {
    return a->mods == b->mods && memcmp(a->keys, b->keys, KB_BITMAP_BYTES) == 0;
}

static void remerge(hub_t *h) {
    merged_t next;
    merge_devices(&h->devices, &next);
    if (!kb_equal(&next, &h->merged)) {
        // Only while the host takes reports: otherwise there's nothing to
        // keep in order (suspend swallows presses; reset clears everything).
        if (!h->kb_latest_sent && h->usb.mounted && !h->usb.suspended) {
            if (h->kbq_count == HUB_KB_QUEUE) {
                h->counters.reports_dropped++; // this state is lost
            } else {
                kb_state_t *q = &h->kbq[(h->kbq_head + h->kbq_count) % HUB_KB_QUEUE];
                q->mods = h->merged.mods;
                memcpy(q->keys, h->merged.keys, KB_BITMAP_BYTES);
                h->kbq_count = (uint8_t)(h->kbq_count + 1u);
                if (h->kbq_count > h->counters.kbq_max) h->counters.kbq_max = h->kbq_count;
            }
        }
        h->kb_latest_sent = false;
    }
    h->merged = next;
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

// A misbehaving Bluetooth device can't flood the host or starve the others
// (SECURITY.md SEC-30): at most HUB_RATE_MAX reports per second each.
static bool over_rate(hub_t *h, device_t *d, uint32_t now_ms) {
    if (d->kind == DEV_KIND_VIRTUAL) return false; // INJECT benchmarks
    if (now_ms - d->rate_window_ms >= 1000u) {
        d->rate_window_ms = now_ms;
        d->rate_count = 0;
    }
    if (d->rate_count < HUB_RATE_MAX) {
        d->rate_count++;
        return false;
    }
    if (d->rate_count == HUB_RATE_MAX) { // first excess this second
        d->rate_count++;
        LOG_WARN("hub: slot %u over %u reports/s, dropping", (unsigned)(d - h->devices.dev), HUB_RATE_MAX);
    }
    h->counters.rate_limited++;
    return true;
}

static device_t *accept(hub_t *h, uint8_t id, uint32_t now_ms) {
    device_t *d = devices_get(&h->devices, id);
    if (d == NULL) {
        h->counters.reports_dropped++;
        return NULL;
    }
    if (over_rate(h, d, now_ms)) return NULL;
    h->counters.reports_in++;
    d->reports++;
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

static void apply_keyboard(hub_t *h, device_t *d, uint8_t mods, const uint8_t *keys, size_t n,
                           uint32_t now_ms) {
    if (!hub_boot_route(h) && nkro_unrepresentable(keys, n)) h->counters.reports_dropped++;
    if (device_keyboard(d, mods, keys, n, h->usb.suspended)) maybe_wakeup(h, now_ms);
}

static void apply_consumer(hub_t *h, device_t *d, uint16_t usage, uint32_t now_ms) {
    if (device_consumer(&h->devices, d, usage, h->usb.suspended)) maybe_wakeup(h, now_ms);
}

// A newly pressed button wakes the host; motion never does (a bumped desk
// shouldn't). While the host isn't listening, motion is discarded and new
// presses stay masked until released, so nothing clicks on resume (§5.6).
static void apply_mouse(hub_t *h, device_t *d, uint8_t buttons, int16_t dx, int16_t dy,
                        int8_t wheel, int8_t pan, uint32_t now_ms) {
    uint8_t down = (uint8_t)(buttons & (uint8_t)~d->mouse_buttons);
    d->mouse_buttons_suppressed &= buttons; // a release ends the mask
    d->mouse_buttons = buttons;
    if (h->usb.suspended || !h->usb.mounted) {
        d->mouse_buttons_suppressed |= down;
        if (down != 0u) maybe_wakeup(h, now_ms);
    } else {
        router_add_motion(&h->router, dx, dy, wheel, pan);
    }
}

bool hub_keyboard(hub_t *h, uint8_t id, uint8_t mods, const uint8_t *keys, size_t n,
                  uint32_t now_ms) {
    device_t *d = accept(h, id, now_ms);
    if (d == NULL) return false;
    apply_keyboard(h, d, mods, keys, n, now_ms);
    remerge(h);
    return true;
}

bool hub_consumer(hub_t *h, uint8_t id, uint16_t usage, uint32_t now_ms) {
    device_t *d = accept(h, id, now_ms);
    if (d == NULL) return false;
    apply_consumer(h, d, usage, now_ms);
    remerge(h);
    return true;
}

bool hub_mouse(hub_t *h, uint8_t id, uint8_t buttons, int16_t dx, int16_t dy, int8_t wheel,
               int8_t pan, uint32_t now_ms) {
    device_t *d = accept(h, id, now_ms);
    if (d == NULL) return false;
    apply_mouse(h, d, buttons, dx, dy, wheel, pan, now_ms);
    remerge(h);
    return true;
}

bool hub_input(hub_t *h, uint8_t id, const hub_input_t *in, uint32_t now_ms) {
    device_t *d = accept(h, id, now_ms);
    if (d == NULL) return false;
    if (in->parts & HUB_IN_KEYBOARD) apply_keyboard(h, d, in->mods, in->keys, in->n_keys, now_ms);
    if (in->parts & HUB_IN_CONSUMER) apply_consumer(h, d, in->consumer, now_ms);
    if (in->parts & HUB_IN_MOUSE) {
        apply_mouse(h, d, in->buttons, in->dx, in->dy, in->wheel, in->pan, now_ms);
    }
    remerge(h);
    return true;
}

void hub_usb_mount(hub_t *h) {
    usb_state_on_mount(&h->usb);
    router_host_reset(&h->router);
    kbq_clear(h);
    h->wakeup_requested = false;
}

void hub_usb_unmount(hub_t *h) {
    usb_state_on_unmount(&h->usb);
    router_host_reset(&h->router);
    kbq_clear(h);
    h->wakeup_requested = false;
}

void hub_usb_suspend(hub_t *h, bool remote_wakeup_en) {
    usb_state_on_suspend(&h->usb, remote_wakeup_en);
    kbq_clear(h);
    h->wakeup_requested = false;
}

void hub_usb_resume(hub_t *h) {
    usb_state_on_resume(&h->usb);
    router_drop_motion(&h->router);
    router_resend(&h->router, hub_boot_route(h));
    h->wakeup_requested = false;
}

void hub_usb_set_protocol(hub_t *h, uint8_t iface, uint8_t protocol) {
    bool was_boot = hub_boot_route(h);
    bool changed = usb_state_on_set_protocol(&h->usb, iface, protocol);
    if (hub_boot_route(h) != was_boot) kbq_clear(h); // history of the other route
    if (changed &&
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

static uint8_t kb_channel(bool boot_route) {
    return (uint8_t)(boot_route ? CH_BOOT_KBD : CH_NKRO);
}

bool hub_next_report(hub_t *h, uint8_t iface, hid_report_t *out) {
    if (!h->usb.mounted || h->usb.suspended) return false;
    bool boot = hub_boot_route(h);
    uint8_t kb_iface = (uint8_t)(boot ? HID_ITF_KEYBOARD : HID_ITF_EXTENDED);
    for (;;) {
        // The oldest queued keyboard state goes first; consumer and mouse
        // always reflect the latest state.
        merged_t view = h->merged;
        if (h->kbq_count > 0u) {
            const kb_state_t *q = &h->kbq[h->kbq_head];
            view.mods = q->mods;
            memcpy(view.keys, q->keys, KB_BITMAP_BYTES);
        }
        bool due = router_next(&h->router, &view, boot, iface, out);
        if (h->kbq_count == 0u || iface != kb_iface) return due;
        if (due && out->channel == kb_channel(boot)) return true;
        // Queued state that looks the same on the wire (e.g. a key the
        // route can't carry): nothing to send for it.
        kbq_pop(h);
    }
}

void hub_report_sent(hub_t *h, const hid_report_t *rep) {
    router_sent(&h->router, rep);
    h->counters.reports_out++;
    if (rep->channel == kb_channel(hub_boot_route(h))) {
        if (h->kbq_count > 0u) {
            kbq_pop(h);
        } else {
            h->kb_latest_sent = true;
        }
    }
}

void hub_report_ignored(hub_t *h) {
    h->counters.reports_ignored++;
}

uint8_t hub_get_report(const hub_t *h, uint8_t iface, uint8_t report_id, uint8_t *out) {
    return router_current(&h->merged, hub_boot_route(h), iface, report_id, out);
}
