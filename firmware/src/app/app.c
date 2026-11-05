#include "app/app.h"

#include "app/app_config.h"
#include "bt/bt.h"
#include "core/button.h"
#include "core/led_pattern.h"
#include "core/settings.h"
#include "pico/stdio.h"
#include "pico/time.h"
#include "platform/bootsel.h"
#include "platform/status_led.h"
#include "platform/storage.h"
#include "tusb.h"
#include "usb/usb_hid.h"

// The LED shows the button and pairing (core/led_pattern.h); otherwise a
// heartbeat, so a hung loop is obvious.
#define BUTTON_POLL_MS 20u

static bool s_led_on;
static button_t s_button;
static uint32_t s_button_next_ms;
static uint32_t s_confirm_until_ms; // forget-all done: LED solid for a moment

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
    button_init(&s_button, app_now_ms());
}

static const char *const k_button_says[] = {
    [BUTTON_UP] = "released",
    [BUTTON_HELD] = "held (release now: confirm, if asked)",
    [BUTTON_ARMED_PAIR] = "held 5 s (release now: pair)",
    [BUTTON_ARMED_FORGET] = "held 25 s (release now: forget all devices)",
    [BUTTON_CANCELLED] = "held 40 s (cancelled, release)",
};

static void button_task(uint32_t now) {
    if ((int32_t)(now - s_button_next_ms) < 0) return;
    s_button_next_ms = now + BUTTON_POLL_MS;
    button_action_t a = button_update(&s_button, bootsel_pressed(), now);
    button_state_t st;
    if (button_state_changed(&s_button, now, &st) && st != BUTTON_UP) {
        LOG_INFO("button: %s", k_button_says[st]);
    }
    if (a == BUTTON_ACTION_PRESS) {
        (void)app_config_presence_press();
        return;
    }
    if (!s_bt) return; // no radio: nothing to pair or forget
    if (a == BUTTON_ACTION_PAIR) {
        (void)bt_button_pair();
    } else if (a == BUTTON_ACTION_FORGET_ALL) {
        bt_button_forget_all();
        s_confirm_until_ms = now + LED_CONFIRM_MS;
    }
}

static void led_task(uint32_t now) {
    bool pairing = s_bt && bt_pairing_state() != 0u;
    led_mode_t m = led_mode(button_state(&s_button, now), app_config_presence_pending(), pairing,
                            s_confirm_until_ms, now);
    bool on = led_pattern_on(m, now);
    if (on != s_led_on) {
        s_led_on = on;
        status_led_set(on);
    }
}

void app_task(void) {
    uint32_t now = app_now_ms();
    button_task(now);
    led_task(now);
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
