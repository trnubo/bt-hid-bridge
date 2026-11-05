#include "core/bonds.h"

#include <string.h>

#define BLOB_VERSION 2u
#define BLOB_VERSION_V1 1u // M3: no address type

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

const bond_t *bonds_victim(const bonds_t *b, const uint8_t addr[6]) {
    return index_of(b, addr) < 0 && b->count == BONDS_MAX ? &b->entry[0] : NULL;
}

bond_t *bonds_upsert(bonds_t *b, const uint8_t addr[6], uint8_t atype, uint32_t cod,
                     const char *name) {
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
    e->atype = atype < BT_ATYPE_COUNT ? atype : BT_ATYPE_CLASSIC;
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
        if (n + 11u + name_len > cap) return 0;
        memcpy(out + n, e->addr, 6);
        out[n + 6] = e->atype;
        out[n + 7] = (uint8_t)e->cod;
        out[n + 8] = (uint8_t)(e->cod >> 8);
        out[n + 9] = (uint8_t)(e->cod >> 16);
        out[n + 10] = (uint8_t)name_len;
        memcpy(out + n + 11, e->name, name_len);
        n += 11u + name_len;
    }
    return n;
}

bool bonds_deserialize(bonds_t *b, const uint8_t *in, size_t len) {
    bonds_init(b);
    if (len < 2u || in[1] > BONDS_MAX) return false;
    if (in[0] != BLOB_VERSION && in[0] != BLOB_VERSION_V1) return false;
    const size_t head = in[0] == BLOB_VERSION ? 11u : 10u; // v1 has no atype byte
    size_t n = 2;
    for (size_t i = 0; i < in[1]; i++) {
        if (n + head > len) goto bad;
        const uint8_t *p = in + n;
        uint8_t atype = BT_ATYPE_CLASSIC;
        if (head == 11u) {
            atype = p[6];
            p++;
            if (atype >= BT_ATYPE_COUNT) goto bad;
        }
        size_t name_len = p[9];
        if (name_len > BOND_NAME_MAX || n + head + name_len > len) goto bad;
        if (index_of(b, in + n) >= 0) goto bad; // duplicate address
        bond_t *e = &b->entry[b->count++];
        memcpy(e->addr, in + n, 6);
        e->atype = atype;
        e->cod = (uint32_t)p[6] | ((uint32_t)p[7] << 8) | ((uint32_t)p[8] << 16);
        set_name(e, (const char *)p + 10, name_len);
        n += head + name_len;
    }
    return true;
bad:
    bonds_init(b);
    return false;
}
