#include "core/bt_conn.h"

#include <stddef.h>
#include <string.h>

void bt_conns_init(bt_conns_t *t) {
    memset(t, 0, sizeof *t);
}

bt_conn_t *bt_conn_open(bt_conns_t *t, bool le, uint16_t cid, const uint8_t addr[6],
                        uint8_t slot) {
    for (size_t i = 0; i < BRIDGE_MAX_DEVICES; i++) {
        bt_conn_t *c = &t->conn[i];
        if (c->used) continue;
        memset(c, 0, sizeof *c);
        c->used = true;
        c->le = le;
        c->cid = cid;
        memcpy(c->addr, addr, 6);
        c->slot = slot;
        return c;
    }
    return NULL;
}

void bt_conn_close(bt_conn_t *c) {
    memset(c, 0, sizeof *c);
}

bt_conn_t *bt_conn_by_cid(bt_conns_t *t, bool le, uint16_t cid) {
    for (size_t i = 0; i < BRIDGE_MAX_DEVICES; i++) {
        const bt_conn_t *c = &t->conn[i];
        if (c->used && c->le == le && c->cid == cid) return &t->conn[i];
    }
    return NULL;
}

bt_conn_t *bt_conn_by_handle(bt_conns_t *t, uint16_t con_handle) {
    for (size_t i = 0; i < BRIDGE_MAX_DEVICES; i++) {
        if (t->conn[i].used && t->conn[i].con_handle == con_handle) return &t->conn[i];
    }
    return NULL;
}

bt_conn_t *bt_conn_by_slot(bt_conns_t *t, uint8_t slot) {
    for (size_t i = 0; i < BRIDGE_MAX_DEVICES; i++) {
        if (t->conn[i].used && t->conn[i].slot == slot) return &t->conn[i];
    }
    return NULL;
}

bt_conn_t *bt_conn_by_addr(bt_conns_t *t, const uint8_t addr[6]) {
    for (size_t i = 0; i < BRIDGE_MAX_DEVICES; i++) {
        if (t->conn[i].used && memcmp(t->conn[i].addr, addr, 6) == 0) return &t->conn[i];
    }
    return NULL;
}

void bt_conn_led_request(bt_conn_t *c, uint8_t leds) {
    c->led_value = leds;
    c->led_pending = true;
}

bool bt_conn_led_due(const bt_conn_t *c, uint32_t now_ms, uint8_t *leds) {
    if (!c->used || !c->led_pending) return false;
    if (c->led_in_flight && now_ms - c->led_sent_ms < BT_LED_HANDSHAKE_TIMEOUT_MS) return false;
    if ((int32_t)(now_ms - c->led_retry_ms) < 0) return false;
    *leds = c->led_value;
    return true;
}

void bt_conn_led_sent(bt_conn_t *c, bool accepted, uint32_t now_ms) {
    if (accepted) {
        c->led_in_flight = true;
        c->led_pending = false;
        c->led_sent_ms = now_ms;
    } else {
        c->led_retry_ms = now_ms + BT_LED_RETRY_MS;
    }
}

void bt_conn_led_done(bt_conn_t *c) {
    c->led_in_flight = false;
}

void bt_conn_note_report_id(bt_conn_t *c, uint8_t host_leds) {
    if (c->reports_have_id) return;
    c->reports_have_id = true;
    bt_conn_led_request(c, host_leds);
}

bt_led_format_t bt_conn_led_format(const bt_conn_t *c, uint8_t led_mode) {
    if (led_mode >= 1u && led_mode <= 4u) return (bt_led_format_t)(led_mode - 1u);
    return c->reports_have_id ? BT_LED_INTR_ID1 : BT_LED_INTR_NO_ID;
}
