#include "core/auth_backoff.h"

#include <string.h>

void auth_backoff_init(auth_backoff_t *b) {
    memset(b, 0, sizeof *b);
}

static bool after(uint32_t now_ms, uint32_t t) {
    return (int32_t)(now_ms - t) >= 0;
}

static auth_backoff_entry_t *find(auth_backoff_t *b, const uint8_t addr[6]) {
    for (unsigned i = 0; i < AUTH_BACKOFF_SLOTS; i++) {
        if (b->e[i].failures != 0u && memcmp(b->e[i].addr, addr, 6) == 0) return &b->e[i];
    }
    return NULL;
}

// A free slot, else the one that failed longest ago.
static auth_backoff_entry_t *take(auth_backoff_t *b, uint32_t now_ms) {
    auth_backoff_entry_t *oldest = &b->e[0];
    for (unsigned i = 0; i < AUTH_BACKOFF_SLOTS; i++) {
        if (b->e[i].failures == 0u) return &b->e[i];
        if (now_ms - b->e[i].last_ms > now_ms - oldest->last_ms) oldest = &b->e[i];
    }
    return oldest;
}

static void count_global(auth_backoff_t *b, uint32_t now_ms) {
    if (b->window_count == 0u || now_ms - b->window_ms >= AUTH_GLOBAL_WINDOW_MS) {
        b->window_ms = now_ms;
        b->window_count = 0;
    }
    if (b->window_count < UINT8_MAX) b->window_count++;
}

uint32_t auth_backoff_failed(auth_backoff_t *b, const uint8_t addr[6], uint32_t now_ms) {
    auth_backoff_entry_t *e = find(b, addr);
    // One attempt can fail several ways at once (refused pairing, then the
    // authentication it was for): count it once.
    if (e != NULL && now_ms - e->last_ms < AUTH_SAME_ATTEMPT_MS) {
        return after(now_ms, e->until_ms) ? 0u : e->until_ms - now_ms;
    }
    count_global(b, now_ms);
    if (e == NULL) {
        e = take(b, now_ms);
        memcpy(e->addr, addr, 6);
        e->failures = 0;
    }
    if (e->failures < UINT8_MAX) e->failures++;
    uint32_t wait = AUTH_BACKOFF_FIRST_MS;
    for (uint8_t i = 1; i < e->failures && wait < AUTH_BACKOFF_MAX_MS; i++) wait *= 2u;
    if (wait > AUTH_BACKOFF_MAX_MS) wait = AUTH_BACKOFF_MAX_MS;
    e->last_ms = now_ms;
    e->until_ms = now_ms + wait;
    return wait;
}

void auth_backoff_succeeded(auth_backoff_t *b, const uint8_t addr[6]) {
    auth_backoff_entry_t *e = find(b, addr);
    if (e != NULL) memset(e, 0, sizeof *e);
}

bool auth_backoff_blocked(const auth_backoff_t *b, const uint8_t addr[6], uint32_t now_ms) {
    if (b->window_count >= AUTH_GLOBAL_MAX && now_ms - b->window_ms < AUTH_GLOBAL_WINDOW_MS) {
        return true;
    }
    for (unsigned i = 0; i < AUTH_BACKOFF_SLOTS; i++) {
        const auth_backoff_entry_t *e = &b->e[i];
        if (e->failures != 0u && memcmp(e->addr, addr, 6) == 0) return !after(now_ms, e->until_ms);
    }
    return false;
}
