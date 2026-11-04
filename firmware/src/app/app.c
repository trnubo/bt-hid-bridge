#include "app/app.h"

#include "app/app_config.h"
#include "bt/bt.h"
#include "core/settings.h"
#include "pico/stdio.h"
#include "pico/time.h"
#include "platform/status_led.h"
#include "platform/storage.h"
#include "tusb.h"
#include "usb/usb_hid.h"

// Heartbeat: short blink once a second, so a hung loop is obvious.
#define LED_PERIOD_MS 1000u
#define LED_ON_MS 100u

static absolute_time_t s_led_next;
static bool s_led_on;

static hub_t s_hub;
static settings_t s_settings;
static app_counters_t s_counters;

static bool s_bt;

// Bluetooth slots get an output report; virtual devices just record the
// state (INJECT GET reads it back).
static void set_device_leds(uint8_t id, uint8_t leds) {
    LOG_DEBUG("device %u leds 0x%02x", id, leds);
    if (s_bt) bt_set_device_leds(id, leds);
}

static void load_settings(void) {
    uint8_t blob[PROTO_PAYLOAD_MAX];
    size_t n = storage_load(STORAGE_TAG_SETTINGS, blob, sizeof blob);
    // Entries go through the normal validation; bad or unknown ones are skipped.
    for (size_t i = 0; i + 2u <= n && i + 2u + blob[i + 1] <= n; i += 2u + blob[i + 1]) {
        (void)settings_set(&s_settings, blob[i], blob + i + 2, blob[i + 1]);
    }
    LOG_INFO("settings: %s", n > 0 ? "loaded" : "defaults");
}

void app_save_settings(void) {
    uint8_t blob[PROTO_PAYLOAD_MAX];
    size_t n = settings_encode_all(&s_settings, blob, sizeof blob);
    if (!storage_save(STORAGE_TAG_SETTINGS, blob, n)) LOG_WARN("settings: not saved");
}

static void remote_wakeup(void) {
    bool ok = tud_remote_wakeup();
    LOG_INFO("remote wakeup %s", ok ? "signalled" : "refused by stack");
}

void app_init(bool cyw43_ok) {
    s_bt = cyw43_ok;
    settings_defaults(&s_settings);
    if (s_bt) load_settings();
    log_set_level((log_level_t)s_settings.log_level);
    const hub_io_t io = {.set_device_leds = set_device_leds, .remote_wakeup = remote_wakeup};
    hub_init(&s_hub, &s_settings, &io);
    app_config_init(&s_hub, &s_settings, &s_counters, s_bt);
    if (s_bt) bt_init(&s_hub, &s_settings, app_config_emit);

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
    if (s_bt) bt_task(app_now_ms());
    app_config_task();
    usb_hid_task(&s_hub);
}

void app_log_sink(log_level_t level, const char *line, size_t len) {
    // Straight to the stdio drivers: fwrite() would sit in newlib's buffer.
    stdio_put_string(line, (int)len, true, true);
    app_config_log(level, line, len);
}

uint32_t app_now_ms(void) {
    return to_ms_since_boot(get_absolute_time());
}

hub_t *app_hub(void) {
    return &s_hub;
}

void app_on_usb_reset(void) {
    app_config_on_usb_reset();
    LOG_INFO("usb %s", s_hub.usb.mounted ? "mounted" : "unmounted");
}
