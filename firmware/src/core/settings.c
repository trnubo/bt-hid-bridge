#include "core/settings.h"

#include <stdbool.h>

#include "core/apple_fn.h"
#include "core/log.h"
#include "core/magic_mouse.h"

typedef struct {
    uint8_t id;
    uint8_t size; // 1 or 2 bytes
    uint16_t min;
    uint16_t max;
    uint16_t def;
} setting_desc_t;

// Supervision timeouts: BLE allows 100 ms..32 s; below ~500 ms links drop on
// ordinary interference, so that is the floor. Tuned in M5.
static const setting_desc_t k_settings[] = {
    {SETTING_FORCE_6KRO, 1, 0, 1, 0},
    {SETTING_CLASSIC_SUPERVISION_MS, 2, 500, 32000, 2000},
    {SETTING_BLE_SUPERVISION_MS, 2, 500, 32000, 2000},
    {SETTING_LOG_LEVEL, 1, LOG_LEVEL_DEBUG, LOG_LEVEL_NONE, LOG_LEVEL_INFO},
    {SETTING_CLASSIC_LED_MODE, 1, 0, 4, 0},
    {SETTING_CLASSIC_RECONNECT, 1, 0, 1, 1},
    {SETTING_REPORT_PROTOCOL, 1, 0, 1, 1},
    {SETTING_APPLE_FN_MODE, 1, 0, APPLE_FN_MODE_MAX, APPLE_FN_MEDIA_FIRST},
    {SETTING_MAGIC_MOUSE_SCROLL, 1, 0, MM_SPEED_MAX, MM_SPEED_DEFAULT},
    {SETTING_MAGIC_MOUSE_MIDDLE, 1, 0, 1, 0},
};
#define SETTINGS_COUNT (sizeof k_settings / sizeof k_settings[0])

static const setting_desc_t *find(uint8_t id) {
    for (size_t i = 0; i < SETTINGS_COUNT; i++) {
        if (k_settings[i].id == id) return &k_settings[i];
    }
    return NULL;
}

static uint16_t get_value(const settings_t *s, uint8_t id) {
    switch (id) {
    case SETTING_FORCE_6KRO: return s->force_6kro;
    case SETTING_CLASSIC_SUPERVISION_MS: return s->classic_supervision_ms;
    case SETTING_BLE_SUPERVISION_MS: return s->ble_supervision_ms;
    case SETTING_LOG_LEVEL: return s->log_level;
    case SETTING_CLASSIC_LED_MODE: return s->classic_led_mode;
    case SETTING_CLASSIC_RECONNECT: return s->classic_reconnect;
    case SETTING_REPORT_PROTOCOL: return s->report_protocol;
    case SETTING_APPLE_FN_MODE: return s->apple_fn_mode;
    case SETTING_MAGIC_MOUSE_SCROLL: return s->magic_mouse_scroll;
    case SETTING_MAGIC_MOUSE_MIDDLE: return s->magic_mouse_middle;
    default: return 0;
    }
}

static void put_value(settings_t *s, uint8_t id, uint16_t v) {
    switch (id) {
    case SETTING_FORCE_6KRO: s->force_6kro = (uint8_t)v; break;
    case SETTING_CLASSIC_SUPERVISION_MS: s->classic_supervision_ms = v; break;
    case SETTING_BLE_SUPERVISION_MS: s->ble_supervision_ms = v; break;
    case SETTING_LOG_LEVEL: s->log_level = (uint8_t)v; break;
    case SETTING_CLASSIC_LED_MODE: s->classic_led_mode = (uint8_t)v; break;
    case SETTING_CLASSIC_RECONNECT: s->classic_reconnect = (uint8_t)v; break;
    case SETTING_REPORT_PROTOCOL: s->report_protocol = (uint8_t)v; break;
    case SETTING_APPLE_FN_MODE: s->apple_fn_mode = (uint8_t)v; break;
    case SETTING_MAGIC_MOUSE_SCROLL: s->magic_mouse_scroll = (uint8_t)v; break;
    case SETTING_MAGIC_MOUSE_MIDDLE: s->magic_mouse_middle = (uint8_t)v; break;
    default: break;
    }
}

void settings_defaults(settings_t *s) {
    for (size_t i = 0; i < SETTINGS_COUNT; i++) {
        put_value(s, k_settings[i].id, k_settings[i].def);
    }
}

proto_st_t settings_set(settings_t *s, uint8_t id, const uint8_t *value, size_t len) {
    const setting_desc_t *d = find(id);
    if (d == NULL) return PROTO_ST_UNSUPPORTED;
    if (len != d->size) return PROTO_ST_BAD_LENGTH;
    uint16_t v = d->size == 1 ? value[0] : proto_get_u16(value);
    if (v < d->min || v > d->max) return PROTO_ST_BAD_VALUE;
    put_value(s, id, v);
    return PROTO_ST_OK;
}

size_t settings_encode_one(const settings_t *s, uint8_t id, uint8_t *out, size_t cap) {
    const setting_desc_t *d = find(id);
    if (d == NULL || cap < 2u + d->size) return 0;
    uint16_t v = get_value(s, id);
    out[0] = id;
    out[1] = d->size;
    if (d->size == 1) {
        out[2] = (uint8_t)v;
    } else {
        proto_put_u16(out + 2, v);
    }
    return 2u + d->size;
}

size_t settings_encode_all(const settings_t *s, uint8_t *out, size_t cap) {
    size_t used = 0;
    for (size_t i = 0; i < SETTINGS_COUNT; i++) {
        size_t n = settings_encode_one(s, k_settings[i].id, out + used, cap - used);
        if (n == 0) break;
        used += n;
    }
    return used;
}
