// Config protocol (vendor HID interface). See protocol/PROTOCOL.md.
// Every report is 64 bytes: type, cmd, seq, status, len, payload[59].
#ifndef CORE_PROTO_H
#define CORE_PROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PROTO_VERSION 10u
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
    PROTO_CMD_GET_STATS = 0x08,
    PROTO_CMD_FACTORY_RESET = 0x09, // bonds and settings; needs presence
    PROTO_CMD_INJECT = 0x10, // debug builds (BRIDGE_ENABLE_INJECT)
    PROTO_CMD_SCAN_START = 0x20,
    PROTO_CMD_SCAN_STOP = 0x21,
    PROTO_CMD_PAIR = 0x22,
    PROTO_CMD_FORGET = 0x23,
    PROTO_CMD_LIST_DEVICES = 0x24,
} proto_cmd_t;

typedef enum {
    PROTO_EVT_LOG = 0x01,
    PROTO_EVT_SCAN_RESULT = 0x02,
    PROTO_EVT_PAIRING_PASSKEY = 0x03,
    PROTO_EVT_PAIRING_PIN = 0x04,
    PROTO_EVT_DEVICE_STATE = 0x05,
    PROTO_EVT_BATTERY = 0x06,
    PROTO_EVT_PRESENCE_REQUIRED = 0x07, // [cmd][timeout_s]: press BOOTSEL to confirm (M10)
} proto_event_t;

typedef enum {
    PROTO_ST_OK = 0,
    PROTO_ST_UNKNOWN_CMD = 1,
    PROTO_ST_BAD_LENGTH = 2,
    PROTO_ST_BAD_VALUE = 3,
    PROTO_ST_UNSUPPORTED = 4,
    PROTO_ST_BUSY = 5,
    PROTO_ST_DENIED = 6, // presence not confirmed in time (M10)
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
