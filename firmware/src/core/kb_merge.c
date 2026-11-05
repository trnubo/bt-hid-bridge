#include "core/kb_merge.h"

#include <string.h>

#define USAGE_ERROR_ROLLOVER 0x01u
#define USAGE_FIRST_KEY 0x04u // 0x00..0x03 are "no event" and error codes
#define BOOT_KEY_SLOTS 6u

void merge_devices(const devices_t *t, merged_t *out) {
    memset(out, 0, sizeof *out);
    uint32_t newest = 0;
    for (size_t i = 0; i < BRIDGE_MAX_DEVICES; i++) {
        const device_t *d = &t->dev[i];
        if (d->kind == DEV_KIND_NONE) continue;
        out->mods = (uint8_t)(out->mods | device_mods(d));
        for (size_t b = 0; b < KB_BITMAP_BYTES; b++) {
            out->keys[b] = (uint8_t)(out->keys[b] | (d->keys[b] & (uint8_t)~d->suppress_keys[b]));
        }
        out->mouse_buttons = (uint8_t)(out->mouse_buttons |
                                       (d->mouse_buttons & (uint8_t)~d->mouse_buttons_suppressed));
        if (d->consumer != 0 && d->consumer_stamp >= newest) {
            newest = d->consumer_stamp;
            out->consumer = d->consumer;
        }
    }
}

static bool key_down(const merged_t *m, unsigned usage) {
    return ((unsigned)m->keys[usage >> 3] >> (usage & 7u)) & 1u;
}

void merge_boot_report(const merged_t *m, uint8_t out[HID_BOOT_KBD_SIZE]) {
    memset(out, 0, HID_BOOT_KBD_SIZE);
    out[0] = m->mods;
    size_t n = 0;
    for (unsigned usage = USAGE_FIRST_KEY; usage <= 0xFFu; usage++) {
        if (!key_down(m, usage)) continue;
        if (n == BOOT_KEY_SLOTS) {
            memset(out + 2, USAGE_ERROR_ROLLOVER, BOOT_KEY_SLOTS);
            return;
        }
        out[2 + n++] = (uint8_t)usage;
    }
}

bool merge_nkro_report(const merged_t *m, uint8_t out[HID_NKRO_SIZE - 1u]) {
    out[0] = m->mods;
    memcpy(out + 1, m->keys, HID_NKRO_BITMAP_SIZE);
    // 0x00..0x03 aren't keys; never report them.
    out[1] = (uint8_t)(out[1] & 0xF0u);
    for (size_t b = HID_NKRO_BITMAP_SIZE; b < KB_BITMAP_BYTES; b++) {
        if (m->keys[b] != 0) return false;
    }
    return true;
}
