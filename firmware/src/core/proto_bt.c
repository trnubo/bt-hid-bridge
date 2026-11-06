#include "core/proto_bt.h"

#include <string.h>

#include "core/proto.h"

static void put_u24(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
}

static size_t put_str(uint8_t *p, const char *s, size_t max) {
    if (s == NULL) return 0;
    size_t n = strlen(s);
    if (n > max) n = max;
    memcpy(p, s, n);
    return n;
}

size_t proto_scan_result_encode(const uint8_t addr[6], uint8_t atype, uint32_t cod, int8_t rssi,
                                const char *name, uint8_t *out) {
    memcpy(out, addr, PROTO_ADDR_LEN);
    out[6] = atype;
    put_u24(out + 7, cod);
    out[10] = (uint8_t)rssi;
    return 11u + put_str(out + 11, name, PROTO_SCAN_NAME_MAX);
}

size_t proto_passkey_encode(const uint8_t addr[6], uint32_t passkey, uint8_t *out) {
    memcpy(out, addr, PROTO_ADDR_LEN);
    proto_put_u32(out + 6, passkey);
    return 10u;
}

size_t proto_pin_encode(const uint8_t addr[6], const char *pin, uint8_t *out) {
    memcpy(out, addr, PROTO_ADDR_LEN);
    return 6u + put_str(out + 6, pin, 16u);
}

size_t proto_device_state_encode(const uint8_t addr[6], uint8_t state, uint8_t status,
                                 uint8_t slot, uint8_t *out) {
    memcpy(out, addr, PROTO_ADDR_LEN);
    out[6] = state;
    out[7] = status;
    out[8] = slot;
    return 9u;
}

size_t proto_device_entry_encode(uint8_t total, uint8_t index, const bond_t *b,
                                 const proto_device_info_t *info, uint8_t *out) {
    out[0] = total;
    out[1] = index;
    memcpy(out + 2, b->addr, PROTO_ADDR_LEN);
    out[8] = b->atype;
    put_u24(out + 9, b->cod);
    out[12] = info->flags;
    out[13] = info->slot;
    out[14] = info->battery;
    proto_put_u16(out + 15, info->battery_age_s);
    out[17] = info->security;
    out[18] = info->key_size;
    out[19] = info->mm;
    return 20u + put_str(out + 20, b->name, BOND_NAME_MAX);
}

size_t proto_battery_encode(const uint8_t addr[6], uint8_t level, bool charging, uint8_t *out) {
    memcpy(out, addr, PROTO_ADDR_LEN);
    out[6] = level;
    out[7] = charging ? PROTO_BATTERY_CHARGING : 0u;
    return 8u;
}
