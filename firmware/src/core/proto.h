// Config protocol (vendor HID interface). See protocol/PROTOCOL.md.
// Every report is 64 bytes: type, cmd, seq, status, len, payload[59].
#ifndef CORE_PROTO_H
#define CORE_PROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PROTO_VERSION 2u
#define PROTO_FRAME_SIZE 64u
#define PROTO_HEADER_SIZE 5u
#define PROTO_PAYLOAD_MAX (PROTO_FRAME_SIZE - PROTO_HEADER_SIZE)

typedef enum {
    PROTO_TYPE_REQUEST = 1,
    PROTO_TYPE_RESPONSE = 2,
    PROTO_TYPE_EVENT = 3,
} proto_type_t;

typedef enum {
    PROTO_CMD_GET_INFO = 0x01,
    PROTO_CMD_GET_STATUS = 0x02,
    PROTO_CMD_LOG_SUBSCRIBE = 0x03,
    PROTO_CMD_REBOOT = 0x04,
    PROTO_CMD_REBOOT_BOOTSEL = 0x05,
    PROTO_CMD_GET_SETTINGS = 0x06,
    PROTO_CMD_SET_SETTING = 0x07,
    PROTO_CMD_INJECT = 0x10, // debug builds (BRIDGE_ENABLE_INJECT)
    // 0x20.. SCAN_START, SCAN_STOP, PAIR, FORGET, LIST_DEVICES (M3)
} proto_cmd_t;

typedef enum {
    PROTO_EVT_LOG = 0x01,
    // 0x02 SCAN_RESULT, 0x03 PAIRING_PASSKEY, 0x04 PAIRING_PIN, 0x05 DEVICE_STATE
} proto_event_t;

typedef enum {
    PROTO_ST_OK = 0,
    PROTO_ST_UNKNOWN_CMD = 1,
    PROTO_ST_BAD_LENGTH = 2,
    PROTO_ST_BAD_VALUE = 3,
    PROTO_ST_UNSUPPORTED = 4,
    PROTO_ST_BUSY = 5,
} proto_st_t;

typedef struct {
    uint8_t type;
    uint8_t cmd;
    uint8_t seq;
    uint8_t status;
    uint8_t len;
    uint8_t payload[PROTO_PAYLOAD_MAX];
} proto_frame_t;

typedef enum {
    PROTO_OK = 0,
    PROTO_ERR_SHORT,  // fewer bytes than a header
    PROTO_ERR_TYPE,   // unknown frame type
    PROTO_ERR_LEN,    // len exceeds payload space or received bytes
} proto_err_t;

proto_err_t proto_decode(const uint8_t *buf, size_t n, proto_frame_t *out);
// Writes exactly PROTO_FRAME_SIZE bytes; unused payload bytes are zero.
void proto_encode(const proto_frame_t *f, uint8_t out[PROTO_FRAME_SIZE]);

// Starts a response to `req`: same cmd and seq, empty payload.
void proto_response_init(proto_frame_t *resp, const proto_frame_t *req, proto_st_t status);

// Little-endian helpers for payload layouts.
void proto_put_u16(uint8_t *p, uint16_t v);
void proto_put_u32(uint8_t *p, uint32_t v);
uint16_t proto_get_u16(const uint8_t *p);

#endif
