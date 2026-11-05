#include "core/pairing.h"

#include <string.h>

#define COD_MAJOR_PERIPHERAL 0x05u
#define STATUS_TIMEOUT 0x08u // HCI "connection timeout"

static const uint8_t k_zero_addr[6] = {0};

void pairing_init(pairing_t *p, const pairing_io_t *io) {
    memset(p, 0, sizeof *p);
    if (io != NULL) p->io = *io;
}

bool bt_cod_is_hid(uint32_t cod) {
    return ((cod >> 8) & 0x1Fu) == COD_MAJOR_PERIPHERAL;
}

bool bt_cod_is_pointer_only(uint32_t cod) {
    return bt_cod_is_hid(cod) && ((cod >> 6) & 0x3u) == 0x2u; // minor bits 7..6: 10
}

static void set_auto(pairing_t *p, bool on) {
    if (p->auto_pair == on) return;
    p->auto_pair = on;
    if (p->io.set_just_works != NULL) p->io.set_just_works(on);
}

static void go_idle(pairing_t *p) {
    p->state = PAIRING_IDLE;
    set_auto(p, false);
    if (p->io.set_discoverable != NULL) p->io.set_discoverable(false);
}

proto_st_t pairing_scan_start(pairing_t *p, uint8_t duration_s, uint32_t now_ms) {
    if (p->state == PAIRING_CONNECTING) return PROTO_ST_BUSY;
    set_auto(p, false); // a manual scan replaces a button scan
    if (duration_s == 0u || duration_s > PAIRING_SCAN_MAX_S) return PROTO_ST_BAD_VALUE;
    if (p->state == PAIRING_SCANNING && p->io.stop_scan != NULL) p->io.stop_scan();
    p->seen_count = 0;
    if (p->io.start_scan == NULL || !p->io.start_scan(duration_s)) {
        go_idle(p);
        return PROTO_ST_BUSY;
    }
    p->state = PAIRING_SCANNING;
    p->scan_deadline_ms = now_ms + duration_s * 1000u;
    if (p->io.set_discoverable != NULL) p->io.set_discoverable(true);
    return PROTO_ST_OK;
}

proto_st_t pairing_auto_start(pairing_t *p, uint32_t now_ms) {
    proto_st_t st = pairing_scan_start(p, PAIRING_AUTO_SCAN_S, now_ms);
    if (st == PROTO_ST_OK) set_auto(p, true);
    return st;
}

static void scan_complete(pairing_t *p) {
    if (p->io.stop_scan != NULL) p->io.stop_scan();
    go_idle(p);
    if (p->io.device_state != NULL) p->io.device_state(k_zero_addr, DEV_STATE_SCAN_COMPLETE, 0);
}

proto_st_t pairing_scan_stop(pairing_t *p) {
    if (p->state == PAIRING_SCANNING) scan_complete(p);
    return PROTO_ST_OK;
}

static int seen_index(const pairing_t *p, const uint8_t addr[6]) {
    for (int i = 0; i < p->seen_count; i++) {
        if (memcmp(p->seen[i].addr, addr, 6) == 0) return i;
    }
    return -1;
}

static bool record(pairing_t *p, const uint8_t addr[6], uint8_t atype, uint32_t cod,
                   const char *name, bool discoverable) {
    bool has_name = name != NULL && name[0] != '\0';
    int idx = seen_index(p, addr);
    pairing_seen_t *s = idx >= 0 ? &p->seen[idx] : NULL;
    if (s != NULL) s->discoverable = s->discoverable || discoverable;
    if (s != NULL) {
        // Report again only when a name shows up for the first time.
        if (!has_name || s->name[0] != '\0') return false;
    } else {
        if (p->seen_count == PAIRING_SEEN_MAX) return false;
        s = &p->seen[p->seen_count++];
        memset(s, 0, sizeof *s);
        memcpy(s->addr, addr, 6);
    }
    s->atype = atype;
    s->discoverable = s->discoverable || discoverable;
    if (cod != 0u) s->cod = cod & 0xFFFFFFu;
    if (has_name) bt_name_clean(s->name, sizeof s->name, name, strlen(name));
    return true;
}

bool pairing_scan_result(pairing_t *p, const uint8_t addr[6], uint32_t cod, const char *name) {
    if (p->state != PAIRING_SCANNING || !bt_cod_is_hid(cod)) return false;
    return record(p, addr, BT_ATYPE_CLASSIC, cod, name, true);
}

bool pairing_scan_result_le(pairing_t *p, const uint8_t addr[6], uint8_t atype,
                            const bt_adv_t *adv) {
    if (p->state != PAIRING_SCANNING || !bt_atype_is_le(atype)) return false;
    int idx = seen_index(p, addr);
    if (idx < 0 && !bt_adv_is_hid(adv)) return false;
    if (idx >= 0 && p->seen[idx].atype != atype) return false; // Classic device, same address
    return record(p, addr, atype, adv->has_appearance ? adv->appearance : 0u, adv->name,
                  bt_adv_is_discoverable(adv));
}

static proto_st_t start_pair(pairing_t *p, const uint8_t addr[6], uint8_t atype,
                             uint32_t now_ms);

proto_st_t pairing_pair(pairing_t *p, const uint8_t addr[6], uint8_t atype, bool allow_legacy,
                        uint32_t now_ms) {
    if (p->state == PAIRING_CONNECTING) return PROTO_ST_BUSY;
    set_auto(p, false); // the user picked a device: normal pairing (passkey)
    proto_st_t st = start_pair(p, addr, atype, now_ms);
    if (st == PROTO_ST_OK) p->allow_legacy = allow_legacy;
    return st;
}

static proto_st_t start_pair(pairing_t *p, const uint8_t addr[6], uint8_t atype,
                             uint32_t now_ms) {
    if (memcmp(addr, k_zero_addr, 6) == 0) return PROTO_ST_BAD_VALUE;
    if (atype == PAIRING_ATYPE_AUTO) {
        const pairing_seen_t *s = pairing_seen(p, addr);
        atype = s != NULL ? s->atype : (uint8_t)BT_ATYPE_CLASSIC;
    }
    if (atype >= BT_ATYPE_COUNT) return PROTO_ST_BAD_VALUE;
    if (p->state == PAIRING_SCANNING && p->io.stop_scan != NULL) p->io.stop_scan();
    if (p->io.connect == NULL || !p->io.connect(addr, atype)) {
        go_idle(p);
        return PROTO_ST_BUSY;
    }
    p->state = PAIRING_CONNECTING;
    p->allow_legacy = false;
    memcpy(p->target, addr, 6);
    p->target_atype = atype;
    p->deadline_ms = now_ms + PAIRING_TIMEOUT_MS;
    if (p->io.set_discoverable != NULL) p->io.set_discoverable(true);
    if (p->io.device_state != NULL) p->io.device_state(addr, DEV_STATE_PAIRING, 0);
    return PROTO_ST_OK;
}

void pairing_finished(pairing_t *p, const uint8_t addr[6], uint8_t status) {
    if (!pairing_is_target(p, addr)) return;
    go_idle(p);
    if (p->io.device_state != NULL) {
        p->io.device_state(addr, status == 0u ? DEV_STATE_PAIRED : DEV_STATE_FAILED, status);
    }
}

// Auto mode: the first device found in pairing mode.
static void auto_pick(pairing_t *p, uint32_t now_ms) {
    for (uint8_t i = 0; i < p->seen_count; i++) {
        if (!p->seen[i].discoverable) continue;
        uint8_t addr[6];
        memcpy(addr, p->seen[i].addr, 6);
        if (start_pair(p, addr, p->seen[i].atype, now_ms) != PROTO_ST_OK) scan_complete(p);
        return;
    }
}

void pairing_task(pairing_t *p, uint32_t now_ms) {
    if (p->state == PAIRING_SCANNING && (int32_t)(now_ms - p->scan_deadline_ms) >= 0) {
        scan_complete(p);
        return;
    }
    if (p->state == PAIRING_SCANNING && p->auto_pair) {
        auto_pick(p, now_ms);
        return;
    }
    if (p->state != PAIRING_CONNECTING || (int32_t)(now_ms - p->deadline_ms) < 0) return;
    uint8_t addr[6];
    memcpy(addr, p->target, 6);
    if (p->io.cancel != NULL) p->io.cancel(addr, p->target_atype);
    pairing_finished(p, addr, STATUS_TIMEOUT);
}

bool pairing_is_target(const pairing_t *p, const uint8_t addr[6]) {
    return p->state == PAIRING_CONNECTING && memcmp(p->target, addr, 6) == 0;
}

const pairing_seen_t *pairing_seen(const pairing_t *p, const uint8_t addr[6]) {
    int idx = seen_index(p, addr);
    return idx >= 0 ? &p->seen[idx] : NULL;
}

bool pairing_accept_incoming(const pairing_t *p, const uint8_t addr[6], bool bonded) {
    return bonded || pairing_is_target(p, addr);
}

bool pairing_may_pair(const pairing_t *p, const uint8_t addr[6]) {
    return pairing_is_target(p, addr);
}

bool pairing_may_use_legacy_pin(const pairing_t *p, const uint8_t addr[6]) {
    return pairing_may_pair(p, addr) && p->allow_legacy;
}

void pairing_pin_from_random(uint32_t random, char out[PAIRING_PIN_DIGITS + 1u]) {
    uint32_t v = random % 1000000u; // bias of ~1e-4 per value: irrelevant here
    for (int i = (int)PAIRING_PIN_DIGITS - 1; i >= 0; i--) {
        out[i] = (char)('0' + v % 10u);
        v /= 10u;
    }
    out[PAIRING_PIN_DIGITS] = '\0';
}
