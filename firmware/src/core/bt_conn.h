// Bluetooth HID connections: BTstack channel id <-> hub slot, and the LED
// output report each keyboard still needs (SPEC §5.5). A link carries one
// control transaction at a time, so LED pushes are queued per connection and
// retried while the channel is busy.
#ifndef CORE_BT_CONN_H
#define CORE_BT_CONN_H

#include <stdbool.h>
#include <stdint.h>

#include "core/devices.h"
#include "core/hid_dev.h"

#define BT_LED_RETRY_MS 50u
// A keyboard that never answers SET_REPORT mustn't block later LED updates.
#define BT_LED_HANDSHAKE_TIMEOUT_MS 1000u

typedef struct {
    bool used;
    bool le;               // HID over GATT (cid = HIDS client cid); else Classic HID host
    uint16_t cid;
    uint8_t addr[6];
    uint8_t slot;          // hub device slot
    uint16_t con_handle;   // ACL / LE link
    bool insecure;         // encryption went off (G22): reports dropped until it's gone
    bool lsto_pending;     // supervision timeout still to be written
    bool reports_have_id;  // input reports carry report ID 1 (boot heuristics)
    // Report protocol (M6): input decoded with the device's descriptor.
    // Until then (e.g. during the SDP query of an incoming connection),
    // keyboard reports go through the boot heuristics.
    bool report_mode;
    bool want_boot;        // SET_PROTOCOL(boot) still to send (channel was busy)
    bool awaiting_descriptor; // Classic: SDP query for the descriptor not done yet
    uint16_t battery_cid;  // BLE Battery Service client (0 = none)
    bool battery_read_pending; // read the level once (notifications only report changes)
    uint32_t battery_get_ms;   // Classic: GET_REPORT the battery report from then (0 = no)
    bool boot_fallback;    // BLE: report mode was tried and was unusable
    // Magic Mouse 2 (M9): Feature SET_REPORT switching multitouch on.
    uint32_t mm_enable_ms;     // send it from then (0 = nothing to send)
    uint32_t mm_give_up_ms;    // control channel busy until then: skip it
    uint8_t mm_tries;
    bool mm_awaiting;          // sent, its handshake not back yet
    uint8_t mm_state;          // PROTO_MM_* (LIST_DEVICES)
    uint8_t mm_resends;        // enables sent again after the mouse ignored one
    hid_dev_t hid;
    uint8_t raw_logged;    // first input reports logged for diagnosis
    // Reconnect latency (M5): first radio contact (connection request or
    // our page / LE connect) -> HID channel open -> first input report.
    uint32_t link_ms;
    uint32_t open_ms;
    bool first_report_seen;
    bool led_pending;      // led_value not yet delivered
    bool led_in_flight;    // SET_REPORT sent, waiting for the handshake
    uint8_t led_value;
    uint32_t led_retry_ms; // not before (after a refused send)
    uint32_t led_sent_ms;
} bt_conn_t;

typedef struct {
    bt_conn_t conn[BRIDGE_MAX_DEVICES];
} bt_conns_t;

void bt_conns_init(bt_conns_t *t);
// Classic and LE channel ids come from separate allocators and may collide,
// so lookups by cid name the transport.
bt_conn_t *bt_conn_open(bt_conns_t *t, bool le, uint16_t cid, const uint8_t addr[6],
                        uint8_t slot);
void bt_conn_close(bt_conn_t *c);
bt_conn_t *bt_conn_by_cid(bt_conns_t *t, bool le, uint16_t cid);
bt_conn_t *bt_conn_by_handle(bt_conns_t *t, uint16_t con_handle);
bt_conn_t *bt_conn_by_slot(bt_conns_t *t, uint8_t slot);
bt_conn_t *bt_conn_by_addr(bt_conns_t *t, const uint8_t addr[6]);

// Wants `leds` delivered (latest value wins).
void bt_conn_led_request(bt_conn_t *c, uint8_t leds);
// True if an LED report should be sent now; `*leds` is the value. The caller
// then reports the attempt with bt_conn_led_sent().
bool bt_conn_led_due(const bt_conn_t *c, uint32_t now_ms, uint8_t *leds);
void bt_conn_led_sent(bt_conn_t *c, bool accepted, uint32_t now_ms);
// SET_REPORT handshake arrived (any result): the channel is free again.
void bt_conn_led_done(bt_conn_t *c);

// A keyboard report showed report-ID framing: remember it (the parser then
// requires ID 1) and push the LEDs again in the matching format, since the
// push on connect went out before the framing was known.
void bt_conn_note_report_id(bt_conn_t *c, uint8_t host_leds);

// How LED output reports are framed for a Classic keyboard.
typedef enum {
    BT_LED_INTR_NO_ID = 0,   // interrupt channel [A2][leds] (boot protocol)
    BT_LED_INTR_ID1 = 1,     // interrupt channel [A2][01][leds] (report protocol)
    BT_LED_CTRL_NO_ID = 2,   // control channel SET_REPORT, no ID
    BT_LED_CTRL_ID1 = 3,     // control channel SET_REPORT, ID 1
} bt_led_format_t;

// Setting classic_led_mode: 0 = auto, else 1 + bt_led_format_t (diagnostics).
// Auto matches the framing of the keyboard's own input reports: a keyboard
// that ignored SET_PROTOCOL(boot) and still sends ID 1 expects ID 1 back.
bt_led_format_t bt_conn_led_format(const bt_conn_t *c, uint8_t led_mode);

#endif
