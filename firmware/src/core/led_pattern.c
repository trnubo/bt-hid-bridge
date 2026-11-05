#include "core/led_pattern.h"

led_mode_t led_mode(button_state_t button, bool presence, bool pairing, uint32_t confirm_until_ms,
                    uint32_t now_ms) {
    switch (button) {
    case BUTTON_HELD: return LED_HELD;
    case BUTTON_ARMED_PAIR: return LED_ARMED_PAIR;
    case BUTTON_ARMED_FORGET: return LED_ARMED_FORGET;
    case BUTTON_CANCELLED: return LED_OFF;
    default: break;
    }
    if (presence) return LED_PRESENCE;
    if (confirm_until_ms != 0u && (int32_t)(now_ms - confirm_until_ms) < 0) return LED_CONFIRM;
    return pairing ? LED_PAIRING : LED_HEARTBEAT;
}

static bool blink(uint32_t now_ms, uint32_t period_ms, uint32_t on_ms) {
    return now_ms % period_ms < on_ms;
}

bool led_pattern_on(led_mode_t mode, uint32_t now_ms) {
    switch (mode) {
    case LED_HELD:
    case LED_CONFIRM: return true;
    case LED_OFF: return false;
    case LED_ARMED_PAIR: return blink(now_ms, 500u, 250u);
    case LED_ARMED_FORGET: return blink(now_ms, 125u, 62u);
    case LED_PAIRING: return blink(now_ms, 1000u, 500u);
    case LED_PRESENCE: return blink(now_ms, 1000u, 100u) || (now_ms % 1000u >= 200u && now_ms % 1000u < 300u);
    default: return blink(now_ms, 1000u, 100u);
    }
}
