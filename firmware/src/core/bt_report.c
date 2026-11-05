#include "core/bt_report.h"

#include <string.h>

#define BOOT_REPORT_SIZE (2u + BT_BOOT_KEYS)
#define STRAY_REPORT_ID 0x01u

bool bt_boot_kbd_parse(const uint8_t *pkt, size_t len, bool expect_id, bt_boot_kbd_t *out) {
    if (len < 1u || pkt[0] != BT_HIDP_DATA_INPUT) return false;
    const uint8_t *r = pkt + 1;
    size_t n = len - 1u;
    // A boot report is exactly 8 bytes, so anything longer starting with 1 is
    // ID-1 framing, trailing bytes or not (Magic Keyboard: 11 bytes).
    bool has_id = n > BOOT_REPORT_SIZE && r[0] == STRAY_REPORT_ID;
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

bt_le_boot_kind_t bt_le_boot_parse(uint8_t report_id, const uint8_t *report, size_t len,
                                   bt_le_boot_t *out) {
    memset(out, 0, sizeof *out);
    if (len < 1u || report[0] != report_id) return BT_LE_BOOT_INVALID;
    const uint8_t *v = report + 1;
    size_t n = len - 1u;
    if (report_id == BT_LE_BOOT_KEYBOARD_ID && n >= 2u) {
        out->kbd.mods = v[0];
        size_t keys = n - 2u < BT_BOOT_KEYS ? n - 2u : BT_BOOT_KEYS;
        memcpy(out->kbd.keys, v + 2, keys);
        out->kind = BT_LE_BOOT_KEYBOARD;
    } else if (report_id == BT_LE_BOOT_MOUSE_ID && n >= 3u) {
        out->buttons = v[0];
        out->dx = (int8_t)v[1];
        out->dy = (int8_t)v[2];
        out->wheel = n >= 4u ? (int8_t)v[3] : 0;
        out->kind = BT_LE_BOOT_MOUSE;
    }
    return out->kind;
}
