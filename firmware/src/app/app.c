#include "app/app.h"

#include "app/app_config.h"
#include "core/settings.h"
#include "pico/stdio.h"
#include "pico/time.h"
#include "platform/status_led.h"

// Heartbeat: short blink once a second, so a hung loop is obvious.
#define LED_PERIOD_MS 1000u
#define LED_ON_MS 100u

static absolute_time_t s_led_next;
static bool s_led_on;

static usb_state_t s_usb;
static settings_t s_settings;
static app_counters_t s_counters;

void app_init(void) {
    usb_state_init(&s_usb);
    settings_defaults(&s_settings);
    log_set_level((log_level_t)s_settings.log_level);
    app_config_init(&s_usb, &s_settings, &s_counters);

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
    app_config_task();
}

void app_log_sink(log_level_t level, const char *line, size_t len) {
    // Straight to the stdio drivers: fwrite() would sit in newlib's buffer.
    stdio_put_string(line, (int)len, true, true);
    app_config_log(level, line, len);
}

usb_state_t *app_usb_state(void) {
    return &s_usb;
}

void app_on_usb_reset(void) {
    app_config_on_usb_reset();
    LOG_INFO("usb %s", s_usb.mounted ? "mounted" : "unmounted");
}

// Fan-out to keyboards arrives with Bluetooth (M3); log it for now.
void app_on_leds_changed(void) {
    LOG_INFO("host LEDs 0x%02x", s_usb.leds);
}
