// BOOTSEL button as an offline control (SPEC M7): hold and release to act,
// for machines without a browser or the CLI.
//
//   release before 5 s   a press: confirms a command waiting for presence
//                        (core/presence.h), else nothing
//   release 5..25 s      pair the first HID device found in pairing mode
//   release 25..40 s     forget all bonds
//   past 40 s            cancelled: releasing does nothing
//
// Actions happen on release, never when a threshold passes, and the status
// LED shows what a release would do (core/led_pattern.h), so the user can
// watch it and let go at the right moment.
#ifndef CORE_BUTTON_H
#define CORE_BUTTON_H

#include <stdbool.h>
#include <stdint.h>

#define BUTTON_DEBOUNCE_MS 50u
#define BUTTON_PAIR_MS 5000u
#define BUTTON_FORGET_MS 25000u
#define BUTTON_CANCEL_MS 40000u

typedef enum {
    BUTTON_UP = 0,
    BUTTON_HELD,          // pressed, under 5 s: releasing does nothing
    BUTTON_ARMED_PAIR,    // releasing pairs
    BUTTON_ARMED_FORGET,  // releasing forgets all bonds
    BUTTON_CANCELLED,     // held too long: releasing does nothing
} button_state_t;

typedef enum {
    BUTTON_ACTION_NONE = 0,
    BUTTON_ACTION_PRESS,      // released before 5 s
    BUTTON_ACTION_PAIR,
    BUTTON_ACTION_FORGET_ALL,
} button_action_t;

typedef struct {
    bool raw;            // last sample
    uint32_t raw_since;  // when the raw sample last changed
    bool down;           // debounced
    uint32_t down_at;    // debounced press time
    button_state_t last; // for state-change reports
} button_t;

void button_init(button_t *b, uint32_t now_ms);

// Feeds one sample (poll every ~10-50 ms). Returns the action on a debounced
// release, else NONE.
button_action_t button_update(button_t *b, bool pressed, uint32_t now_ms);

button_state_t button_state(const button_t *b, uint32_t now_ms);

// True once per state change (for a log line); *state is the new state.
bool button_state_changed(button_t *b, uint32_t now_ms, button_state_t *state);

#endif
