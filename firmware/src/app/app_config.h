// Config interface plumbing: request inbox, command environment, response
// and event transmission, deferred reboot, INJECT.
#ifndef APP_APP_CONFIG_H
#define APP_APP_CONFIG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/hub.h"
#include "core/log.h"
#include "core/settings.h"

typedef struct {
    uint32_t cfg_rx;
    uint32_t cfg_tx;
    uint32_t cfg_errors;
} app_counters_t;

void app_config_init(hub_t *hub, settings_t *settings, app_counters_t *counters, bool bt);
// Queues a config-interface event (bt_event_fn).
void app_config_emit(uint8_t event, const uint8_t *payload, size_t len);
void app_config_task(void);
void app_config_on_usb_reset(void);
// A short button press: runs the command waiting for presence, if any.
bool app_config_presence_press(void);
bool app_config_presence_pending(void);
void app_config_log(log_level_t level, const char *line, size_t len);

#endif
