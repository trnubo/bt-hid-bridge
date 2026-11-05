// Status LED patterns: what the single LED says, by priority.
//
//   button held, under 5 s       solid on       ("I see the press")
//   release would pair           slow blink, 2 Hz
//   release would forget all     fast blink, 8 Hz
//   held too long (cancelled)    off
//   waiting for a press          double flash once a second (core/presence.h)
//   forget-all done              solid on for 2 s
//   pairing (scan or connect)    1 Hz, half on
//   normal                       heartbeat: 100 ms flash once a second
#ifndef CORE_LED_PATTERN_H
#define CORE_LED_PATTERN_H

#include <stdbool.h>
#include <stdint.h>

#include "core/button.h"

#define LED_CONFIRM_MS 2000u

typedef enum {
    LED_HEARTBEAT = 0,
    LED_PAIRING,
    LED_HELD,
    LED_ARMED_PAIR,
    LED_ARMED_FORGET,
    LED_OFF,
    LED_CONFIRM,
    LED_PRESENCE,
} led_mode_t;

// Picks the mode: button state first, then a command waiting for a press
// (`presence`), then a pending confirmation (`confirm_until_ms`, 0 = none),
// then pairing activity, else heartbeat.
led_mode_t led_mode(button_state_t button, bool presence, bool pairing, uint32_t confirm_until_ms,
                    uint32_t now_ms);

// LED on or off at `now_ms` for `mode`.
bool led_pattern_on(led_mode_t mode, uint32_t now_ms);

#endif
