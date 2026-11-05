#include "core/hid_input.h"

#include <string.h>

#include "core/battery.h"

#define USAGE_FIRST_ERROR 0x01u // ErrorRollOver, POSTFail, ErrorUndefined
#define USAGE_LAST_ERROR 0x03u
#define USAGE_FIRST_MODIFIER 0xE0u
#define USAGE_LAST_MODIFIER 0xE7u

int32_t hid_bits(const uint8_t *body, size_t len, uint32_t offset, uint8_t size, bool is_signed) {
    if (size == 0u || size > 32u) return 0;
    uint32_t v = 0;
    for (uint8_t b = 0; b < size; b++) {
        uint32_t bit = offset + b;
        size_t byte = bit / 8u;
        if (byte >= len) break;
        if ((body[byte] >> (bit % 8u)) & 1u) v |= 1u << b;
    }
    if (is_signed && size < 32u && ((v >> (size - 1u)) & 1u)) v |= ~0u << size;
    return (int32_t)v;
}

static void add_key(hid_input_t *o, uint32_t usage) {
    if (usage == 0u || usage > 0xFFu) return;
    if (usage >= USAGE_FIRST_ERROR && usage <= USAGE_LAST_ERROR) {
        o->rollover = true;
    } else if (usage >= USAGE_FIRST_MODIFIER && usage <= USAGE_LAST_MODIFIER) {
        o->mods = (uint8_t)(o->mods | (1u << (usage - USAGE_FIRST_MODIFIER)));
    } else if (o->n_keys < HID_INPUT_KEYS_MAX) {
        for (uint8_t i = 0; i < o->n_keys; i++) {
            if (o->keys[i] == usage) return;
        }
        o->keys[o->n_keys++] = (uint8_t)usage;
    }
}

// Array element value -> usage, 0 if out of the logical range (= none).
static uint32_t array_usage(const hid_field_t *f, int32_t v) {
    if (v < f->lmin || v > f->lmax) return 0;
    return (uint32_t)f->usage + (uint32_t)((int64_t)v - f->lmin);
}

static int16_t clamp16(int32_t v) {
    return (int16_t)(v > INT16_MAX ? INT16_MAX : v < -INT16_MAX ? -INT16_MAX : v);
}

static int8_t clamp8(int32_t v) {
    return (int8_t)(v > INT8_MAX ? INT8_MAX : v < -INT8_MAX ? -INT8_MAX : v);
}

static void decode_field(const hid_field_t *f, const uint8_t *body, size_t len, hid_input_t *o) {
    for (uint8_t i = 0; i < f->count; i++) {
        uint32_t off = (uint32_t)f->offset + (uint32_t)i * f->size;
        int32_t v = hid_bits(body, len, off, f->size, f->is_signed);
        switch (f->kind) {
        case HID_F_KEY_BITS:
            if (v != 0) add_key(o, (uint32_t)f->usage + i);
            break;
        case HID_F_KEY_ARRAY: add_key(o, array_usage(f, v)); break;
        case HID_F_CONSUMER_BIT:
            if (v != 0 && o->consumer == 0u) o->consumer = f->usage;
            break;
        case HID_F_CONSUMER_ARRAY: {
            uint32_t u = array_usage(f, v);
            if (u != 0u && u <= 0xFFFFu && o->consumer == 0u) o->consumer = (uint16_t)u;
            break;
        }
        case HID_F_BUTTONS: {
            o->has_buttons = true;
            uint32_t button = (uint32_t)f->usage + i; // 1-based
            if (v != 0 && button >= 1u && button <= 8u) {
                o->buttons = (uint8_t)(o->buttons | (1u << (button - 1u)));
            }
            break;
        }
        case HID_F_X: o->dx = clamp16(v); break;
        case HID_F_Y: o->dy = clamp16(v); break;
        case HID_F_WHEEL: o->wheel = clamp8(v); break;
        case HID_F_PAN: o->pan = clamp8(v); break;
        case HID_F_APPLE_FN: o->fn = v != 0; break;
        case HID_F_BATTERY_PCT:
        case HID_F_BATTERY_SCALED:
            o->battery = battery_percent(v, f->lmin, f->lmax, f->kind == HID_F_BATTERY_PCT);
            break;
        case HID_F_CHARGING: o->charging = v != 0; break;
        default: break;
        }
    }
}

static uint8_t part_of(uint8_t kind) {
    switch (kind) {
    case HID_F_KEY_BITS:
    case HID_F_KEY_ARRAY:
    case HID_F_APPLE_FN: return HID_IN_KEYBOARD;
    case HID_F_CONSUMER_BIT:
    case HID_F_CONSUMER_ARRAY: return HID_IN_CONSUMER;
    case HID_F_BATTERY_PCT:
    case HID_F_BATTERY_SCALED:
    case HID_F_CHARGING: return HID_IN_BATTERY;
    default: return HID_IN_MOUSE;
    }
}

bool hid_input_decode(const hid_layout_t *l, uint8_t service, uint8_t report_id,
                      const uint8_t *body, size_t len, hid_input_t *out) {
    memset(out, 0, sizeof *out);
    out->battery = BATTERY_UNKNOWN;
    for (uint8_t i = 0; i < l->n_fields && i < HID_FIELDS_MAX; i++) {
        const hid_field_t *f = &l->field[i];
        if (f->service != service || (l->uses_ids && f->report_id != report_id)) continue;
        out->parts |= part_of(f->kind);
        decode_field(f, body, len, out);
    }
    return out->parts != 0u;
}
