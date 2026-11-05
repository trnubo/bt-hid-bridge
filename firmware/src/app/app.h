#ifndef APP_APP_H
#define APP_APP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/hub.h"
#include "core/log.h"

// One-time init after the platform (clocks, stdio, CYW43, USB) is up.
// Without the CYW43 there is no Bluetooth and no flash store.
void app_init(bool cyw43_ok);

// Called every main-loop iteration. Must not block.
void app_task(void);

// Log sink: UART plus the config-interface log stream.
void app_log_sink(log_level_t level, const char *line, size_t len);

uint32_t app_now_ms(void);
// Duration of one main-loop pass (GET_STATS).
void app_loop_record(uint32_t loop_us);
void app_save_settings(void);

// Hooks for the USB adapter (usb/usb_hid.c).
hub_t *app_hub(void);
void app_on_usb_reset(void); // mount, unmount or re-enumeration
void app_config_rx(const uint8_t *buf, size_t len);

#endif
