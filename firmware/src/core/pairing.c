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

static void go_idle(pairing_t *p) {
    p->state = PAIRING_IDLE;
    if (p->io.set_discoverable != NULL) p->io.set_discoverable(false);
}

proto_st_t pairing_scan_start(pairing_t *p, uint8_t duration_s) {
    if (p->state == PAIRING_CONNECTING) return PROTO_ST_BUSY;
    if (duration_s == 0u || duration_s > PAIRING_SCAN_MAX_S) return PROTO_ST_BAD_VALUE;
    if (p->state == PAIRING_SCANNING && p->io.stop_inquiry != NULL) p->io.stop_inquiry();
    p->seen_count = 0;
    if (p->io.start_inquiry == NULL || !p->io.start_inquiry(duration_s)) {
        go_idle(p);
        return PROTO_ST_BUSY;
    }
    p->state = PAIRING_SCANNING;
    if (p->io.set_discoverable != NULL) p->io.set_discoverable(true);
    return PROTO_ST_OK;
}

proto_st_t pairing_scan_stop(pairing_t *p) {
    if (p->state != PAIRING_SCANNING) return PROTO_ST_OK;
    if (p->io.stop_inquiry != NULL) p->io.stop_inquiry();
    pairing_inquiry_complete(p);
    return PROTO_ST_OK;
}

void pairing_inquiry_complete(pairing_t *p) {
    if (p->state != PAIRING_SCANNING) return;
    go_idle(p);
    if (p->io.device_state != NULL) p->io.device_state(k_zero_addr, DEV_STATE_SCAN_COMPLETE, 0);
}

static int seen_index(const pairing_t *p, const uint8_t addr[6]) {
    for (int i = 0; i < p->seen_count; i++) {
        if (memcmp(p->seen[i].addr, addr, 6) == 0) return i;
    }
    return -1;
}

bool pairing_scan_result(pairing_t *p, const uint8_t addr[6], uint32_t cod, const char *name) {
    if (p->state != PAIRING_SCANNING || !bt_cod_is_hid(cod)) return false;
    bool has_name = name != NULL && name[0] != '\0';
    int idx = seen_index(p, addr);
    pairing_seen_t *s = idx >= 0 ? &p->seen[idx] : NULL;
    if (s != NULL) {
        // Report again only when a name shows up for the first time.
        if (!has_name || s->name[0] != '\0') return false;
    } else {
        if (p->seen_count == PAIRING_SEEN_MAX) return false;
        s = &p->seen[p->seen_count++];
        memset(s, 0, sizeof *s);
        memcpy(s->addr, addr, 6);
    }
    s->cod = cod & 0xFFFFFFu;
    if (has_name) {
        size_t n = strlen(name);
        if (n > BOND_NAME_MAX) n = BOND_NAME_MAX;
        memcpy(s->name, name, n);
        s->name[n] = '\0';
    }
    return true;
}

proto_st_t pairing_pair(pairing_t *p, const uint8_t addr[6], uint32_t now_ms) {
    if (p->state == PAIRING_CONNECTING) return PROTO_ST_BUSY;
    if (memcmp(addr, k_zero_addr, 6) == 0) return PROTO_ST_BAD_VALUE;
    if (p->state == PAIRING_SCANNING && p->io.stop_inquiry != NULL) p->io.stop_inquiry();
    if (p->io.connect == NULL || !p->io.connect(addr)) {
        go_idle(p);
        return PROTO_ST_BUSY;
    }
    p->state = PAIRING_CONNECTING;
    memcpy(p->target, addr, 6);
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

void pairing_task(pairing_t *p, uint32_t now_ms) {
    if (p->state != PAIRING_CONNECTING || (int32_t)(now_ms - p->deadline_ms) < 0) return;
    uint8_t addr[6];
    memcpy(addr, p->target, 6);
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
