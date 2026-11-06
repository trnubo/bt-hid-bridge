#include "core/presence.h"

#include <string.h>

#include "core/proto_payload.h"

void presence_init(presence_t *p) {
    memset(p, 0, sizeof *p);
}

bool presence_needed(const proto_frame_t *req) {
    if (req->type != PROTO_TYPE_REQUEST) return false;
    switch (req->cmd) {
    case PROTO_CMD_PAIR: return req->len >= 6u && req->len <= 8u;
    case PROTO_CMD_FORGET: return req->len == 6u;
    case PROTO_CMD_REBOOT_BOOTSEL:
    case PROTO_CMD_FACTORY_RESET: return req->len == 0u;
    default: return false;
    }
}

bool presence_hold(presence_t *p, const proto_frame_t *req, uint32_t now_ms) {
    if (p->pending) return false;
    p->pending = true;
    p->req = *req;
    p->deadline_ms = now_ms + PRESENCE_TIMEOUT_MS;
    return true;
}

bool presence_confirm(presence_t *p, proto_frame_t *out) {
    if (!p->pending) return false;
    p->pending = false;
    *out = p->req;
    return true;
}

bool presence_expired(presence_t *p, uint32_t now_ms, proto_frame_t *out) {
    if (!p->pending || (int32_t)(now_ms - p->deadline_ms) < 0) return false;
    p->pending = false;
    *out = p->req;
    return true;
}

size_t presence_event_encode(uint8_t cmd, uint8_t timeout_s, uint8_t out[2]) {
    out[0] = cmd;
    out[1] = timeout_s;
    return 2;
}
