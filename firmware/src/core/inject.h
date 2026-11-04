// INJECT command (debug builds): virtual devices in the same device table as
// Bluetooth devices, so the whole pipeline can be tested over USB.
// Payload layouts are in protocol/PROTOCOL.md.
#ifndef CORE_INJECT_H
#define CORE_INJECT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/hub.h"
#include "core/proto.h"

enum {
    INJECT_OP_CONNECT = 1,    // -> [slot]
    INJECT_OP_KEYBOARD = 2,   // [slot][mods][keys...]
    INJECT_OP_CONSUMER = 3,   // [slot][usage u16]
    INJECT_OP_MOUSE = 4,      // [slot][buttons][dx i16][dy i16][wheel i8][pan i8]
    INJECT_OP_DISCONNECT = 5, // [slot]
    INJECT_OP_GET = 6,        // [slot] -> [kind][leds]
    INJECT_OP_SCHEDULE = 7,   // [slot][delay s][mods][key]: press later, release after
                              // INJECT_SCHEDULE_HOLD_MS (wakeup testing)
};

#define INJECT_SCHEDULE_HOLD_MS 100u

typedef struct {
    bool armed;
    bool pressed;
    uint8_t slot, mods, key;
    uint32_t at_ms;
} inject_t;

void inject_init(inject_t *inj);

// `req` is the INJECT request payload; on OK, `resp` gets the response payload.
proto_st_t inject_handle(inject_t *inj, hub_t *hub, const uint8_t *req, size_t len,
                         uint8_t *resp, size_t *resp_len, uint32_t now_ms);

// Runs the scheduled key. Call from the main loop.
void inject_task(inject_t *inj, hub_t *hub, uint32_t now_ms);

#endif
