#include "core/reconnect.h"

#include <string.h>

void reconnect_init(reconnect_t *r) {
    memset(r, 0, sizeof *r);
}

static reconnect_entry_t *find(reconnect_t *r, const uint8_t addr[6]) {
    for (size_t i = 0; i < BONDS_MAX; i++) {
        if (r->e[i].active && memcmp(r->e[i].addr, addr, 6) == 0) return &r->e[i];
    }
    return NULL;
}

static bool before(uint32_t a, uint32_t b) {
    return (int32_t)(a - b) < 0;
}

void reconnect_want(reconnect_t *r, const uint8_t addr[6], uint32_t now_ms) {
    reconnect_entry_t *e = find(r, addr);
    for (size_t i = 0; e == NULL && i < BONDS_MAX; i++) {
        if (!r->e[i].active) e = &r->e[i];
    }
    if (e == NULL) return; // more wanted than bonds: can't happen
    memset(e, 0, sizeof *e);
    e->active = true;
    memcpy(e->addr, addr, 6);
    e->started_ms = now_ms;
    e->next_ms = now_ms + RECONNECT_GRACE_MS;
    e->backoff_ms = RECONNECT_BACKOFF_MIN_MS;
}

void reconnect_cancel(reconnect_t *r, const uint8_t addr[6]) {
    reconnect_entry_t *e = find(r, addr);
    if (e != NULL) e->active = false;
    if (r->busy && memcmp(r->busy_addr, addr, 6) == 0) r->busy = false;
}

bool reconnect_due(reconnect_t *r, uint32_t now_ms, bool can_page, uint8_t out_addr[6]) {
    if (r->busy) {
        // A page whose result never came: don't wait for it forever.
        if (!before(now_ms, r->busy_since_ms + RECONNECT_ATTEMPT_MAX_MS)) {
            uint8_t a[6];
            memcpy(a, r->busy_addr, 6);
            reconnect_result(r, a, false, now_ms);
        } else {
            return false;
        }
    }
    reconnect_entry_t *pick = NULL;
    for (size_t i = 0; i < BONDS_MAX; i++) {
        reconnect_entry_t *e = &r->e[i];
        if (!e->active) continue;
        if (!before(now_ms, e->started_ms + RECONNECT_WINDOW_MS)) {
            e->active = false; // gave up: it's probably switched off
            continue;
        }
        if (before(now_ms, e->next_ms)) continue;
        if (pick == NULL || before(e->next_ms, pick->next_ms)) pick = e; // longest waiting first
    }
    if (pick == NULL || !can_page) return false;
    r->busy = true;
    memcpy(r->busy_addr, pick->addr, 6);
    r->busy_since_ms = now_ms;
    pick->attempts++;
    memcpy(out_addr, pick->addr, 6);
    return true;
}

void reconnect_result(reconnect_t *r, const uint8_t addr[6], bool connected, uint32_t now_ms) {
    if (r->busy && memcmp(r->busy_addr, addr, 6) == 0) r->busy = false;
    reconnect_entry_t *e = find(r, addr);
    if (e == NULL) return;
    if (connected) {
        e->active = false;
        return;
    }
    e->next_ms = now_ms + e->backoff_ms;
    e->backoff_ms = e->backoff_ms >= RECONNECT_BACKOFF_MAX_MS / 2u ? RECONNECT_BACKOFF_MAX_MS
                                                                  : e->backoff_ms * 2u;
}

bool reconnect_active(const reconnect_t *r, const uint8_t addr[6]) {
    return find((reconnect_t *)r, addr) != NULL;
}
