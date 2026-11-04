#include "core/devices.h"

#include <string.h>

#define USAGE_ERROR_ROLLOVER 0x01u // also 0x02 POSTFail, 0x03 ErrorUndefined
#define USAGE_LAST_ERROR 0x03u
#define USAGE_FIRST_MODIFIER 0xE0u
#define USAGE_LAST_MODIFIER 0xE7u

static void clear_state(device_t *d) {
    dev_kind_t kind = d->kind;
    memset(d, 0, sizeof *d);
    d->kind = kind;
}

void devices_init(devices_t *t) {
    memset(t, 0, sizeof *t);
}

int devices_alloc(devices_t *t, dev_kind_t kind) {
    for (size_t i = 0; i < BRIDGE_MAX_DEVICES; i++) {
        if (t->dev[i].kind == DEV_KIND_NONE) {
            memset(&t->dev[i], 0, sizeof t->dev[i]);
            t->dev[i].kind = kind;
            return (int)i;
        }
    }
    return -1;
}

bool devices_free(devices_t *t, uint8_t id) {
    device_t *d = devices_get(t, id);
    if (d == NULL) return false;
    clear_state(d);
    d->kind = DEV_KIND_NONE;
    return true;
}

device_t *devices_get(devices_t *t, uint8_t id) {
    if (id >= BRIDGE_MAX_DEVICES || t->dev[id].kind == DEV_KIND_NONE) return NULL;
    return &t->dev[id];
}

size_t devices_count(const devices_t *t) {
    size_t n = 0;
    for (size_t i = 0; i < BRIDGE_MAX_DEVICES; i++) {
        if (t->dev[i].kind != DEV_KIND_NONE) n++;
    }
    return n;
}

static void bit_set(uint8_t *bits, uint8_t usage) {
    bits[usage >> 3] = (uint8_t)(bits[usage >> 3] | (1u << (usage & 7u)));
}

static bool bit_get(const uint8_t *bits, uint8_t usage) {
    return ((unsigned)bits[usage >> 3] >> (usage & 7u)) & 1u;
}

bool device_keyboard(device_t *d, uint8_t mods, const uint8_t *keys, size_t n, bool suppress) {
    uint8_t new_keys[KB_BITMAP_BYTES] = {0};
    bool rollover = false;
    for (size_t i = 0; i < n; i++) {
        uint8_t k = keys[i];
        if (k >= USAGE_ERROR_ROLLOVER && k <= USAGE_LAST_ERROR) {
            rollover = true;
        } else if (k >= USAGE_FIRST_MODIFIER && k <= USAGE_LAST_MODIFIER) {
            mods = (uint8_t)(mods | (1u << (k - USAGE_FIRST_MODIFIER)));
        } else if (k > USAGE_LAST_ERROR) {
            bit_set(new_keys, k);
        }
    }
    // Rollover: the device can't say which keys are down; keep what we had.
    const uint8_t *next = rollover ? d->keys : new_keys;

    bool pressed = (mods & (uint8_t)~d->mods) != 0;
    for (size_t i = 0; i < KB_BITMAP_BYTES; i++) {
        uint8_t down = (uint8_t)(next[i] & (uint8_t)~d->keys[i]);
        pressed = pressed || down != 0;
        // Releasing a key ends its suppression; new presses may start one.
        uint8_t sup = (uint8_t)(d->suppress_keys[i] & next[i]);
        d->suppress_keys[i] = suppress ? (uint8_t)(sup | down) : sup;
    }
    uint8_t mods_down = (uint8_t)(mods & (uint8_t)~d->mods);
    uint8_t sup_mods = (uint8_t)(d->suppress_mods & mods);
    d->suppress_mods = suppress ? (uint8_t)(sup_mods | mods_down) : sup_mods;

    if (!rollover) memcpy(d->keys, new_keys, sizeof d->keys);
    d->mods = mods;
    return pressed;
}

bool device_consumer(devices_t *t, device_t *d, uint16_t usage, bool suppress) {
    if (usage == 0) {
        d->consumer = 0;
        d->consumer_suppressed = 0;
        return false;
    }
    if (usage == d->consumer_suppressed) return false; // still held
    bool pressed = usage != d->consumer;
    if (pressed && suppress) {
        d->consumer_suppressed = usage;
        d->consumer = 0;
        return true;
    }
    if (pressed) d->consumer_stamp = ++t->stamp;
    d->consumer = usage;
    return pressed;
}

uint8_t device_mods(const device_t *d) {
    return (uint8_t)(d->mods & (uint8_t)~d->suppress_mods);
}

bool device_key(const device_t *d, uint8_t usage) {
    return bit_get(d->keys, usage) && !bit_get(d->suppress_keys, usage);
}
