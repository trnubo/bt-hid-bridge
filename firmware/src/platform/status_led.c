#include "platform/status_led.h"

#include "pico/cyw43_arch.h"

static bool s_ready;

void status_led_init(bool cyw43_ready) {
    s_ready = cyw43_ready;
}

void status_led_set(bool on) {
    if (!s_ready) return;
    cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, on);
}
