// libFuzzer harness: data from the radio and from flash.
//   - Classic boot keyboard reports -> bt_boot_kbd_parse -> hub
//   - bond blobs read from flash -> bonds_deserialize / serialize round trip
//   - inquiry results (cod, name) -> pairing_scan_result -> SCAN_RESULT event
//   - LE advertising data -> bt_adv_parse -> pairing_scan_result_le
//   - HID over GATT boot reports -> bt_le_boot_parse -> hub
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "core/bonds.h"
#include "core/bt_adv.h"
#include "core/bt_report.h"
#include "core/hub.h"
#include "core/pairing.h"
#include "core/proto_bt.h"

static bool start_scan(uint8_t s) {
    (void)s;
    return true;
}

static void fuzz_report(const uint8_t *data, size_t size) {
    static settings_t settings;
    static hub_t hub;
    settings_defaults(&settings);
    hub_init(&hub, &settings, NULL);
    hub_usb_mount(&hub);
    int slot = hub_connect(&hub, DEV_KIND_CLASSIC);
    bt_boot_kbd_t kb;
    if (size > 0 && bt_boot_kbd_parse(data + 1, size - 1, data[0] & 1u, &kb)) {
        hub_keyboard(&hub, (uint8_t)slot, kb.mods, kb.keys, BT_BOOT_KEYS, 0);
        hid_report_t rep;
        while (hub_next_report(&hub, 1, &rep)) hub_report_sent(&hub, &rep);
    }
}

static void fuzz_bonds(const uint8_t *data, size_t size) {
    bonds_t b;
    if (!bonds_deserialize(&b, data, size)) return;
    uint8_t blob[BONDS_BLOB_MAX];
    size_t n = bonds_serialize(&b, blob, sizeof blob);
    bonds_t again;
    if (n == 0 || !bonds_deserialize(&again, blob, n)) __builtin_trap();
    if (memcmp(&b, &again, sizeof b) != 0) __builtin_trap();
}

static void fuzz_scan(const uint8_t *data, size_t size) {
    if (size < 9) return;
    pairing_t p;
    const pairing_io_t io = {.start_scan = start_scan};
    pairing_init(&p, &io);
    pairing_scan_start(&p, 10, 0);
    // Several results from one buffer: [addr 6][cod 3][name_len][name]...
    while (size >= 10) {
        char name[64];
        size_t n = data[9] < size - 10 ? data[9] : size - 10;
        if (n >= sizeof name) n = sizeof name - 1;
        memcpy(name, data + 10, n);
        name[n] = '\0';
        uint32_t cod = (uint32_t)data[6] | ((uint32_t)data[7] << 8) | ((uint32_t)data[8] << 16);
        if (pairing_scan_result(&p, data, cod, name)) {
            uint8_t out[59];
            (void)proto_scan_result_encode(data, BT_ATYPE_CLASSIC, cod, -40,
                                           pairing_seen(&p, data)->name, out);
        }
        data += 10 + n;
        size -= 10 + n;
    }
}

// [addr 6][atype][split] then advertising data, split into adv + scan response.
static void fuzz_adv(const uint8_t *data, size_t size) {
    if (size < 8) return;
    static const pairing_io_t io = {.start_scan = start_scan};
    pairing_t p;
    pairing_init(&p, &io);
    pairing_scan_start(&p, 10, 0);
    uint8_t atype = (uint8_t)(1u + (data[6] & 1u));
    const uint8_t *ad = data + 8;
    size_t n = size - 8, split = data[7] < n ? data[7] : n;
    bt_adv_t adv;
    memset(&adv, 0, sizeof adv);
    (void)bt_adv_parse(ad, split, &adv);
    (void)pairing_scan_result_le(&p, data, atype, &adv);
    (void)bt_adv_parse(ad + split, n - split, &adv);
    if (adv.name[BOND_NAME_MAX] != '\0') __builtin_trap();
    if (pairing_scan_result_le(&p, data, atype, &adv)) {
        const pairing_seen_t *s = pairing_seen(&p, data);
        if (s == NULL) __builtin_trap();
        uint8_t out[59];
        (void)proto_scan_result_encode(data, atype, s->cod, -60, s->name, out);
    }
}

static void fuzz_le_report(const uint8_t *data, size_t size) {
    if (size < 1) return;
    static settings_t settings;
    static hub_t hub;
    settings_defaults(&settings);
    hub_init(&hub, &settings, NULL);
    hub_usb_mount(&hub);
    int slot = hub_connect(&hub, DEV_KIND_BLE);
    // Several reports from one buffer: [id][len][report...]
    while (size >= 2) {
        size_t n = data[1] < size - 2 ? data[1] : size - 2;
        bt_le_boot_t r;
        switch (bt_le_boot_parse(data[0], data + 2, n, &r)) {
        case BT_LE_BOOT_KEYBOARD:
            hub_keyboard(&hub, (uint8_t)slot, r.kbd.mods, r.kbd.keys, BT_BOOT_KEYS, 0);
            break;
        case BT_LE_BOOT_MOUSE: hub_mouse(&hub, (uint8_t)slot, r.buttons, r.dx, r.dy, r.wheel, 0, 0); break;
        default: break;
        }
        data += 2 + n;
        size -= 2 + n;
        hid_report_t rep;
        // Drain sometimes (every other report) so the keyboard queue fills.
        if (size & 1u) {
            while (hub_next_report(&hub, 1, &rep)) hub_report_sent(&hub, &rep);
        }
    }
    hid_report_t rep;
    int guard = 0;
    while (hub_next_report(&hub, 1, &rep)) {
        hub_report_sent(&hub, &rep);
        if (++guard > 64) __builtin_trap(); // queue must drain
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (size == 0) return 0;
    switch (data[0] % 5u) {
    case 0: fuzz_report(data + 1, size - 1); break;
    case 1: fuzz_bonds(data + 1, size - 1); break;
    case 2: fuzz_scan(data + 1, size - 1); break;
    case 3: fuzz_adv(data + 1, size - 1); break;
    default: fuzz_le_report(data + 1, size - 1); break;
    }
    return 0;
}
