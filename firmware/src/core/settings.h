// Runtime settings, read and written over the config protocol.
// RAM only in M1; persisted in the BTstack TLV store from M3.
#ifndef CORE_SETTINGS_H
#define CORE_SETTINGS_H

#include <stddef.h>
#include <stdint.h>

#include "core/proto.h"

typedef enum {
    SETTING_FORCE_6KRO = 1,             // u8 0/1
    SETTING_CLASSIC_SUPERVISION_MS = 2, // u16 ms
    SETTING_BLE_SUPERVISION_MS = 3,     // u16 ms
    SETTING_LOG_LEVEL = 4,              // u8 log_level_t (UART and log stream)
    SETTING_CLASSIC_LED_MODE = 5,       // u8 0 auto, 1..4 forced (bt_led_format_t + 1)
    SETTING_CLASSIC_RECONNECT = 6,      // u8 0/1: page bonded Classic devices (M5)
    SETTING_REPORT_PROTOCOL = 7,        // u8 0/1: report protocol with descriptors (M6); 0 = boot only
    SETTING_APPLE_FN_MODE = 8,          // u8 0..2, see core/apple_fn.h (M6)
    SETTING_MAGIC_MOUSE_SCROLL = 9,     // u8 0 off, 1..63 speed (M9, core/magic_mouse.h)
    SETTING_MAGIC_MOUSE_MIDDLE = 10,    // u8 0/1: middle click from the finger position (M9)
} setting_id_t;

typedef struct {
    uint8_t force_6kro;
    uint16_t classic_supervision_ms;
    uint16_t ble_supervision_ms;
    uint8_t log_level;
    uint8_t classic_led_mode;
    uint8_t classic_reconnect;
    uint8_t report_protocol;
    uint8_t apple_fn_mode;
    uint8_t magic_mouse_scroll;
    uint8_t magic_mouse_middle;
} settings_t;

void settings_defaults(settings_t *s);

// Value is little-endian, `len` must equal the setting's size.
proto_st_t settings_set(settings_t *s, uint8_t id, const uint8_t *value, size_t len);

// Encodes one entry as [id][size][value LE]. Returns bytes written, 0 if
// `id` is unknown or `cap` too small.
size_t settings_encode_one(const settings_t *s, uint8_t id, uint8_t *out, size_t cap);

// Encodes every setting, in id order (GET_SETTINGS payload).
size_t settings_encode_all(const settings_t *s, uint8_t *out, size_t cap);

#endif
