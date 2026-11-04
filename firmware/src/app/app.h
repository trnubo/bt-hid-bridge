#ifndef APP_APP_H
#define APP_APP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/log.h"
#include "core/usb_state.h"

// One-time init after the platform (clocks, stdio, CYW43, USB) is up.
void app_init(void);

// Called every main-loop iteration. Must not block.
void app_task(void);

// Log sink: UART plus the config-interface log stream.
void app_log_sink(log_level_t level, const char *line, size_t len);

// Hooks for the USB adapter (usb/usb_hid.c).
usb_state_t *app_usb_state(void);
void app_on_usb_reset(void); // mount, unmount or re-enumeration
void app_on_leds_changed(void);
void app_config_rx(const uint8_t *buf, size_t len);

#endif
