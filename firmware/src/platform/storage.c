#include "platform/storage.h"

#include "btstack_tlv.h"
#include "core/log.h"

static bool tlv(const btstack_tlv_t **impl, void **ctx) {
    btstack_tlv_get_instance(impl, ctx);
    return *impl != NULL;
}

bool storage_ready(void) {
    const btstack_tlv_t *impl;
    void *ctx;
    return tlv(&impl, &ctx);
}

size_t storage_load(uint32_t tag, uint8_t *buf, size_t cap) {
    const btstack_tlv_t *impl;
    void *ctx;
    if (!tlv(&impl, &ctx)) return 0;
    int n = impl->get_tag(ctx, tag, buf, (uint32_t)cap);
    return n > 0 ? (size_t)n : 0u;
}

bool storage_save(uint32_t tag, const uint8_t *buf, size_t len) {
    const btstack_tlv_t *impl;
    void *ctx;
    if (!tlv(&impl, &ctx)) return false;
    int rc = impl->store_tag(ctx, tag, buf, (uint32_t)len);
    if (rc != 0) LOG_ERROR("storage: store tag 0x%08lx failed (%d)", (unsigned long)tag, rc);
    return rc == 0;
}
