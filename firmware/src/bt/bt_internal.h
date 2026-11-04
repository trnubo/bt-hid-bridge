// State shared by bt_gap.c and bt_classic_hid.c.
#ifndef BT_BT_INTERNAL_H
#define BT_BT_INTERNAL_H

#include "bt/bt.h"
#include "core/bonds.h"
#include "core/bt_conn.h"
#include "core/pairing.h"

typedef struct {
    hub_t *hub;
    const settings_t *settings;
    bt_event_fn emit;
    bt_state_t state;
    pairing_t pairing;
    bt_conns_t conns;
    bonds_t bonds;
} bt_ctx_t;

extern bt_ctx_t bt_ctx;

uint32_t bt_now_ms(void);
uint16_t bt_lsto_slots(void);
void bt_save_bonds(void);
void bt_emit_device_state(const uint8_t addr[6], uint8_t state, uint8_t status, uint8_t slot);

// bt_classic_hid.c
void bt_classic_hid_init(void);
bool bt_classic_hid_connect(const uint8_t addr[6]);
void bt_classic_hid_disconnect_addr(const uint8_t addr[6]);
void bt_classic_hid_task(uint32_t now_ms);
void bt_classic_hid_role_change(const uint8_t addr[6], uint8_t role);
void bt_classic_hid_reapply_lsto(void);

#endif
