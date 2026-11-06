#include "core/magic_mouse.h"

#include <string.h>

// Linux hid-magicmouse: touch states in the record's last byte.
#define STATE_MASK 0xF0u
#define STATE_NONE 0x00u
#define STATE_START 0x30u
#define STATE_DRAG 0x40u

#define APPLE_BATTERY_REPORT 0x90u

const uint8_t k_mm_enable[MM_ENABLE_LEN] = {0x02, 0x01};

void mm_init(mm_t *m) {
    memset(m, 0, sizeof *m);
}

bool mm_detect(const hid_layout_t *l) {
    uint8_t battery = 0;
    if (!l->apple_cfg_feature || !hid_layout_battery_report(l, &battery) ||
        battery != APPLE_BATTERY_REPORT) {
        return false;
    }
    for (uint8_t i = 0; i < l->n_fields; i++) {
        const hid_field_t *f = &l->field[i];
        if (f->kind == HID_F_X && f->service == 0u && f->report_id == MM_REPORT_ID) return true;
    }
    return false;
}

static int16_t sign12(uint32_t v) {
    v &= 0xFFFu;
    return (int16_t)(v & 0x800u ? (int32_t)v - 0x1000 : (int32_t)v);
}

void mm_parse_record(const uint8_t rec[MM_TOUCH_LEN], mm_record_t *out) {
    out->x = sign12(rec[0] | ((uint32_t)rec[1] & 0x0Fu) << 8);
    out->y = (int16_t)-sign12(((uint32_t)rec[1] >> 4) | (uint32_t)rec[2] << 4);
    out->size = rec[5] & 0x3Fu;
    out->id = (uint8_t)((((uint32_t)rec[6] << 2) | ((uint32_t)rec[5] >> 6)) & 0x0Fu);
    out->state = rec[7] & STATE_MASK;
}

// Whole detents of `travel` units; the anchor moves by what was used, so the
// remainder counts towards the next one.
static int detents(int16_t *anchor, int16_t pos, int step) {
    int n = ((int)*anchor - pos) / step; // truncates towards zero, as Linux
    *anchor = (int16_t)(*anchor - n * step);
    return n;
}

static void track(mm_touch_t *t, const mm_record_t *r, int step, int *wheel, int *pan) {
    bool was_down = t->down;
    t->down = r->state != STATE_NONE;
    t->x = r->x;
    t->y = r->y;
    t->size = r->size;
    // A drag without its start (a lost report) starts here instead of
    // jumping from an old anchor.
    if (r->state == STATE_START || (r->state == STATE_DRAG && !was_down)) {
        t->anchor_x = r->x;
        t->anchor_y = r->y;
        return;
    }
    if (r->state != STATE_DRAG || step == 0) return;
    *pan -= detents(&t->anchor_x, r->x, step);
    *wheel += detents(&t->anchor_y, r->y, step);
}

static int8_t clamp8(int v) {
    return (int8_t)(v > 127 ? 127 : v < -127 ? -127 : v);
}

// Linux's emulate_3button: a press keeps whatever button it started as;
// a new press with exactly one firm finger on the surface is left, middle
// or right by where that finger is; otherwise the mouse's own guess.
static uint8_t buttons(const mm_t *m, uint8_t raw, const mm_record_t *recs, size_t n) {
    if (raw == 0u) return 0;
    if (m->buttons != 0u) return m->buttons;
    int firm = -1;
    for (size_t i = 0; i < n; i++) {
        if (recs[i].state == STATE_NONE || recs[i].size < MM_FIRM_SIZE) continue;
        if (firm >= 0) return raw; // more than one
        firm = (int)i;
    }
    if (firm < 0) return raw;
    int16_t x = recs[firm].x;
    return x < -MM_MIDDLE_HALF_WIDTH ? 0x01u : x > MM_MIDDLE_HALF_WIDTH ? 0x02u : 0x04u;
}

bool mm_report(mm_t *m, const uint8_t *body, size_t len, uint8_t speed, bool middle,
               mm_out_t *out) {
    size_t n = 0;
    if (len == MM_PLAIN_LEN && m->plain < UINT8_MAX) m->plain++;
    if (len != MM_PLAIN_LEN) {
        if (len < MM_HEADER_LEN || (len - MM_HEADER_LEN) % MM_TOUCH_LEN != 0u) return false;
        n = (len - MM_HEADER_LEN) / MM_TOUCH_LEN;
        if (n > MM_TOUCHES_MAX) return false;
        m->mt_seen = true;
    }
    if (speed > MM_SPEED_MAX) speed = MM_SPEED_MAX;
    int step = speed == 0u ? 0 : (64 - (int)speed) * MM_ACCEL;
    mm_record_t recs[MM_TOUCHES_MAX];
    bool seen[MM_TOUCH_IDS] = {false};
    int wheel = 0, pan = 0;
    for (size_t i = 0; i < n; i++) {
        mm_parse_record(body + MM_HEADER_LEN + i * MM_TOUCH_LEN, &recs[i]);
        seen[recs[i].id] = true;
        track(&m->t[recs[i].id], &recs[i], step, &wheel, &pan);
    }
    for (size_t id = 0; id < MM_TOUCH_IDS; id++) {
        if (!seen[id]) m->t[id].down = false; // lifted
    }
    uint8_t raw = body[0] & 0x03u;
    uint8_t b = middle ? buttons(m, raw, recs, n) : raw;
    m->buttons = b;
    out->buttons = b;
    out->wheel = clamp8(wheel);
    out->pan = clamp8(pan);
    return true;
}

void mm_enable_accepted(mm_t *m) {
    m->plain = 0;
}

bool mm_enable_ignored(const mm_t *m) {
    return m->active && !m->mt_seen && m->plain >= MM_PLAIN_LIMIT;
}
