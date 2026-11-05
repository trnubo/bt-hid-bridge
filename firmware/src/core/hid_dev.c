#include "core/hid_dev.h"

#include <string.h>

#include "core/hid_input.h"

#define MODIFIER_FIRST 0xE0u
#define KEYS_MAX 64u // keys passed to the hub per report

void hid_dev_init(hid_dev_t *d) {
    memset(d, 0, sizeof *d);
    hid_layout_init(&d->layout);
    apple_fn_init(&d->fn);
    battery_init(&d->battery);
    mm_init(&d->mm);
}

// Snapshot for (service, id): the matching one, else a free one, else the
// last one (shared when a device has more reports than slots).
#define SNAP_FIND(snaps, service, id)                                                        \
    do {                                                                                     \
        for (size_t i_ = 0; i_ < HID_DEV_SNAPS; i_++) {                                      \
            if ((snaps)[i_].used && (snaps)[i_].service == (service) &&                      \
                (snaps)[i_].report_id == (id)) {                                             \
                return &(snaps)[i_];                                                         \
            }                                                                                \
        }                                                                                    \
        for (size_t i_ = 0; i_ < HID_DEV_SNAPS; i_++) {                                      \
            if (!(snaps)[i_].used) return &(snaps)[i_];                                      \
        }                                                                                    \
        return &(snaps)[HID_DEV_SNAPS - 1u];                                                 \
    } while (0)

static hid_kb_snap_t *kb_snap(hid_dev_t *d, uint8_t service, uint8_t id) {
    SNAP_FIND(d->kb, service, id);
}

static hid_consumer_snap_t *consumer_snap(hid_dev_t *d, uint8_t service, uint8_t id) {
    SNAP_FIND(d->consumer, service, id);
}

static void update_kb(hid_dev_t *d, uint8_t service, uint8_t id, const hid_input_t *in) {
    hid_kb_snap_t *k = kb_snap(d, service, id);
    if (!k->used || k->service != service || k->report_id != id) {
        memset(k, 0, sizeof *k);
        k->used = true;
        k->service = service;
        k->report_id = id;
    }
    k->mods = in->mods;
    k->fn = in->fn;
    if (in->rollover) return; // the device can't say which keys are down: keep them
    memset(k->keys, 0, sizeof k->keys);
    for (uint8_t i = 0; i < in->n_keys; i++) {
        k->keys[in->keys[i] >> 3] = (uint8_t)(k->keys[in->keys[i] >> 3] | (1u << (in->keys[i] & 7u)));
    }
}

// OR of every keyboard report: modifiers, Fn, key list.
static uint8_t merged_kb(const hid_dev_t *d, bool *fn, uint8_t *keys, size_t *n) {
    uint8_t mods = 0;
    uint8_t bits[KB_BITMAP_BYTES] = {0};
    *fn = false;
    for (size_t i = 0; i < HID_DEV_SNAPS; i++) {
        if (!d->kb[i].used) continue;
        mods |= d->kb[i].mods;
        *fn = *fn || d->kb[i].fn;
        for (size_t b = 0; b < KB_BITMAP_BYTES; b++) bits[b] |= d->kb[i].keys[b];
    }
    *n = 0;
    for (unsigned u = 0; u < MODIFIER_FIRST && *n < KEYS_MAX; u++) {
        if (((unsigned)bits[u >> 3] >> (u & 7u)) & 1u) keys[(*n)++] = (uint8_t)u;
    }
    return mods;
}

static uint16_t merged_consumer(const hid_dev_t *d, uint8_t service, uint8_t id) {
    for (size_t i = 0; i < HID_DEV_SNAPS; i++) { // this report first (most recent press)
        const hid_consumer_snap_t *c = &d->consumer[i];
        if (c->used && c->service == service && c->report_id == id && c->usage != 0u) {
            return c->usage;
        }
    }
    for (size_t i = 0; i < HID_DEV_SNAPS; i++) {
        if (d->consumer[i].used && d->consumer[i].usage != 0u) return d->consumer[i].usage;
    }
    return 0;
}

void hid_dev_battery(hid_dev_t *d, uint8_t level, bool charging, uint32_t now_ms) {
    if (battery_update(&d->battery, level, charging, now_ms)) d->battery_dirty = true;
}

// Magic Mouse 2 in multitouch mode: buttons (middle click) and scrolling
// come from its touch records; X/Y stay as the descriptor decoded them.
static void magic_mouse(hid_dev_t *d, const hub_t *h, const uint8_t *body, size_t len,
                        hid_input_t *in) {
    mm_out_t o;
    if (!mm_report(&d->mm, body, len, h->settings->magic_mouse_scroll,
                   h->settings->magic_mouse_middle != 0u, &o)) {
        return;
    }
    in->has_buttons = true;
    in->buttons = o.buttons;
    in->wheel = o.wheel;
    in->pan = o.pan;
}

hid_dev_result_t hid_dev_report(hid_dev_t *d, hub_t *h, uint8_t slot, uint8_t service,
                                uint8_t report_id, const uint8_t *body, size_t len,
                                uint32_t now_ms) {
    hid_input_t in;
    if (!hid_input_decode(&d->layout, service, report_id, body, len, &in)) {
        hub_report_ignored(h);
        return HID_DEV_IGNORED;
    }
    if ((in.parts & HID_IN_BATTERY) && in.battery != BATTERY_UNKNOWN) {
        hid_dev_battery(d, in.battery, in.charging, now_ms);
    }
    if ((in.parts & (uint8_t)~HID_IN_BATTERY) == 0u) return HID_DEV_STATUS;
    hub_input_t out = {0};
    uint8_t keys[KEYS_MAX];
    uint16_t fn_consumer = 0;
    if (in.parts & HID_IN_KEYBOARD) {
        update_kb(d, service, report_id, &in);
        bool fn;
        size_t n;
        out.mods = merged_kb(d, &fn, keys, &n);
        if (d->layout.caps & HID_CAP_APPLE_FN) {
            fn_consumer = apple_fn_apply(&d->fn, h->settings->apple_fn_mode, fn, keys, &n,
                                         sizeof keys);
        }
        out.keys = keys;
        out.n_keys = n;
        out.parts |= HUB_IN_KEYBOARD;
    }
    if (in.parts & HID_IN_CONSUMER) {
        hid_consumer_snap_t *c = consumer_snap(d, service, report_id);
        c->used = true;
        c->service = service;
        c->report_id = report_id;
        c->usage = in.consumer;
    }
    if (in.parts & (HID_IN_CONSUMER | HID_IN_KEYBOARD)) {
        uint16_t native = merged_consumer(d, service, report_id);
        out.consumer = native != 0u ? native : fn_consumer;
        // A keyboard report only changes the consumer key through Fn.
        if ((in.parts & HID_IN_CONSUMER) || (d->layout.caps & HID_CAP_APPLE_FN)) {
            out.parts |= HUB_IN_CONSUMER;
        }
    }
    if (in.parts & HID_IN_MOUSE) {
        if (d->mm.active && service == 0u && report_id == MM_REPORT_ID) magic_mouse(d, h, body, len, &in);
        out.parts |= HUB_IN_MOUSE;
        if (in.has_buttons) d->buttons = in.buttons;
        out.buttons = d->buttons;
        out.dx = in.dx;
        out.dy = in.dy;
        out.wheel = in.wheel;
        out.pan = in.pan;
    }
    return hub_input(h, slot, &out, now_ms) ? HID_DEV_INPUT : HID_DEV_IGNORED;
}

size_t hid_dev_led_report(const hid_dev_t *d, uint8_t leds, uint8_t *out, size_t cap) {
    const hid_layout_t *l = &d->layout;
    if (l->led_first == 0u || l->led_bytes == 0u || l->led_bytes > cap) return 0;
    memset(out, 0, l->led_bytes);
    for (uint8_t i = 0; i < l->led_count; i++) {
        uint32_t usage = (uint32_t)l->led_first + i; // 1-based LED usage
        if (usage > 8u || !(((unsigned)leds >> (usage - 1u)) & 1u)) continue;
        uint32_t bit = (uint32_t)l->led_offset + i;
        if (bit / 8u < l->led_bytes) out[bit / 8u] = (uint8_t)(out[bit / 8u] | (1u << (bit % 8u)));
    }
    return l->led_bytes;
}
