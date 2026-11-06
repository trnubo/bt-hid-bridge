// The config protocol's Bluetooth commands (SCAN, PAIR, FORGET,
// LIST_DEVICES) and the BOOTSEL button actions. Translation only; policy in
// core/pairing.c and core/bonds.c.
#include <string.h>

#include "bt/bt_internal.h"
#include "btstack.h"
#include "core/link_sec.h"
#include "core/log.h"
#include "core/proto_bt.h"

static proto_st_t cmd_forget(const uint8_t addr[6]);

bool bt_button_pair(void) {
    if (bt_ctx.state != BT_STATE_WORKING) return false;
    proto_st_t st = pairing_auto_start(&bt_ctx.pairing, bt_now_ms());
    LOG_INFO("button: pairing the first device found in pairing mode (%s)",
             st == PROTO_ST_OK ? "scanning 30 s" : "busy");
    return st == PROTO_ST_OK;
}

void bt_button_forget_all(void) {
    static const uint8_t all[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    LOG_INFO("button: forgetting all %u device(s)", bt_ctx.bonds.count);
    (void)cmd_forget(all);
}

// --- cmd_bt_t ---------------------------------------------------------------

static proto_st_t cmd_scan_start(uint8_t duration_s) {
    if (bt_ctx.state != BT_STATE_WORKING) return PROTO_ST_BUSY;
    return pairing_scan_start(&bt_ctx.pairing, duration_s, bt_now_ms());
}

static proto_st_t cmd_scan_stop(void) {
    return pairing_scan_stop(&bt_ctx.pairing);
}

static proto_st_t cmd_pair(const uint8_t addr[6], uint8_t atype, uint8_t flags) {
    if (bt_ctx.state != BT_STATE_WORKING) return PROTO_ST_BUSY;
    if (bt_conn_by_addr(&bt_ctx.conns, addr) != NULL) return PROTO_ST_BAD_VALUE;
    proto_st_t st = pairing_pair(&bt_ctx.pairing, addr, atype,
                                 (flags & PROTO_PAIR_ALLOW_LEGACY) != 0u, bt_now_ms());
    if (st != PROTO_ST_OK) return st;
    // PAIR always pairs afresh: a keyboard that was reset has lost its half
    // of the old keys, and re-encrypting with ours would fail. Also when no
    // bond record exists: an earlier attempt may have left a key behind.
    // (The link only comes up later in the run loop, before any security step.)
    bd_addr_t a;
    memcpy(a, addr, 6);
    if (bt_atype_is_le(bt_ctx.pairing.target_atype)) {
        gap_delete_bonding(bt_ctx.pairing.target_atype == BT_ATYPE_LE_PUBLIC
                               ? BD_ADDR_TYPE_LE_PUBLIC
                               : BD_ADDR_TYPE_LE_RANDOM,
                           a);
    } else {
        gap_drop_link_key_for_bd_addr(a);
    }
    LOG_INFO("pairing with %s%s", bd_addr_to_str(addr),
             bt_ctx.pairing.allow_legacy ? " (legacy PIN allowed)" : "");
    return PROTO_ST_OK;
}

void bt_forget_one(const uint8_t addr[6]) {
    bd_addr_t a;
    memcpy(a, addr, 6);
    const bond_t *b = bonds_find(&bt_ctx.bonds, a);
    if (b != NULL && bt_atype_is_le(b->atype)) {
        bt_le_forget(a, b->atype);
    } else {
        bt_classic_hid_disconnect_addr(a);
        gap_drop_link_key_for_bd_addr(a);
    }
    bonds_remove(&bt_ctx.bonds, a);
    reconnect_cancel(&bt_ctx.reconnect, a);
    bt_le_refresh_reconnect();
    battery_table_forget(&bt_ctx.batteries, a);
    bt_emit_device_state(a, DEV_STATE_FORGOTTEN, 0, 0xFF);
    LOG_INFO("forgot %s", bd_addr_to_str(a));
}

static proto_st_t cmd_forget(const uint8_t addr[6]) {
    static const uint8_t all[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    if (memcmp(addr, all, 6) == 0) {
        while (bt_ctx.bonds.count > 0) bt_forget_one(bt_ctx.bonds.entry[0].addr);
        gap_delete_all_link_keys();
    } else {
        if (bonds_find(&bt_ctx.bonds, addr) == NULL) return PROTO_ST_BAD_VALUE;
        bt_forget_one(addr);
    }
    bt_save_bonds();
    return PROTO_ST_OK;
}

// What the pairing achieved (SEC-16), from BTstack's key stores: the
// Classic link key type, or the LE key's flags. Key size: the live Classic
// link's, or the stored LE key's.
static void bond_security(const bond_t *b, const bt_conn_t *c, proto_device_info_t *info) {
    if (bt_atype_is_le(b->atype)) {
        info->security = bt_le_bond_security(b->addr, &info->key_size);
        return;
    }
    bd_addr_t a;
    memcpy(a, b->addr, 6);
    link_key_t key;
    link_key_type_t type;
    info->security = gap_get_link_key_for_bd_addr(a, key, &type) ? link_sec_from_key_type((uint8_t)type) : 0u;
    info->key_size = c != NULL ? gap_encryption_key_size(c->con_handle) : 0u;
}

static uint8_t mm_byte(const bt_conn_t *c) {
    if (c == NULL || c->mm_state == PROTO_MM_NONE) return PROTO_MM_NONE;
    return (uint8_t)(c->mm_state | (c->hid.mm.mt_seen ? PROTO_MM_REPORTS : 0u));
}

static proto_st_t cmd_list_device(uint8_t index, uint8_t *out, size_t *len) {
    if (index >= bt_ctx.bonds.count) {
        // Past the end (or no bonds): just the total.
        out[0] = bt_ctx.bonds.count;
        out[1] = index;
        *len = 2;
        return PROTO_ST_OK;
    }
    const bond_t *b = &bt_ctx.bonds.entry[index];
    const bt_conn_t *c = bt_conn_by_addr(&bt_ctx.conns, b->addr);
    proto_device_info_t info = {.slot = c != NULL ? c->slot : 0xFFu};
    if (c != NULL) {
        info.flags = PROTO_DEVICE_CONNECTED;
        if (c->report_mode) {
            info.flags |= (uint8_t)(PROTO_DEVICE_REPORT_PROTOCOL |
                                    (uint8_t)((c->hid.layout.caps & PROTO_DEVICE_CAPS_MASK)
                                              << PROTO_DEVICE_CAPS_SHIFT));
        }
    }
    // Battery: live while connected, else the last level it reported.
    const battery_t *bat = c != NULL ? &c->hid.battery : battery_table_get(&bt_ctx.batteries, b->addr);
    info.battery = bat != NULL ? bat->level : BATTERY_UNKNOWN;
    if (info.battery != BATTERY_UNKNOWN && bat->charging) info.flags |= PROTO_DEVICE_CHARGING;
    info.battery_age_s = bat != NULL ? battery_age_s(bat, bt_now_ms()) : BATTERY_AGE_UNKNOWN;
    bond_security(b, c, &info);
    info.mm = mm_byte(c);
    *len = proto_device_entry_encode(bt_ctx.bonds.count, index, b, &info, out);
    return PROTO_ST_OK;
}

const cmd_bt_t bt_commands = {
    .scan_start = cmd_scan_start,
    .scan_stop = cmd_scan_stop,
    .pair = cmd_pair,
    .forget = cmd_forget,
    .list_device = cmd_list_device,
};
