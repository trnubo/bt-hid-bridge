// Bluetooth adapter (bt/): BTstack events in, core calls out. Policy lives in
// core/pairing.c, core/bt_conn.c, core/bonds.c and core/bt_report.c.
#ifndef BT_BT_H
#define BT_BT_H

#include <stddef.h>
#include <stdint.h>

#include "core/cmd.h"
#include "core/hub.h"
#include "core/settings.h"

typedef enum {
    BT_STATE_OFF = 0,
    BT_STATE_STARTING = 1,
    BT_STATE_WORKING = 2,
    BT_STATE_FAILED = 3,
} bt_state_t;

// Emits a config-interface event (SCAN_RESULT, PAIRING_*, DEVICE_STATE).
typedef void (*bt_event_fn)(uint8_t event, const uint8_t *payload, size_t len);

// After cyw43_arch_init(): loads bonds, configures GAP, pairing and HID host,
// powers on. `hub` gets the Classic keyboards.
void bt_init(hub_t *hub, const settings_t *settings, bt_event_fn emit);
void bt_task(uint32_t now_ms);
// Supervision timeout etc. (applies to new links).
void bt_apply_settings(const settings_t *settings);

bt_state_t bt_state(void);
// Logs the controller's address (also logged at start-up, usually before a
// host is reading the log).
void bt_log_identity(void);
// BTstack and cyw43-driver versions (major, minor, patch) and the
// controller's HCI revision and LMP subversion (0 until read at start-up).
void bt_versions(uint8_t btstack[3], uint8_t cyw43[3], uint16_t *hci_revision,
                 uint16_t *lmp_subversion);
uint8_t bt_pairing_state(void);

// BOOTSEL button controls (M7): pair the first HID device found in pairing
// mode (Just Works); forget every bond.
bool bt_button_pair(void);
void bt_button_forget_all(void);

// hub_io_t.set_device_leds for Bluetooth slots.
void bt_set_device_leds(uint8_t slot, uint8_t leds);

// The config protocol's Bluetooth commands.
extern const cmd_bt_t bt_commands;

#endif
