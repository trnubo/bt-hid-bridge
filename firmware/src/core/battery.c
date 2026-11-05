#include "core/battery.h"

#include <string.h>

void battery_init(battery_t *b) {
    b->level = BATTERY_UNKNOWN;
    b->charging = false;
    b->at_ms = 0;
}

bool battery_update(battery_t *b, uint8_t level, bool charging, uint32_t now_ms) {
    if (level > 100u) level = 100u;
    bool changed = b->level != level || b->charging != charging;
    b->level = level;
    b->charging = charging;
    b->at_ms = now_ms;
    return changed;
}

uint16_t battery_age_s(const battery_t *b, uint32_t now_ms) {
    if (b->level == BATTERY_UNKNOWN) return BATTERY_AGE_UNKNOWN;
    uint32_t s = (now_ms - b->at_ms) / 1000u;
    return s >= BATTERY_AGE_UNKNOWN ? (uint16_t)(BATTERY_AGE_UNKNOWN - 1u) : (uint16_t)s;
}

uint8_t battery_percent(int32_t value, int32_t lmin, int32_t lmax, bool is_percent) {
    int64_t pct;
    if (is_percent || lmax <= lmin) {
        pct = value;
    } else {
        pct = ((int64_t)value - lmin) * 100 / ((int64_t)lmax - lmin);
    }
    return (uint8_t)(pct < 0 ? 0 : pct > 100 ? 100 : pct);
}

void battery_table_init(battery_table_t *t) {
    memset(t, 0, sizeof *t);
}

static int find(const battery_table_t *t, const uint8_t addr[6]) {
    for (int i = 0; i < (int)BONDS_MAX; i++) {
        if (t->e[i].used && memcmp(t->e[i].addr, addr, 6) == 0) return i;
    }
    return -1;
}

void battery_table_store(battery_table_t *t, const uint8_t addr[6], const battery_t *b) {
    if (b->level == BATTERY_UNKNOWN) return;
    int i = find(t, addr);
    if (i < 0) {
        for (i = 0; i < (int)BONDS_MAX && t->e[i].used; i++) {
        }
        if (i == (int)BONDS_MAX) { // full: replace in turn
            i = t->next;
            t->next = (uint8_t)((t->next + 1u) % BONDS_MAX);
        }
    }
    t->e[i].used = true;
    memcpy(t->e[i].addr, addr, 6);
    t->e[i].battery = *b;
}

const battery_t *battery_table_get(const battery_table_t *t, const uint8_t addr[6]) {
    int i = find(t, addr);
    return i >= 0 ? &t->e[i].battery : NULL;
}

void battery_table_forget(battery_table_t *t, const uint8_t addr[6]) {
    int i = find(t, addr);
    if (i >= 0) t->e[i].used = false;
}
