#include "core/button.h"

#include <string.h>

void button_init(button_t *b, uint32_t now_ms) {
    memset(b, 0, sizeof *b);
    b->raw_since = now_ms;
}

button_state_t button_state(const button_t *b, uint32_t now_ms) {
    if (!b->down) return BUTTON_UP;
    uint32_t held = now_ms - b->down_at;
    if (held >= BUTTON_CANCEL_MS) return BUTTON_CANCELLED;
    if (held >= BUTTON_FORGET_MS) return BUTTON_ARMED_FORGET;
    if (held >= BUTTON_PAIR_MS) return BUTTON_ARMED_PAIR;
    return BUTTON_HELD;
}

button_action_t button_update(button_t *b, bool pressed, uint32_t now_ms) {
    if (pressed != b->raw) {
        b->raw = pressed;
        b->raw_since = now_ms;
    }
    if (b->raw == b->down || now_ms - b->raw_since < BUTTON_DEBOUNCE_MS) {
        return BUTTON_ACTION_NONE;
    }
    if (b->raw) { // debounced press: time it from the first raw edge
        b->down = true;
        b->down_at = b->raw_since;
        return BUTTON_ACTION_NONE;
    }
    // Debounced release: the hold ended at the raw edge, not now.
    button_state_t s = button_state(b, b->raw_since);
    b->down = false;
    switch (s) {
    case BUTTON_ARMED_PAIR: return BUTTON_ACTION_PAIR;
    case BUTTON_ARMED_FORGET: return BUTTON_ACTION_FORGET_ALL;
    case BUTTON_HELD: return BUTTON_ACTION_PRESS;
    default: return BUTTON_ACTION_NONE;
    }
}

bool button_state_changed(button_t *b, uint32_t now_ms, button_state_t *state) {
    button_state_t s = button_state(b, now_ms);
    if (s == b->last) return false;
    b->last = s;
    *state = s;
    return true;
}
