// Lock-key LED fan-out to keyboards (SPEC §5.5).
#ifndef CORE_LEDS_H
#define CORE_LEDS_H

#include <stdint.h>

#include "core/devices.h"

// Sends an LED output report to device `id` (Classic SET_REPORT, BLE write).
typedef void (*leds_push_fn)(uint8_t id, uint8_t leds);

// Host LED state changed: push to every connected device not already showing it.
void leds_fan_out(devices_t *t, uint8_t leds, leds_push_fn push);

// Device (re)connected: push the current state unconditionally.
void leds_on_connect(devices_t *t, uint8_t id, uint8_t leds, leds_push_fn push);

#endif
