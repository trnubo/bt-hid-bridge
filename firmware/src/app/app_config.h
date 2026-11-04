// Config interface plumbing: request inbox, command environment, response
// and event transmission, deferred reboot.
#ifndef APP_APP_CONFIG_H
#define APP_APP_CONFIG_H

#include <stddef.h>
#include <stdint.h>

#include "core/frame_queue.h"
#include "core/log.h"
#include "core/settings.h"
#include "core/usb_state.h"

typedef struct {
    uint32_t reports_in;
    uint32_t reports_out;
    uint32_t reports_dropped;
    uint32_t cfg_rx;
    uint32_t cfg_tx;
    uint32_t cfg_errors;
} app_counters_t;

void app_config_init(usb_state_t *usb, settings_t *settings, app_counters_t *counters);
void app_config_task(void);
void app_config_on_usb_reset(void);
void app_config_log(log_level_t level, const char *line, size_t len);

#endif
