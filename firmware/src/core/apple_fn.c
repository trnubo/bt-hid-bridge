#include "core/apple_fn.h"

#include <string.h>

typedef struct {
    uint8_t key;       // as the keyboard sends it
    uint8_t to_key;    // translated keyboard usage, or 0
    uint16_t consumer; // translated consumer usage, or 0
    bool fkey;         // F-row (mode decides); else navigation (Fn held)
} fn_map_t;

// Magic Keyboard (A1644) top row, as printed; F5/F6 have no media function.
static const fn_map_t k_map[] = {
    {0x3A, 0, 0x070, true},  // F1  brightness down
    {0x3B, 0, 0x06F, true},  // F2  brightness up
    {0x3C, 0, 0x29F, true},  // F3  Mission Control (AC Desktop Show All Windows)
    {0x3D, 0, 0x2A2, true},  // F4  Launchpad (AC Desktop Show All Applications)
    {0x40, 0, 0x0B6, true},  // F7  previous track
    {0x41, 0, 0x0CD, true},  // F8  play/pause
    {0x42, 0, 0x0B5, true},  // F9  next track
    {0x43, 0, 0x0E2, true},  // F10 mute
    {0x44, 0, 0x0EA, true},  // F11 volume down
    {0x45, 0, 0x0E9, true},  // F12 volume up
    {0x2A, 0x4C, 0, false},  // Backspace -> Delete forward
    {0x28, 0x49, 0, false},  // Enter -> Insert
    {0x50, 0x4A, 0, false},  // Left -> Home
    {0x4F, 0x4D, 0, false},  // Right -> End
    {0x52, 0x4B, 0, false},  // Up -> Page Up
    {0x51, 0x4E, 0, false},  // Down -> Page Down
};
#define MAP_N (sizeof k_map / sizeof k_map[0])
_Static_assert(MAP_N <= 32, "masks are 32 bits");

void apple_fn_init(apple_fn_t *a) {
    memset(a, 0, sizeof *a);
}

static bool want_translation(const fn_map_t *m, uint8_t mode, bool fn) {
    if (!m->fkey) return fn;
    return mode == APPLE_FN_MEDIA_FIRST ? !fn : fn;
}

static bool has_key(const uint8_t *keys, size_t n, uint8_t k) {
    for (size_t i = 0; i < n; i++) {
        if (keys[i] == k) return true;
    }
    return false;
}

uint16_t apple_fn_apply(apple_fn_t *a, uint8_t mode, bool fn, uint8_t *keys, size_t *n_keys,
                        size_t cap) {
    if (mode == APPLE_FN_OFF || mode > APPLE_FN_MODE_MAX) {
        apple_fn_init(a);
        return 0;
    }
    uint8_t out[64];
    size_t n = 0;
    uint16_t consumer = 0;
    uint32_t held = 0, translated = 0;
    // Entries: decide on press, keep while held.
    for (size_t e = 0; e < MAP_N; e++) {
        if (!has_key(keys, *n_keys, k_map[e].key)) continue;
        uint32_t bit = 1u << e;
        held |= bit;
        bool t = (a->held & bit) ? (a->translated & bit) != 0u
                                 : want_translation(&k_map[e], mode, fn);
        if (t) translated |= bit;
    }
    for (size_t i = 0; i < *n_keys && n < sizeof out; i++) {
        uint8_t k = keys[i];
        for (size_t e = 0; e < MAP_N; e++) {
            if (k_map[e].key != k || !(translated & (1u << e))) continue;
            if (k_map[e].consumer != 0u && consumer == 0u) consumer = k_map[e].consumer;
            k = k_map[e].to_key;
            break;
        }
        if (k != 0u && !has_key(out, n, k)) out[n++] = k;
    }
    a->held = held;
    a->translated = translated;
    if (n > cap) n = cap;
    memcpy(keys, out, n);
    *n_keys = n;
    return consumer;
}
