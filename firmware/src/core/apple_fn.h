// Apple keyboards' Fn key (SPEC §6.3, M6). Apple keyboards send plain F1..F12
// plus a vendor "Fn" bit; macOS (and Linux's hid-apple) turn the F-row into
// media keys and Fn+arrows into Home/End/Page Up/Page Down. The bridge does
// the same, so the host sees standard keys and consumer usages.
//
// Setting apple_fn_mode: 0 = off (F-keys as sent, Fn ignored), 1 = media keys
// first, Fn+F-key for F-keys (macOS default), 2 = F-keys first, Fn+F-key for
// media. Fn+Backspace/Enter/arrows translate in modes 1 and 2.
//
// The choice is made when a key goes down and kept until it is released, so
// pressing or releasing Fn while holding a key never leaves a key stuck.
#ifndef CORE_APPLE_FN_H
#define CORE_APPLE_FN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define APPLE_FN_OFF 0u
#define APPLE_FN_MEDIA_FIRST 1u
#define APPLE_FN_FKEYS_FIRST 2u
#define APPLE_FN_MODE_MAX 2u

typedef struct {
    uint32_t held;       // table entries whose key is down
    uint32_t translated; // ... and were translated when pressed
} apple_fn_t;

void apple_fn_init(apple_fn_t *a);

// Rewrites `keys` (n_keys entries, capacity `cap`) in place: translated
// F-keys are removed (their consumer usage returned), translated navigation
// keys replaced. Returns the consumer usage of the first translated media key
// held, 0 if none. `*n_keys` is updated.
uint16_t apple_fn_apply(apple_fn_t *a, uint8_t mode, bool fn, uint8_t *keys, size_t *n_keys,
                        size_t cap);

#endif
