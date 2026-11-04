// Status LED. On the Pico 2 W the LED hangs off the CYW43 chip, so
// it only works once cyw43_arch_init() has succeeded; otherwise it is a no-op.
#ifndef PLATFORM_STATUS_LED_H
#define PLATFORM_STATUS_LED_H

#include <stdbool.h>

void status_led_init(bool cyw43_ready);
void status_led_set(bool on);

#endif
