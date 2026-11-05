// Presence confirmation (SPEC M10, SECURITY.md SEC-36): commands that could
// let host software take over the bridge (pair a device, forget bonds,
// reboot into the bootloader) wait for a short press of the BOOTSEL button.
//
// The request is held here; the bridge sends a PRESENCE_REQUIRED event at
// once, then the response when the button is pressed (the command runs) or
// after PRESENCE_TIMEOUT_MS (status DENIED). Other commands are answered
// meanwhile. One held request at a time: another sensitive one is BUSY.
#ifndef CORE_PRESENCE_H
#define CORE_PRESENCE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/proto.h"

#define PRESENCE_TIMEOUT_MS 10000u

typedef struct {
    bool pending;
    proto_frame_t req;
    uint32_t deadline_ms;
} presence_t;

void presence_init(presence_t *p);

// A well-formed request of a command that needs a press. Malformed ones
// aren't held: they get their error at once.
bool presence_needed(const proto_frame_t *req);

// Holds `req` until a press or the timeout. False if one is already held.
bool presence_hold(presence_t *p, const proto_frame_t *req, uint32_t now_ms);

// The button was pressed: true and the held request (run it now), if any.
bool presence_confirm(presence_t *p, proto_frame_t *out);

// PRESENCE_REQUIRED event payload: [cmd][timeout_s]. Returns its length.
size_t presence_event_encode(uint8_t cmd, uint8_t timeout_s, uint8_t out[2]);

// True and the held request once its time is up (answer it DENIED).
bool presence_expired(presence_t *p, uint32_t now_ms, proto_frame_t *out);

#endif
