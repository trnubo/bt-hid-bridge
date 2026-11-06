// Device table: one slot per connected input device (Bluetooth or virtual),
// holding the input state the merge reads from.
#ifndef CORE_DEVICES_H
#define CORE_DEVICES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Concurrent devices. Final value set by the M4 benchmark (SPEC §6.1).
#ifndef BRIDGE_MAX_DEVICES
#define BRIDGE_MAX_DEVICES 4
#endif

#define KB_BITMAP_BYTES 32u // usages 0x00..0xFF

typedef enum {
    DEV_KIND_NONE = 0,
    DEV_KIND_VIRTUAL, // INJECT
    DEV_KIND_CLASSIC,
    DEV_KIND_BLE,
} dev_kind_t;

typedef struct {
    dev_kind_t kind;
    // Keyboard, as last reported by the device.
    uint8_t mods;
    uint8_t keys[KB_BITMAP_BYTES];
    // Presses swallowed while the host was suspended; masked out until the
    // key is released so the waking key never types (SPEC §5.6).
    uint8_t suppress_mods;
    uint8_t suppress_keys[KB_BITMAP_BYTES];
    // Consumer: current usage (0 = none) and when it was pressed.
    uint16_t consumer;
    uint16_t consumer_suppressed; // swallowed while suspended, until released
    uint32_t consumer_stamp;
    uint8_t mouse_buttons;          // as last reported by the device
    uint8_t mouse_buttons_suppressed; // pressed while suspended, until released
    uint8_t leds;     // lock-key LED state last pushed to the device
    uint32_t reports; // reports accepted since it connected (GET_STATS)
    uint32_t rate_window_ms; // rate limit (hub.c): this second's start and count
    uint32_t rate_count;
} device_t;

typedef struct {
    device_t dev[BRIDGE_MAX_DEVICES];
    uint32_t stamp; // press ordering for consumer keys
} devices_t;

void devices_init(devices_t *t);
int devices_alloc(devices_t *t, dev_kind_t kind); // slot id, or -1 when full
bool devices_free(devices_t *t, uint8_t id);      // also clears its state
device_t *devices_get(devices_t *t, uint8_t id);  // NULL if not in use
size_t devices_count(const devices_t *t);

// Applies a keyboard report: modifier byte plus an array of key usages.
// 0x00 entries are ignored; usages 0xE0..0xE7 in the array are treated as
// modifiers; an array containing an error code (0x01 ErrorRollOver, 0x02,
// 0x03) keeps the previous keys. With `suppress`, keys newly pressed by this report are masked until
// released. Returns true if any key or modifier went down.
bool device_keyboard(device_t *d, uint8_t mods, const uint8_t *keys, size_t n, bool suppress);

// Consumer usage (0 = released). Returns true on a new press.
bool device_consumer(devices_t *t, device_t *d, uint16_t usage, bool suppress);

// Effective (unsuppressed) keyboard state.
uint8_t device_mods(const device_t *d);
bool device_key(const device_t *d, uint8_t usage);

#endif
