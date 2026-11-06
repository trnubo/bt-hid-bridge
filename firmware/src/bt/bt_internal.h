// State shared by bt_gap.c, bt_classic_hid.c and bt_le_*.c.
#ifndef BT_BT_INTERNAL_H
#define BT_BT_INTERNAL_H

#include "bt/bt.h"
#include "core/auth_backoff.h"
#include "core/battery.h"
#include "core/bonds.h"
#include "core/bt_conn.h"
#include "core/pairing.h"
#include "core/reconnect.h"

typedef struct {
    hub_t *hub;
    const settings_t *settings;
    bt_event_fn emit;
    bt_state_t state;
    pairing_t pairing;
    bt_conns_t conns;
    bonds_t bonds;
    reconnect_t reconnect;
    battery_table_t batteries; // last levels of disconnected devices;
    auth_backoff_t backoff;    // addresses that failed to authenticate (G12)
} bt_ctx_t;

extern bt_ctx_t bt_ctx;

// Page timeouts (0.625 ms slots): background reconnect pages give up fast
// (the radio doesn't page scan while paging); a pairing connect waits the
// full default for a device that has just been switched on (M7: one button
// pairing failed with page timeout 0x04 at 2.56 s).
#define BT_PAGE_TIMEOUT_RECONNECT 0x1000u // 2.56 s
#define BT_PAGE_TIMEOUT_PAIRING 0x2000u   // 5.12 s

uint32_t bt_now_ms(void);
// Emits the BATTERY event (and a log line) if the connection's battery
// changed since it was last announced.
void bt_emit_battery(bt_conn_t *c);
// A connection is closing: keep its last battery level for LIST_DEVICES.
void bt_keep_battery(const bt_conn_t *c);
// First input report on a connection: logs the reconnect latency once.
void bt_note_first_report(bt_conn_t *c);
// "hid: slot N report protocol: keyboard consumer ..." (both transports).
void bt_log_layout(const char *who, uint8_t slot, const hid_layout_t *l, unsigned status);
// Disconnects and deletes one bond (keys, record, reconnect, battery).
void bt_forget_one(const uint8_t addr[6]);
uint16_t bt_lsto_slots(void);
void bt_save_bonds(void);
void bt_emit_device_state(const uint8_t addr[6], uint8_t state, uint8_t status, uint8_t slot);
// A HID connection came up: add or refresh the bond record (name and class
// from the scan, looked up by the address we connected to). An evicted
// oldest bond is forgotten properly first.
void bt_remember_bond(const uint8_t addr[6], uint8_t atype, const uint8_t seen_addr[6],
                      bool new_pairing);

// bt_classic_hid.c
void bt_classic_hid_init(void);
bool bt_classic_hid_connect(const uint8_t addr[6]);
void bt_classic_hid_disconnect_addr(const uint8_t addr[6]);
void bt_classic_hid_task(uint32_t now_ms);
void bt_classic_hid_role_change(const uint8_t addr[6], uint8_t role);
void bt_classic_hid_reapply_lsto(void);
void bt_classic_hid_connection_request(const uint8_t addr[6]); // HCI connection request (incoming)
// Bonded Classic devices to try to reach after boot (bridge-initiated paging).
void bt_classic_hid_want_bonds(void);
// bt_classic_connect.c: a Classic HID connection opened (or failed): ends
// its pending connect, returns when the link was first heard of.
uint32_t classic_link_opened(const uint8_t addr[6], uint32_t now_ms);
void classic_connect_task(uint32_t now_ms);
// bt_classic_report.c (report protocol, M6)
void classic_on_descriptor(const uint8_t *packet);
void classic_on_set_protocol_response(const uint8_t *packet);
void classic_request_boot(bt_conn_t *c);
void classic_layout_report(bt_conn_t *c, const uint8_t *r, uint16_t len);
void classic_send_layout_leds(bt_conn_t *c, uint8_t leds, uint32_t now_ms);
void classic_battery_task(bt_conn_t *c, uint32_t now_ms);
void classic_on_get_report(const uint8_t *packet);
// bt_security.c: pairing policy, PINs, passkeys (SPEC M10).
void bt_security_init(void);
void bt_security_task(void);
void bt_security_on_io_cap_request(const uint8_t *packet);
void bt_security_on_pin_request(const uint8_t *packet);
void bt_security_on_passkey(const uint8_t *packet);
// Backoff after failed authentication (core/auth_backoff.c, SEC-7).
void bt_security_auth_failed(const uint8_t addr[6], const char *what);
void bt_security_auth_ok(const uint8_t addr[6]);
// True (and logged) if a new connection from `addr` must be dropped.
bool bt_security_blocked(const uint8_t addr[6]);
void bt_security_on_connection_complete(const uint8_t *packet);
void bt_security_on_auth_complete(const uint8_t *packet);
void bt_security_on_encryption_change(const uint8_t *packet);

void classic_mm_task(bt_conn_t *c, uint32_t now_ms);
void classic_on_mm_enable(bt_conn_t *c, uint8_t handshake);

// bt_info.c: HCI Read Local Version Information (controller firmware).
void bt_info_on_command_complete(const uint8_t *packet, uint16_t size);
void bt_info_on_disconnect(const uint8_t *packet);

// bt_dump.c: BTstack logs and HCI events into our log (debug level).
void bt_dump_init(void);

// bt_le_link.c, bt_le_hids.c
void bt_le_init(void);
void bt_le_apply_settings(void);
void bt_le_hci_event(const uint8_t *packet);
void bt_le_hids_handler(uint8_t packet_type, uint16_t channel, uint8_t *packet, uint16_t size);
void bt_le_hid_task(uint32_t now_ms);
void bt_le_scan(bool on);
bool bt_le_connect(const uint8_t addr[6], uint8_t atype);
void bt_le_cancel(const uint8_t addr[6]);
void bt_le_disconnect_addr(const uint8_t addr[6]);
void bt_le_forget(const uint8_t addr[6], uint8_t atype);
// bt_le_sm.c: LINK_SEC_* of an LE bond (identity address) and its key size.
uint8_t bt_le_bond_security(const uint8_t addr[6], uint8_t *key_size);
// Rebuilds the list of bonded LE devices we connect to when they advertise.
void bt_le_refresh_reconnect(void);

#endif
