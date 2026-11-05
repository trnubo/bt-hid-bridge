// Classic outgoing connection scheduling: pairing connects and reconnect
// pages, one SDP stage at a time (BTstack limitation, below), the page
// timeout for each, and when each link was first heard of (latency log).
#include <string.h>

#include "bt/bt_internal.h"
#include "btstack.h"
#include "core/log.h"

// Outgoing connects (pairing, reconnect pages) always use BTstack's report
// mode: SDP, then control *and* interrupt channel; boot protocol, when
// wanted, is requested afterwards. BTstack's boot mode sends SET_PROTOCOL as
// soon as the control channel is up and only opens the interrupt channel
// after the reply; the Apple Magic Keyboard never replies before both
// channels exist, so that stalled until the keyboard gave up
// (docs/hw-tests/M5.md).
#define OUTGOING_MODE HID_PROTOCOL_MODE_REPORT

// When each link was first heard of (incoming connection request, or our
// page), for the reconnect latency log. Looked up when the HID channel opens.
typedef struct {
    bool used;
    uint8_t addr[6];
    uint32_t ms;
} link_start_t;
static link_start_t s_link_start[BRIDGE_MAX_DEVICES + 1u];
static uint8_t s_link_next;

static void note_link_start(const uint8_t addr[6]) {
    link_start_t *e = NULL;
    for (size_t i = 0; i < sizeof s_link_start / sizeof s_link_start[0]; i++) {
        if (s_link_start[i].used && memcmp(s_link_start[i].addr, addr, 6) == 0) e = &s_link_start[i];
    }
    if (e == NULL) {
        e = &s_link_start[s_link_next];
        s_link_next = (uint8_t)((s_link_next + 1u) % (sizeof s_link_start / sizeof s_link_start[0]));
    }
    e->used = true;
    memcpy(e->addr, addr, 6);
    e->ms = bt_now_ms();
}

static uint32_t take_link_start(const uint8_t addr[6], uint32_t fallback) {
    for (size_t i = 0; i < sizeof s_link_start / sizeof s_link_start[0]; i++) {
        link_start_t *e = &s_link_start[i];
        if (e->used && memcmp(e->addr, addr, 6) == 0) {
            e->used = false;
            return e->ms;
        }
    }
    return fallback;
}

static void pending_set(const uint8_t addr[6], uint16_t cid);

void bt_classic_hid_connection_request(const uint8_t addr[6]) {
    note_link_start(addr);
}

// Outgoing HID connection not yet open (pairing or reconnect page), so a
// timeout can abort it: otherwise BTstack keeps it and refuses new connects
// to that address.
static struct {
    bool used;
    uint8_t addr[6];
    uint16_t cid;
} s_pending;

// BTstack's HID host runs one SDP query at a time through a single shared
// request: a report-mode connect issued while another connection's query is
// queued is never started, and can't be cancelled either (hid_host_disconnect
// ignores a connection without channels), so that address stays refused
// (0x0C) until reboot. Seen in M7 when button pairing met a reconnect page.
// So outgoing connects wait until no connection is in its SDP stage: our own
// pending connect, or a connection still waiting for its descriptor.
static struct {
    bool used;
    uint8_t addr[6];
} s_deferred;

static bool sdp_busy(void) {
    if (s_pending.used) return true;
    for (size_t i = 0; i < BRIDGE_MAX_DEVICES; i++) {
        const bt_conn_t *c = &bt_ctx.conns.conn[i];
        if (c->used && !c->le && c->awaiting_descriptor) return true;
    }
    return false;
}

static bool start_connect(const uint8_t addr[6]) {
    bd_addr_t a;
    memcpy(a, addr, 6);
    uint16_t cid;
    uint8_t st = hid_host_connect(a, OUTGOING_MODE, &cid);
    if (st != ERROR_CODE_SUCCESS) {
        LOG_WARN("hid connect %s failed 0x%02x", bd_addr_to_str(a), st);
        return false;
    }
    note_link_start(addr);
    pending_set(addr, cid);
    return true;
}

// Pairing connects: started from bt_classic_hid_task once no other
// connection is in its SDP stage and the pairing page timeout is set.
bool bt_classic_hid_connect(const uint8_t addr[6]) {
    s_deferred.used = true;
    memcpy(s_deferred.addr, addr, 6);
    if (sdp_busy()) LOG_INFO("hid: %s waits for another connection's setup", bd_addr_to_str(addr));
    return true;
}

// The controller's page timeout as last written (bt_gap.c sets it at init).
static uint16_t s_page_timeout = BT_PAGE_TIMEOUT_RECONNECT;

// Writes the page timeout if it differs; false if the command can't go out
// yet (try again next pass). Commands run in order, so it applies to the
// page that follows.
static bool set_page_timeout(uint16_t slots) {
    if (slots == s_page_timeout) return true;
    if (!hci_can_send_command_packet_now()) return false;
    hci_send_cmd(&hci_write_page_timeout, slots);
    s_page_timeout = slots;
    return true;
}

static void deferred_task(void) {
    if (!s_deferred.used || sdp_busy() || !set_page_timeout(BT_PAGE_TIMEOUT_PAIRING)) return;
    s_deferred.used = false;
    if (!start_connect(s_deferred.addr)) {
        pairing_finished(&bt_ctx.pairing, s_deferred.addr, ERROR_CODE_COMMAND_DISALLOWED);
    }
}


static void pending_set(const uint8_t addr[6], uint16_t cid) {
    s_pending.used = true;
    memcpy(s_pending.addr, addr, 6);
    s_pending.cid = cid;
}

static void pending_clear(const uint8_t addr[6]) {
    if (s_pending.used && memcmp(s_pending.addr, addr, 6) == 0) s_pending.used = false;
}

void bt_classic_hid_disconnect_addr(const uint8_t addr[6]) {
    bt_conn_t *c = bt_conn_by_addr(&bt_ctx.conns, addr);
    if (s_deferred.used && memcmp(s_deferred.addr, addr, 6) == 0) s_deferred.used = false;
    if (c != NULL && !c->le) {
        hid_host_disconnect(c->cid);
    } else if (s_pending.used && memcmp(s_pending.addr, addr, 6) == 0) {
        LOG_INFO("hid: aborting connection to %s", bd_addr_to_str(addr));
        hid_host_disconnect(s_pending.cid);
        s_pending.used = false;
    }
}

void bt_classic_hid_want_bonds(void) {
    uint32_t now = bt_now_ms();
    for (size_t i = 0; i < bt_ctx.bonds.count; i++) {
        const bond_t *b = &bt_ctx.bonds.entry[i];
        if (b->atype == BT_ATYPE_CLASSIC && bt_conn_by_addr(&bt_ctx.conns, b->addr) == NULL) {
            reconnect_want(&bt_ctx.reconnect, b->addr, now);
        }
    }
}

// Bridge-initiated paging (SPEC §6.4): one bonded device at a time.
static void reconnect_task(uint32_t now_ms) {
    bool can_page = bt_ctx.state == BT_STATE_WORKING && bt_ctx.settings->classic_reconnect &&
                    bt_ctx.pairing.state == PAIRING_IDLE && !sdp_busy() &&
                    devices_count(&bt_ctx.hub->devices) < BRIDGE_MAX_DEVICES;
    uint8_t a[6];
    if (can_page && !set_page_timeout(BT_PAGE_TIMEOUT_RECONNECT)) return; // next pass
    if (!reconnect_due(&bt_ctx.reconnect, now_ms, can_page, a)) return;
    if (bt_conn_by_addr(&bt_ctx.conns, a) != NULL) {
        reconnect_result(&bt_ctx.reconnect, a, true, now_ms); // already back
        return;
    }
    bd_addr_t addr;
    memcpy(addr, a, 6);
    uint16_t cid;
    uint8_t st = hid_host_connect(addr, OUTGOING_MODE, &cid);
    if (st != ERROR_CODE_SUCCESS) {
        // e.g. it is connecting to us right now
        reconnect_result(&bt_ctx.reconnect, a, false, now_ms);
        return;
    }
    note_link_start(a);
    pending_set(a, cid);
    LOG_INFO("reconnect: paging %s", bd_addr_to_str(addr));
}

uint32_t classic_link_opened(const uint8_t addr[6], uint32_t now_ms) {
    pending_clear(addr);
    return take_link_start(addr, now_ms);
}

void classic_connect_task(uint32_t now_ms) {
    deferred_task();
    reconnect_task(now_ms);
}
