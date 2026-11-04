#include "core/bonds.h"

#include <string.h>

#define BLOB_VERSION 1u

void bonds_init(bonds_t *b) {
    memset(b, 0, sizeof *b);
}

static int index_of(const bonds_t *b, const uint8_t addr[6]) {
    for (int i = 0; i < b->count; i++) {
        if (memcmp(b->entry[i].addr, addr, 6) == 0) return i;
    }
    return -1;
}

// Names come from the radio and from flash: stop at an embedded NUL so the
// stored form is always a plain C string (and round-trips through flash).
static void set_name(bond_t *e, const char *name, size_t len) {
    if (len > BOND_NAME_MAX) len = BOND_NAME_MAX;
    const char *nul = memchr(name, '\0', len);
    if (nul != NULL) len = (size_t)(nul - name);
    memset(e->name, 0, sizeof e->name);
    memcpy(e->name, name, len);
}

bond_t *bonds_upsert(bonds_t *b, const uint8_t addr[6], uint32_t cod, const char *name) {
    int i = index_of(b, addr);
    if (i < 0) {
        if (b->count == BONDS_MAX) {
            // Oldest out: shift down, newest at the end.
            memmove(&b->entry[0], &b->entry[1], (BONDS_MAX - 1u) * sizeof b->entry[0]);
            b->count--;
        }
        i = b->count++;
        memset(&b->entry[i], 0, sizeof b->entry[i]);
        memcpy(b->entry[i].addr, addr, 6);
    }
    bond_t *e = &b->entry[i];
    if (cod != 0) e->cod = cod & 0xFFFFFFu;
    if (name != NULL && name[0] != '\0') set_name(e, name, strlen(name));
    return e;
}

bool bonds_remove(bonds_t *b, const uint8_t addr[6]) {
    int i = index_of(b, addr);
    if (i < 0) return false;
    memmove(&b->entry[i], &b->entry[i + 1], (size_t)(b->count - i - 1) * sizeof b->entry[0]);
    b->count--;
    return true;
}

const bond_t *bonds_find(const bonds_t *b, const uint8_t addr[6]) {
    int i = index_of(b, addr);
    return i < 0 ? NULL : &b->entry[i];
}

size_t bonds_serialize(const bonds_t *b, uint8_t *out, size_t cap) {
    if (cap < 2u) return 0;
    size_t n = 0;
    out[n++] = BLOB_VERSION;
    out[n++] = b->count;
    for (size_t i = 0; i < b->count; i++) {
        const bond_t *e = &b->entry[i];
        size_t name_len = strlen(e->name);
        if (n + 10u + name_len > cap) return 0;
        memcpy(out + n, e->addr, 6);
        out[n + 6] = (uint8_t)e->cod;
        out[n + 7] = (uint8_t)(e->cod >> 8);
        out[n + 8] = (uint8_t)(e->cod >> 16);
        out[n + 9] = (uint8_t)name_len;
        memcpy(out + n + 10, e->name, name_len);
        n += 10u + name_len;
    }
    return n;
}

bool bonds_deserialize(bonds_t *b, const uint8_t *in, size_t len) {
    bonds_init(b);
    if (len < 2u || in[0] != BLOB_VERSION || in[1] > BONDS_MAX) return false;
    size_t n = 2;
    for (size_t i = 0; i < in[1]; i++) {
        if (n + 10u > len) goto bad;
        size_t name_len = in[n + 9];
        if (name_len > BOND_NAME_MAX || n + 10u + name_len > len) goto bad;
        bond_t *e = &b->entry[b->count++];
        memcpy(e->addr, in + n, 6);
        e->cod = (uint32_t)in[n + 6] | ((uint32_t)in[n + 7] << 8) | ((uint32_t)in[n + 8] << 16);
        set_name(e, (const char *)in + n + 10, name_len);
        n += 10u + name_len;
    }
    return true;
bad:
    bonds_init(b);
    return false;
}
