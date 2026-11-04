#include "core/proto.h"

#include <string.h>

proto_err_t proto_decode(const uint8_t *buf, size_t n, proto_frame_t *out) {
    if (n < PROTO_HEADER_SIZE) return PROTO_ERR_SHORT;
    if (buf[0] < PROTO_TYPE_REQUEST || buf[0] > PROTO_TYPE_EVENT) return PROTO_ERR_TYPE;
    uint8_t len = buf[4];
    if (len > PROTO_PAYLOAD_MAX || len > n - PROTO_HEADER_SIZE) return PROTO_ERR_LEN;

    memset(out, 0, sizeof *out);
    out->type = buf[0];
    out->cmd = buf[1];
    out->seq = buf[2];
    out->status = buf[3];
    out->len = len;
    memcpy(out->payload, buf + PROTO_HEADER_SIZE, len);
    return PROTO_OK;
}

void proto_encode(const proto_frame_t *f, uint8_t out[PROTO_FRAME_SIZE]) {
    uint8_t len = f->len <= PROTO_PAYLOAD_MAX ? f->len : (uint8_t)PROTO_PAYLOAD_MAX;
    memset(out, 0, PROTO_FRAME_SIZE);
    out[0] = f->type;
    out[1] = f->cmd;
    out[2] = f->seq;
    out[3] = f->status;
    out[4] = len;
    memcpy(out + PROTO_HEADER_SIZE, f->payload, len);
}

void proto_response_init(proto_frame_t *resp, const proto_frame_t *req, proto_st_t status) {
    memset(resp, 0, sizeof *resp);
    resp->type = PROTO_TYPE_RESPONSE;
    resp->cmd = req->cmd;
    resp->seq = req->seq;
    resp->status = (uint8_t)status;
}

void proto_put_u16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

void proto_put_u32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

uint16_t proto_get_u16(const uint8_t *p) {
    return (uint16_t)(p[0] | (p[1] << 8));
}
