// Bonded devices as the user sees them: address, class of device, name.
// BTstack keeps the link keys; this table adds what `bridgectl devices`
// shows and is persisted as one TLV blob.
#ifndef CORE_BONDS_H
#define CORE_BONDS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/devices.h"

#define BONDS_MAX (2 * BRIDGE_MAX_DEVICES)
#define BOND_NAME_MAX 24u

// Address type, as in the config protocol (PROTOCOL.md).
typedef enum {
    BT_ATYPE_CLASSIC = 0,   // BR/EDR
    BT_ATYPE_LE_PUBLIC = 1, // LE public address
    BT_ATYPE_LE_RANDOM = 2, // LE random (static) identity address
    BT_ATYPE_COUNT,
} bt_atype_t;

static inline bool bt_atype_is_le(uint8_t atype) {
    return atype == BT_ATYPE_LE_PUBLIC || atype == BT_ATYPE_LE_RANDOM;
}

typedef struct {
    uint8_t addr[6]; // as displayed, most significant byte first; LE: identity address
    uint8_t atype;   // bt_atype_t
    uint32_t cod;    // Classic: class of device (24 bits); LE: GAP appearance (16 bits)
    char name[BOND_NAME_MAX + 1u];
} bond_t;

typedef struct {
    bond_t entry[BONDS_MAX];
    uint8_t count;
} bonds_t;

void bonds_init(bonds_t *b);
// Adds or updates. When full, the oldest entry is replaced (see
// bonds_victim). Returns the entry.
// Copies a device name (from the radio or flash) without control characters
// (C0, DEL, UTF-8-encoded C1), so it can't drive a terminal or log viewer
// (SECURITY.md SEC-29). Stops at a NUL; always NUL-terminates. Returns the
// length.
size_t bt_name_clean(char *dst, size_t cap, const char *src, size_t len);

bond_t *bonds_upsert(bonds_t *b, const uint8_t addr[6], uint8_t atype, uint32_t cod,
                     const char *name);
// The entry bonds_upsert(addr) would push out, or NULL. The adapter deletes
// its keys first so BTstack's key store and this table stay in step.
const bond_t *bonds_victim(const bonds_t *b, const uint8_t addr[6]);
bool bonds_remove(bonds_t *b, const uint8_t addr[6]);
const bond_t *bonds_find(const bonds_t *b, const uint8_t addr[6]);

// Flash blob v2: [version][count][entries: addr 6, atype 1, cod 3, name_len 1,
// name]. v1 (M3, no atype: all Classic) is still read.
#define BONDS_BLOB_MAX (2u + BONDS_MAX * (11u + BOND_NAME_MAX))
size_t bonds_serialize(const bonds_t *b, uint8_t *out, size_t cap);
bool bonds_deserialize(bonds_t *b, const uint8_t *in, size_t len); // false: left empty

#endif
