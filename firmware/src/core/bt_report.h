// Parsing Bluetooth HID input reports (SPEC §6.3). Pure functions over
// untrusted radio bytes; fuzzed (fuzz/fuzz_bt_report.c).
#ifndef CORE_BT_REPORT_H
#define CORE_BT_REPORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BT_HIDP_DATA_INPUT 0xA1u // HIDP header: DATA | Input
#define BT_BOOT_KEYS 6u

typedef struct {
    uint8_t mods;
    uint8_t keys[BT_BOOT_KEYS]; // unused slots 0
    bool had_report_id;          // framed as report protocol (ID 1)
} bt_boot_kbd_t;

// Classic interrupt-channel keyboard packet: [0xA1][mods][reserved][k1..k6].
//
// Some keyboards (e.g. Keychron K10 Pro) ignore SET_PROTOCOL(boot) and keep
// sending report-protocol framing, [0xA1][0x01][same 8 bytes], alongside other
// reports (e.g. ID 0x0B). Once that is known for a connection (`expect_id`),
// only ID 1 is a keyboard report; anything else is rejected, since an 8-byte
// [id][...] would otherwise read as a modifier byte. Before it's known, a
// packet longer than a boot report and starting with ID 1 is taken as ID-1
// framing (trailing bytes ignored, e.g. Apple's Fn byte) and flagged
// (had_report_id).
//
// Shorter packets are rejected: a boot mouse report ([buttons][x][y]) would
// otherwise read as modifiers plus a key. Bytes past the report are ignored.
bool bt_boot_kbd_parse(const uint8_t *pkt, size_t len, bool expect_id, bt_boot_kbd_t *out);

// --- HID over GATT, boot protocol (M4) ---------------------------------------
// BTstack's HIDS client tags boot reports with its own IDs and inserts that ID
// before the characteristic value: report = [id][value...], len includes it.
#define BT_LE_BOOT_KEYBOARD_ID 1u // Boot Keyboard Input Report: [mods][reserved][k1..k6]
#define BT_LE_BOOT_MOUSE_ID 2u    // Boot Mouse Input Report: [buttons][dx i8][dy i8][wheel i8]...

typedef enum {
    BT_LE_BOOT_INVALID = 0,
    BT_LE_BOOT_KEYBOARD,
    BT_LE_BOOT_MOUSE,
} bt_le_boot_kind_t;

typedef struct {
    bt_le_boot_kind_t kind;
    bt_boot_kbd_t kbd; // kind KEYBOARD (had_report_id false)
    uint8_t buttons;   // kind MOUSE
    int8_t dx, dy, wheel;
} bt_le_boot_t;

// Keyboard values shorter than 8 bytes (at least mods + reserved) are padded
// with released keys; mouse values need buttons, dx and dy (wheel optional).
// Bytes past the boot layout are ignored. Returns the kind, INVALID for
// anything else.
bt_le_boot_kind_t bt_le_boot_parse(uint8_t report_id, const uint8_t *report, size_t len,
                                   bt_le_boot_t *out);

#endif
