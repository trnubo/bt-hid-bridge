// libFuzzer harness: data from the radio and from flash.
//   - Classic boot keyboard reports -> bt_boot_kbd_parse -> hub
//   - bond blobs read from flash -> bonds_deserialize / serialize round trip
//   - inquiry results (cod, name) -> pairing_scan_result -> SCAN_RESULT event
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "core/bonds.h"
#include "core/bt_report.h"
#include "core/hub.h"
#include "core/pairing.h"
#include "core/proto_bt.h"

static bool inquiry(uint8_t s) {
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
    const pairing_io_t io = {.start_inquiry = inquiry};
    pairing_init(&p, &io);
    pairing_scan_start(&p, 10);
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
            (void)proto_scan_result_encode(data, cod, -40, pairing_seen(&p, data)->name, out);
        }
        data += 10 + n;
        size -= 10 + n;
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    if (size == 0) return 0;
    switch (data[0] % 3u) {
    case 0: fuzz_report(data + 1, size - 1); break;
    case 1: fuzz_bonds(data + 1, size - 1); break;
    default: fuzz_scan(data + 1, size - 1); break;
    }
    return 0;
}
