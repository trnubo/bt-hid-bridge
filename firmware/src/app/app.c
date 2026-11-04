#include "app/app.h"

#include "core/log.h"
#include "pico/time.h"
#include "platform/status_led.h"

// Heartbeat: short blink once a second, so a hung loop is obvious.
#define LED_PERIOD_MS 1000u
#define LED_ON_MS 100u

static absolute_time_t s_led_next;
static bool s_led_on;

void app_init(void) {
    s_led_on = false;
    status_led_set(false);
    s_led_next = make_timeout_time_ms(LED_PERIOD_MS - LED_ON_MS);
}

static void led_task(void) {
    if (!time_reached(s_led_next)) {
        return;
    }
    s_led_on = !s_led_on;
    status_led_set(s_led_on);
    s_led_next = delayed_by_ms(s_led_next, s_led_on ? LED_ON_MS : LED_PERIOD_MS - LED_ON_MS);
}

void app_task(void) {
    led_task();
}
