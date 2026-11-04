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

typedef struct {
    uint8_t addr[6]; // as displayed, most significant byte first
    uint32_t cod;    // class of device (24 bits)
    char name[BOND_NAME_MAX + 1u];
} bond_t;

typedef struct {
    bond_t entry[BONDS_MAX];
    uint8_t count;
} bonds_t;

void bonds_init(bonds_t *b);
// Adds or updates. When full, the oldest entry is replaced. Returns the entry.
bond_t *bonds_upsert(bonds_t *b, const uint8_t addr[6], uint32_t cod, const char *name);
bool bonds_remove(bonds_t *b, const uint8_t addr[6]);
const bond_t *bonds_find(const bonds_t *b, const uint8_t addr[6]);

// Flash blob: [version][count][entries: addr 6, cod 3, name_len 1, name].
#define BONDS_BLOB_MAX (2u + BONDS_MAX * (10u + BOND_NAME_MAX))
size_t bonds_serialize(const bonds_t *b, uint8_t *out, size_t cap);
bool bonds_deserialize(bonds_t *b, const uint8_t *in, size_t len); // false: left empty

#endif
