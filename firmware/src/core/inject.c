#include "core/inject.h"

#include <string.h>

#define MAX_KEYS (PROTO_PAYLOAD_MAX - 3u)

void inject_init(inject_t *inj) {
    memset(inj, 0, sizeof *inj);
}

// INJECT may only drive the virtual devices it created.
static bool virtual_slot(hub_t *hub, uint8_t slot) {
    const device_t *d = devices_get(&hub->devices, slot);
    return d != NULL && d->kind == DEV_KIND_VIRTUAL;
}

static proto_st_t op_mouse(hub_t *hub, const uint8_t *p, size_t n, uint32_t now_ms) {
    if (n != 9u) return PROTO_ST_BAD_LENGTH;
    int16_t dx = (int16_t)proto_get_u16(p + 3);
    int16_t dy = (int16_t)proto_get_u16(p + 5);
    hub_mouse(hub, p[1], p[2], dx, dy, (int8_t)p[7], (int8_t)p[8], now_ms);
    return PROTO_ST_OK;
}

static proto_st_t op_schedule(inject_t *inj, const uint8_t *p, size_t n, uint32_t now_ms) {
    if (n != 5u) return PROTO_ST_BAD_LENGTH;
    if (p[2] == 0u) return PROTO_ST_BAD_VALUE;
    inj->armed = true;
    inj->pressed = false;
    inj->slot = p[1];
    inj->at_ms = now_ms + (uint32_t)p[2] * 1000u;
    inj->mods = p[3];
    inj->key = p[4];
    return PROTO_ST_OK;
}

proto_st_t inject_handle(inject_t *inj, hub_t *hub, const uint8_t *req, size_t len,
                         uint8_t *resp, size_t *resp_len, uint32_t now_ms) {
    *resp_len = 0;
    if (len < 1u) return PROTO_ST_BAD_LENGTH;
    const uint8_t op = req[0];

    if (op == INJECT_OP_CONNECT) {
        if (len != 1u) return PROTO_ST_BAD_LENGTH;
        int slot = hub_connect(hub, DEV_KIND_VIRTUAL);
        if (slot < 0) return PROTO_ST_BUSY;
        resp[0] = (uint8_t)slot;
        *resp_len = 1;
        return PROTO_ST_OK;
    }
    if (len < 2u) return PROTO_ST_BAD_LENGTH;
    const uint8_t slot = req[1];

    if (op == INJECT_OP_GET) {
        const device_t *d = devices_get(&hub->devices, slot);
        if (len != 2u) return PROTO_ST_BAD_LENGTH;
        resp[0] = d != NULL ? (uint8_t)d->kind : (uint8_t)DEV_KIND_NONE;
        resp[1] = d != NULL ? d->leds : 0u;
        *resp_len = 2;
        return PROTO_ST_OK;
    }
    if (!virtual_slot(hub, slot)) return PROTO_ST_BAD_VALUE;

    switch (op) {
    case INJECT_OP_KEYBOARD:
        if (len < 3u || len - 3u > MAX_KEYS) return PROTO_ST_BAD_LENGTH;
        hub_keyboard(hub, slot, req[2], req + 3, len - 3u, now_ms);
        return PROTO_ST_OK;
    case INJECT_OP_CONSUMER:
        if (len != 4u) return PROTO_ST_BAD_LENGTH;
        hub_consumer(hub, slot, proto_get_u16(req + 2), now_ms);
        return PROTO_ST_OK;
    case INJECT_OP_MOUSE:
        return op_mouse(hub, req, len, now_ms);
    case INJECT_OP_DISCONNECT:
        if (len != 2u) return PROTO_ST_BAD_LENGTH;
        hub_disconnect(hub, slot);
        if (inj->armed && inj->slot == slot) inj->armed = false;
        return PROTO_ST_OK;
    case INJECT_OP_SCHEDULE:
        return op_schedule(inj, req, len, now_ms);
    default:
        return PROTO_ST_BAD_VALUE;
    }
}

void inject_task(inject_t *inj, hub_t *hub, uint32_t now_ms) {
    if (!inj->armed || (int32_t)(now_ms - inj->at_ms) < 0) return;
    if (!virtual_slot(hub, inj->slot)) {
        inj->armed = false;
        return;
    }
    if (!inj->pressed) {
        hub_keyboard(hub, inj->slot, inj->mods, &inj->key, 1, now_ms);
        inj->pressed = true;
        inj->at_ms = now_ms + INJECT_SCHEDULE_HOLD_MS;
    } else {
        hub_keyboard(hub, inj->slot, 0, NULL, 0, now_ms);
        inj->armed = false;
    }
}
