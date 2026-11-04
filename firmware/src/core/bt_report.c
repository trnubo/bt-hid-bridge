#include "core/bt_report.h"

#include <string.h>

#define BOOT_REPORT_SIZE (2u + BT_BOOT_KEYS)
#define STRAY_REPORT_ID 0x01u

bool bt_boot_kbd_parse(const uint8_t *pkt, size_t len, bool expect_id, bt_boot_kbd_t *out) {
    if (len < 1u || pkt[0] != BT_HIDP_DATA_INPUT) return false;
    const uint8_t *r = pkt + 1;
    size_t n = len - 1u;
    bool has_id = expect_id ? (n > BOOT_REPORT_SIZE && r[0] == STRAY_REPORT_ID)
                            : (n == BOOT_REPORT_SIZE + 1u && r[0] == STRAY_REPORT_ID);
    if (expect_id && !has_id) return false;
    if (has_id) {
        r++;
        n--;
    }
    if (n < BOOT_REPORT_SIZE) return false;
    out->had_report_id = has_id;

    out->mods = r[0];
    memcpy(out->keys, r + 2, BT_BOOT_KEYS);
    return true;
}
