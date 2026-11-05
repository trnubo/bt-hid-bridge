#include "core/hid_desc.h"

#include <string.h>

#define PAGE_GENERIC_DESKTOP 0x01u
#define PAGE_KEYBOARD 0x07u
#define PAGE_LED 0x08u
#define PAGE_BUTTON 0x09u
#define PAGE_CONSUMER 0x0Cu
// Apple's Fn key is usage 0x03 on a vendor page: 0xFF01 on the Magic
// Keyboard (A1644), 0x00FF or 0xFF00 on others (as Linux's hid-apple).
#define USAGE_APPLE_FN 0x03u
#define GD_POINTER 0x01u
#define GD_MOUSE 0x02u
#define GD_X 0x30u
#define GD_Y 0x31u
#define GD_WHEEL 0x38u
#define CONSUMER_AC_PAN 0x238u
#define PAGE_GENERIC_DEVICE 0x06u
#define GDC_BATTERY_STRENGTH 0x20u
#define PAGE_BATTERY_SYSTEM 0x85u
#define BS_CHARGING 0x44u
#define BS_ABSOLUTE_STATE_OF_CHARGE 0x65u

#define GLOBAL_STACK 4u
#define LOCAL_USAGES 32u
#define COLLECTION_DEPTH 8u
#define REPORT_IDS_MAX 24u

#define MAIN_INPUT 0x8u
#define MAIN_OUTPUT 0x9u
#define MAIN_COLLECTION 0xAu
#define MAIN_FEATURE 0xBu
#define MAIN_END_COLLECTION 0xCu

#define DATA_CONSTANT 0x01u
#define DATA_VARIABLE 0x02u
#define DATA_RELATIVE 0x04u

#define COLLECTION_APPLICATION 0x01u
// Apple's configuration feature report (Magic Keyboard, Magic Mouse 2).
#define APPLE_CFG_REPORT 0x55u
#define APPLE_CFG_USAGE 0xFF020055u

typedef struct {
    uint32_t page;
    int32_t lmin, lmax;
    uint32_t size, count;
    uint8_t report_id;
} globals_t;

typedef struct {
    uint32_t usage[LOCAL_USAGES]; // as written; extended ones carry the page
    bool usage_ext[LOCAL_USAGES];
    uint8_t n_usages;
    uint32_t umin, umax;
    bool umin_ext, umax_ext, has_min, has_max;
} locals_t;

typedef struct {
    uint8_t id;
    uint32_t bits[3]; // input, output, feature
} report_pos_t;

typedef struct {
    hid_layout_t *l;
    uint8_t service;
    globals_t g;
    globals_t stack[GLOBAL_STACK];
    uint8_t depth;
    locals_t loc;
    uint32_t app_usage[COLLECTION_DEPTH]; // application usage in force at each level
    uint8_t coll_depth;
    report_pos_t pos[REPORT_IDS_MAX];
    uint8_t n_pos;
} parser_t;

void hid_layout_init(hid_layout_t *l) {
    memset(l, 0, sizeof *l);
}

bool hid_layout_usable(const hid_layout_t *l) {
    return (l->caps & (HID_CAP_KEYBOARD | HID_CAP_CONSUMER | HID_CAP_MOUSE)) != 0u;
}

bool hid_layout_battery_report(const hid_layout_t *l, uint8_t *report_id) {
    for (uint8_t i = 0; i < l->n_fields && i < HID_FIELDS_MAX; i++) {
        uint8_t k = l->field[i].kind;
        if (k == HID_F_BATTERY_PCT || k == HID_F_BATTERY_SCALED) {
            *report_id = l->field[i].report_id;
            return true;
        }
    }
    return false;
}

// --- helpers --------------------------------------------------------------------

static uint32_t full_usage(const parser_t *p, uint32_t u, bool ext) {
    return ext ? u : ((p->g.page << 16) | (u & 0xFFFFu));
}

// Usage of element i of the current main item, page included.
static uint32_t usage_at(const parser_t *p, uint32_t i) {
    const locals_t *lo = &p->loc;
    if (i < lo->n_usages) return full_usage(p, lo->usage[i], lo->usage_ext[i]);
    if (lo->has_min) {
        uint32_t min = full_usage(p, lo->umin, lo->umin_ext);
        uint32_t max = lo->has_max ? full_usage(p, lo->umax, lo->umax_ext) : min;
        uint32_t u = min + (i - lo->n_usages);
        return u > max ? max : u;
    }
    if (lo->n_usages > 0u) {
        uint8_t last = (uint8_t)(lo->n_usages - 1u);
        return full_usage(p, lo->usage[last], lo->usage_ext[last]);
    }
    return 0;
}

static uint32_t *report_bits(parser_t *p, uint8_t type) {
    for (uint8_t i = 0; i < p->n_pos; i++) {
        if (p->pos[i].id == p->g.report_id) return &p->pos[i].bits[type];
    }
    if (p->n_pos == REPORT_IDS_MAX) return NULL;
    report_pos_t *r = &p->pos[p->n_pos++];
    memset(r, 0, sizeof *r);
    r->id = p->g.report_id;
    return &r->bits[type];
}

static void add_field(parser_t *p, uint8_t kind, uint32_t offset, uint32_t size, uint32_t count,
                      uint32_t usage) {
    hid_layout_t *l = p->l;
    if (size == 0u || size > 32u || count == 0u || count > 255u ||
        offset + size * count > HID_REPORT_BITS_MAX) {
        return; // can't be read (or longer than any report we accept)
    }
    if (l->n_fields == HID_FIELDS_MAX) {
        if (l->fields_lost < UINT8_MAX) l->fields_lost++;
        return;
    }
    hid_field_t *f = &l->field[l->n_fields++];
    f->kind = kind;
    f->service = p->service;
    f->report_id = p->g.report_id;
    f->size = (uint8_t)size;
    f->count = (uint8_t)count;
    f->is_signed = p->g.lmin < 0;
    f->offset = (uint16_t)offset;
    f->usage = (uint16_t)usage;
    f->lmin = p->g.lmin;
    f->lmax = p->g.lmax;
    switch (kind) {
    case HID_F_KEY_BITS:
    case HID_F_KEY_ARRAY: l->caps |= HID_CAP_KEYBOARD; break;
    case HID_F_CONSUMER_BIT:
    case HID_F_CONSUMER_ARRAY: l->caps |= HID_CAP_CONSUMER; break;
    case HID_F_APPLE_FN: l->caps |= HID_CAP_APPLE_FN; break;
    case HID_F_BATTERY_PCT:
    case HID_F_BATTERY_SCALED: l->caps |= HID_CAP_BATTERY; break;
    case HID_F_BUTTONS:
    case HID_F_X:
    case HID_F_Y: l->caps |= HID_CAP_MOUSE; break;
    default: break;
    }
}

static bool in_mouse(const parser_t *p) {
    if (p->coll_depth == 0u) return false;
    uint32_t a = p->app_usage[p->coll_depth - 1u];
    return a == ((PAGE_GENERIC_DESKTOP << 16) | GD_MOUSE) ||
           a == ((PAGE_GENERIC_DESKTOP << 16) | GD_POINTER);
}

// --- input items ---------------------------------------------------------------------

static void input_array(parser_t *p, uint32_t offset) {
    const locals_t *lo = &p->loc;
    uint32_t base;
    if (lo->has_min) {
        base = full_usage(p, lo->umin, lo->umin_ext);
    } else if (lo->n_usages > 0u) {
        // A usage list works as a range only when it is contiguous.
        base = usage_at(p, 0);
        for (uint32_t i = 1; i < lo->n_usages; i++) {
            if (usage_at(p, i) != base + i) return;
        }
    } else {
        return;
    }
    uint32_t page = base >> 16;
    if (page == PAGE_KEYBOARD) {
        add_field(p, HID_F_KEY_ARRAY, offset, p->g.size, p->g.count, base & 0xFFFFu);
    } else if (page == PAGE_CONSUMER) {
        add_field(p, HID_F_CONSUMER_ARRAY, offset, p->g.size, p->g.count, base & 0xFFFFu);
    }
}

// Variable elements: one field per run of consecutive 1-bit keys or
// buttons, one per axis, one per consumer bit.
static void input_variable(parser_t *p, uint32_t offset, uint8_t flags) {
    uint32_t size = p->g.size;
    uint32_t count = p->g.count > 255u ? 255u : p->g.count;
    bool rel = (flags & DATA_RELATIVE) != 0u;
    bool mouse = in_mouse(p);
    uint32_t i = 0;
    while (i < count) {
        uint32_t u = usage_at(p, i);
        uint32_t page = u >> 16, id = u & 0xFFFFu;
        uint32_t off = offset + i * size;
        uint8_t kind = 0;
        if (size == 1u && (page == PAGE_KEYBOARD || (page == PAGE_BUTTON && mouse))) {
            // Run of consecutive usages.
            uint32_t n = 1;
            while (i + n < count && usage_at(p, i + n) == u + n) n++;
            kind = page == PAGE_KEYBOARD ? HID_F_KEY_BITS : HID_F_BUTTONS;
            if (page != PAGE_KEYBOARD || id + n <= 0x100u) add_field(p, kind, off, 1, n, id);
            i += n;
            continue;
        }
        if (page == PAGE_GENERIC_DESKTOP && mouse && rel) {
            kind = id == GD_X ? HID_F_X : id == GD_Y ? HID_F_Y : id == GD_WHEEL ? HID_F_WHEEL : 0;
        } else if (page == PAGE_CONSUMER && id == CONSUMER_AC_PAN && rel) {
            kind = HID_F_PAN;
        } else if (page == PAGE_CONSUMER && size == 1u) {
            kind = HID_F_CONSUMER_BIT;
        } else if ((page == 0x00FFu || page == 0xFF00u || page == 0xFF01u) &&
                   id == USAGE_APPLE_FN && size == 1u) {
            kind = HID_F_APPLE_FN;
        } else if (page == PAGE_BATTERY_SYSTEM && id == BS_ABSOLUTE_STATE_OF_CHARGE) {
            kind = HID_F_BATTERY_PCT;
        } else if (page == PAGE_GENERIC_DEVICE && id == GDC_BATTERY_STRENGTH) {
            kind = HID_F_BATTERY_SCALED;
        } else if (page == PAGE_BATTERY_SYSTEM && id == BS_CHARGING && size == 1u) {
            kind = HID_F_CHARGING;
        }
        if (kind != 0u) add_field(p, kind, off, size, 1, id);
        i++;
    }
}

// LED usages on an output report (the first group found is used).
static void output_variable(parser_t *p, uint32_t offset) {
    hid_layout_t *l = p->l;
    if (l->led_first != 0u || p->g.size != 1u) return;
    uint32_t count = p->g.count > 255u ? 255u : p->g.count;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t u = usage_at(p, i);
        if ((u >> 16) != PAGE_LED || (u & 0xFFFFu) < 1u || (u & 0xFFFFu) > 8u) continue;
        uint32_t n = 1;
        while (i + n < count && usage_at(p, i + n) == u + n && (u & 0xFFFFu) + n <= 8u) n++;
        if (offset + i + n > HID_REPORT_BITS_MAX) return;
        l->led_first = (uint8_t)(u & 0xFFu);
        l->led_count = (uint8_t)n;
        l->led_offset = (uint16_t)(offset + i);
        l->led_service = p->service;
        l->led_report_id = p->g.report_id;
        l->caps |= HID_CAP_LEDS;
        return;
    }
}

static void main_data(parser_t *p, uint8_t tag, uint8_t flags) {
    uint8_t type = tag == MAIN_INPUT ? 0u : tag == MAIN_OUTPUT ? 1u : 2u;
    uint32_t *bits = report_bits(p, type);
    if (bits == NULL) return; // too many report IDs: this one is not tracked
    uint32_t offset = *bits;
    uint64_t total = (uint64_t)p->g.size * p->g.count;
    *bits = total > 0xFFFFFFu ? 0xFFFFFFu : offset + (uint32_t)total;
    if (*bits > 0xFFFFFFu) *bits = 0xFFFFFFu;
    if (tag == MAIN_FEATURE && p->g.report_id == APPLE_CFG_REPORT && usage_at(p, 0) == APPLE_CFG_USAGE) {
        p->l->apple_cfg_feature = true;
    }
    if ((flags & DATA_CONSTANT) != 0u || tag == MAIN_FEATURE) return;
    if (tag == MAIN_OUTPUT) {
        if ((flags & DATA_VARIABLE) != 0u) output_variable(p, offset);
    } else if ((flags & DATA_VARIABLE) != 0u) {
        input_variable(p, offset, flags);
    } else {
        input_array(p, offset);
    }
}

// --- items ---------------------------------------------------------------------------

static hid_desc_status_t main_item(parser_t *p, uint8_t tag, uint32_t data) {
    switch (tag) {
    case MAIN_INPUT:
    case MAIN_OUTPUT:
    case MAIN_FEATURE: main_data(p, tag, (uint8_t)data); break;
    case MAIN_COLLECTION: {
        if (p->coll_depth == COLLECTION_DEPTH) return HID_DESC_BAD_ITEM;
        uint32_t outer = p->coll_depth > 0u ? p->app_usage[p->coll_depth - 1u] : 0u;
        p->app_usage[p->coll_depth++] =
            (data & 0xFFu) == COLLECTION_APPLICATION ? usage_at(p, 0) : outer;
        break;
    }
    case MAIN_END_COLLECTION:
        // Tolerated when unbalanced: some devices end with one too many.
        if (p->coll_depth > 0u) p->coll_depth--;
        break;
    default: break;
    }
    memset(&p->loc, 0, sizeof p->loc);
    return HID_DESC_OK;
}

static hid_desc_status_t global_item(parser_t *p, uint8_t tag, uint32_t u, int32_t s) {
    globals_t *g = &p->g;
    switch (tag) {
    case 0x0: g->page = u & 0xFFFFu; break;
    case 0x1: g->lmin = s; break;
    // Logical maximum is unsigned unless the minimum is negative (as Linux).
    case 0x2: g->lmax = g->lmin < 0 ? s : (int32_t)(u > INT32_MAX ? INT32_MAX : u); break;
    case 0x7: g->size = u; break;
    case 0x8: g->report_id = (uint8_t)u; p->l->uses_ids = true; break;
    case 0x9: g->count = u; break;
    case 0xA:
        if (p->depth == GLOBAL_STACK) return HID_DESC_BAD_ITEM;
        p->stack[p->depth++] = *g;
        break;
    case 0xB:
        if (p->depth == 0u) return HID_DESC_BAD_ITEM;
        *g = p->stack[--p->depth];
        break;
    default: break; // physical, unit: not needed
    }
    return HID_DESC_OK;
}

static void local_item(parser_t *p, uint8_t tag, uint32_t u, bool ext) {
    locals_t *lo = &p->loc;
    switch (tag) {
    case 0x0:
        if (lo->n_usages < LOCAL_USAGES) {
            lo->usage[lo->n_usages] = u;
            lo->usage_ext[lo->n_usages] = ext;
            lo->n_usages++;
        }
        break;
    case 0x1: lo->umin = u; lo->umin_ext = ext; lo->has_min = true; break;
    case 0x2: lo->umax = u; lo->umax_ext = ext; lo->has_max = true; break;
    default: break;
    }
}

static void finish(parser_t *p) {
    hid_layout_t *l = p->l;
    if (l->led_first == 0u) return;
    for (uint8_t i = 0; i < p->n_pos; i++) {
        if (p->pos[i].id == l->led_report_id && l->led_service == p->service) {
            uint32_t bytes = (p->pos[i].bits[1] + 7u) / 8u;
            l->led_bytes = (uint8_t)(bytes > HID_REPORT_BITS_MAX / 8u ? HID_REPORT_BITS_MAX / 8u
                                                                       : bytes);
        }
    }
}

hid_desc_status_t hid_desc_parse(hid_layout_t *l, uint8_t service, const uint8_t *d, size_t len) {
    static const uint8_t k_sizes[4] = {0, 1, 2, 4};
    parser_t p;
    memset(&p, 0, sizeof p);
    p.l = l;
    p.service = service;
    hid_desc_status_t st = HID_DESC_OK;
    size_t i = 0;
    while (i < len && st == HID_DESC_OK) {
        uint8_t b = d[i++];
        if (b == 0xFEu) { // long item: [0xFE][size][tag][data...], never used by HID 1.11
            if (i + 2u > len) return HID_DESC_TRUNCATED;
            i += 2u + d[i];
            continue;
        }
        uint8_t n = k_sizes[b & 3u], type = (uint8_t)((b >> 2) & 3u), tag = (uint8_t)(b >> 4);
        if (len - i < n) return HID_DESC_TRUNCATED;
        uint32_t u = 0;
        for (uint8_t k = 0; k < n; k++) u |= (uint32_t)d[i + k] << (8u * k);
        int32_t s = n == 1u   ? (int32_t)(int8_t)u
                    : n == 2u ? (int32_t)(int16_t)u
                              : (int32_t)u;
        i += n;
        if (type == 0u) {
            st = main_item(&p, tag, u);
        } else if (type == 1u) {
            st = global_item(&p, tag, u, s);
        } else if (type == 2u) {
            local_item(&p, tag, u, n == 4u);
        }
    }
    finish(&p);
    return st;
}
