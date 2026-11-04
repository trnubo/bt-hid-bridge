// Persistent app data in BTstack's TLV flash store (SPEC §6.1): the same
// reserved flash region as the link keys, untouched by firmware loads.
// Writes stall execution (flash erase/program), so they must be rare.
#ifndef PLATFORM_STORAGE_H
#define PLATFORM_STORAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define STORAGE_TAG(a, b, c, d) \
    (((uint32_t)(a) << 24) | ((uint32_t)(b) << 16) | ((uint32_t)(c) << 8) | (uint32_t)(d))
#define STORAGE_TAG_SETTINGS STORAGE_TAG('B', 'R', 'S', 'T')
#define STORAGE_TAG_BONDS STORAGE_TAG('B', 'R', 'B', 'D')

// False when the store isn't available (CYW43/BTstack failed to start).
bool storage_ready(void);
// Returns the stored length (0 if absent); reads at most `cap` bytes.
size_t storage_load(uint32_t tag, uint8_t *buf, size_t cap);
bool storage_save(uint32_t tag, const uint8_t *buf, size_t len);

#endif
