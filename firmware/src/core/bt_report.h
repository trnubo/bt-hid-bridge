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
// 10-byte packet starting with ID 1 is accepted and flagged (had_report_id).
//
// Shorter packets are rejected: a boot mouse report ([buttons][x][y]) would
// otherwise read as modifiers plus a key. Bytes past the report are ignored.
bool bt_boot_kbd_parse(const uint8_t *pkt, size_t len, bool expect_id, bt_boot_kbd_t *out);

#endif
