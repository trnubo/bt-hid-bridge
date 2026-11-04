#include "core/leds.h"

#include <stddef.h>

static void push_one(device_t *d, uint8_t id, uint8_t leds, leds_push_fn push) {
    d->leds = leds;
    if (push != NULL) push(id, leds);
}

void leds_fan_out(devices_t *t, uint8_t leds, leds_push_fn push) {
    for (uint8_t id = 0; id < BRIDGE_MAX_DEVICES; id++) {
        device_t *d = devices_get(t, id);
        if (d != NULL && d->leds != leds) push_one(d, id, leds, push);
    }
}

void leds_on_connect(devices_t *t, uint8_t id, uint8_t leds, leds_push_fn push) {
    device_t *d = devices_get(t, id);
    if (d != NULL) push_one(d, id, leds, push);
}
