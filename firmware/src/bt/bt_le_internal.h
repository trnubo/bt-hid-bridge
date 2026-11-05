// State shared by bt_le_link.c (links, pairing, reconnect) and bt_le_hids.c
// (HID service client, reports, LEDs).
#ifndef BT_BT_LE_INTERNAL_H
#define BT_BT_LE_INTERNAL_H

#include "bt/bt_internal.h"
#include "btstack.h"

// An LE link from connection complete until it disconnects. A bt_conn_t (and
// a hub slot) exists only once the HID service is up.
typedef struct {
    bool used;
    hci_con_handle_t handle;
    bd_addr_t conn_addr;    // as connected (may be a resolvable private address)
    uint8_t conn_atype;     // bt_atype_t
    bd_addr_t id_addr;      // identity address (bond key); = conn_addr until known
    uint8_t id_atype;
    uint16_t hids_cid;
    bool hids_started;
    bool new_pairing;       // SM pairing ran on this link (not just re-encryption)
    bool report_requested;  // HIDS client started in report mode
    bool boot_fallback;     // report mode was unusable: boot protocol
    bool restart_boot;      // restart the HIDS client in boot mode (from the task)
    uint32_t link_ms;       // connection complete (reconnect latency)
} le_link_t;

#define LE_LINKS (BRIDGE_MAX_DEVICES + 1u)
extern le_link_t le_links[LE_LINKS];

le_link_t *le_link_by_handle(hci_con_handle_t h);
le_link_t *le_link_by_hids_cid(uint16_t cid);
bool le_table_has_room(void);
void le_fail_pairing(const uint8_t addr[6], uint8_t status);
uint8_t le_atype_from_btstack(uint8_t btstack_type); // bt_atype_t
// Security Manager: pairing (only for the pairing target), re-encryption.
void le_sm_init(void);
// Starts the HID service client on a secured link (report mode unless
// setting report_protocol is 0 or report mode already proved unusable).
void le_start_hids(le_link_t *l);

void bt_le_hids_init(void);
void le_start_battery(bt_conn_t *c);
void le_hids_task(uint32_t now_ms);

#endif
