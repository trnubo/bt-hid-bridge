// Config protocol command dispatch. Everything platform-specific comes in
// through cmd_env_t so the handler can be tested on the host.
#ifndef CORE_CMD_H
#define CORE_CMD_H

#include <stdbool.h>

#include "core/proto.h"
#include "core/proto_payload.h"
#include "core/settings.h"

// Bluetooth device management (M3). Addresses: 6 bytes, MSB first.
typedef struct {
    proto_st_t (*scan_start)(uint8_t duration_s);
    proto_st_t (*scan_stop)(void);
    // atype: bt_atype_t, or 0xFF = as seen in the last scan (PAIR without it).
    // flags: PROTO_PAIR_ALLOW_LEGACY.
    proto_st_t (*pair)(const uint8_t addr[6], uint8_t atype, uint8_t flags);
    proto_st_t (*forget)(const uint8_t addr[6]); // ff:ff:ff:ff:ff:ff = all
    proto_st_t (*list_device)(uint8_t index, uint8_t *out, size_t *len);
} cmd_bt_t;

typedef struct {
    void (*get_info)(proto_info_t *info);
    void (*get_status)(proto_status_t *st);
    // Fills the stats, then starts a new window if `reset`.
    void (*get_stats)(proto_stats_t *st, bool reset);
    // Called after the OK response is built; the app reboots once it is sent.
    void (*request_reboot)(bool bootsel);
    // FACTORY_RESET: forget every bond, settings back to defaults (saved).
    // The handler then requests a reboot.
    void (*factory_reset)(void);
    void (*set_log_subscribed)(bool on);
    // Called after a setting changed, so the app can apply it.
    void (*setting_changed)(uint8_t id);
    // INJECT handler; NULL when not compiled in (-> UNSUPPORTED).
    proto_st_t (*inject)(const uint8_t *req, size_t len, uint8_t *resp, size_t *resp_len);
    const cmd_bt_t *bt; // NULL: Bluetooth commands return UNSUPPORTED
    settings_t *settings;
} cmd_env_t;

// Handles one decoded frame. Returns true if `resp` should be sent; false
// for frames that aren't requests (the caller counts those as errors).
bool cmd_handle(const cmd_env_t *env, const proto_frame_t *req, proto_frame_t *resp);

#endif
