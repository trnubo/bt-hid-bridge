// Config protocol command dispatch. Everything platform-specific comes in
// through cmd_env_t so the handler can be tested on the host.
#ifndef CORE_CMD_H
#define CORE_CMD_H

#include <stdbool.h>

#include "core/proto.h"
#include "core/proto_payload.h"
#include "core/settings.h"

typedef struct {
    void (*get_info)(proto_info_t *info);
    void (*get_status)(proto_status_t *st);
    // Called after the OK response is built; the app reboots once it is sent.
    void (*request_reboot)(bool bootsel);
    void (*set_log_subscribed)(bool on);
    // Called after a setting changed, so the app can apply it.
    void (*setting_changed)(uint8_t id);
    // INJECT handler; NULL when not compiled in (-> UNSUPPORTED).
    proto_st_t (*inject)(const uint8_t *req, size_t len, uint8_t *resp, size_t *resp_len);
    settings_t *settings;
} cmd_env_t;

// Handles one decoded frame. Returns true if `resp` should be sent; false
// for frames that aren't requests (the caller counts those as errors).
bool cmd_handle(const cmd_env_t *env, const proto_frame_t *req, proto_frame_t *resp);

#endif
