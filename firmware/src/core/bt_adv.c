#include "core/bt_adv.h"

#include <string.h>

#define AD_FLAGS 0x01u
#define AD_UUID16_INCOMPLETE 0x02u
#define AD_UUID16_COMPLETE 0x03u
#define AD_NAME_SHORT 0x08u
#define AD_NAME_COMPLETE 0x09u
#define AD_APPEARANCE 0x19u

static void set_name(bt_adv_t *out, const uint8_t *p, size_t n, bool complete) {
    // A complete name wins over a shortened one seen earlier, not vice versa.
    if (out->has_name && !complete) return;
    if (n > BOND_NAME_MAX) n = BOND_NAME_MAX;
    const uint8_t *nul = memchr(p, '\0', n);
    if (nul != NULL) n = (size_t)(nul - p);
    memset(out->name, 0, sizeof out->name);
    memcpy(out->name, p, n);
    out->has_name = n > 0u;
}

bool bt_adv_parse(const uint8_t *data, size_t len, bt_adv_t *out) {
    size_t i = 0;
    while (i < len) {
        size_t field_len = data[i]; // type + value
        if (field_len == 0u) return true; // early end (zero padding)
        if (i + 1u + field_len > len) return false;
        uint8_t type = data[i + 1u];
        const uint8_t *v = data + i + 2u;
        size_t n = field_len - 1u;
        switch (type) {
        case AD_UUID16_INCOMPLETE:
        case AD_UUID16_COMPLETE:
            for (size_t k = 0; k + 1u < n; k += 2u) {
                if ((uint16_t)(v[k] | (v[k + 1u] << 8)) == BT_UUID16_HID) out->has_hid_uuid = true;
            }
            break;
        case AD_FLAGS:
            if (n >= 1u) {
                out->has_flags = true;
                out->flags = v[0];
            }
            break;
        case AD_APPEARANCE:
            if (n >= 2u) {
                out->has_appearance = true;
                out->appearance = (uint16_t)(v[0] | (v[1] << 8));
            }
            break;
        case AD_NAME_SHORT:
        case AD_NAME_COMPLETE: set_name(out, v, n, type == AD_NAME_COMPLETE); break;
        default: break;
        }
        i += 1u + field_len;
    }
    return true;
}

bool bt_appearance_is_hid(uint16_t appearance) {
    return (appearance >> 6) == (BT_APPEARANCE_HID_GENERIC >> 6);
}

bool bt_adv_is_discoverable(const bt_adv_t *adv) {
    return adv->has_flags && (adv->flags & BT_AD_FLAGS_DISCOVERABLE) != 0u;
}

bool bt_adv_is_hid(const bt_adv_t *adv) {
    return adv->has_hid_uuid || (adv->has_appearance && bt_appearance_is_hid(adv->appearance));
}
