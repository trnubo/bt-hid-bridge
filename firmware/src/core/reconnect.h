// Bridge-initiated reconnect for bonded Classic devices (SPEC §6.4, M5).
// Most keyboards page the bridge themselves on a keypress; some only wait to
// be paged. After a boot or a link loss each bonded device gets a short grace
// period to come back by itself, then the bridge pages it with exponential
// backoff. Paging occupies the radio (no page scan while it runs), so it is
// bounded: one device at a time, and only for RECONNECT_WINDOW_MS after the
// trigger, which covers a keyboard that is just out of range or rebooting
// without paging a switched-off one forever.
#ifndef CORE_RECONNECT_H
#define CORE_RECONNECT_H

#include <stdbool.h>
#include <stdint.h>

#include "core/bonds.h"

#define RECONNECT_GRACE_MS 3000u       // device's own chance first
#define RECONNECT_BACKOFF_MIN_MS 1000u // after the first failed page
#define RECONNECT_BACKOFF_MAX_MS 60000u
#define RECONNECT_WINDOW_MS 300000u    // give up 5 min after the trigger
#define RECONNECT_ATTEMPT_MAX_MS 15000u // page result overdue: treat as failed

typedef struct {
    bool active;
    uint8_t addr[6];
    uint32_t started_ms; // trigger (boot / link loss)
    uint32_t next_ms;    // next page not before
    uint32_t backoff_ms;
    uint16_t attempts;
} reconnect_entry_t;

typedef struct {
    reconnect_entry_t e[BONDS_MAX];
    bool busy; // a page is in progress
    uint8_t busy_addr[6];
    uint32_t busy_since_ms;
} reconnect_t;

void reconnect_init(reconnect_t *r);
// Start (or restart) trying to reach `addr`: after boot or a link loss.
void reconnect_want(reconnect_t *r, const uint8_t addr[6], uint32_t now_ms);
// Connected (by either side) or forgotten: stop.
void reconnect_cancel(reconnect_t *r, const uint8_t addr[6]);
// The device to page now, if any (one at a time). The caller pages it and
// reports the result with reconnect_result(); `can_page` false (pairing,
// table full, setting off) just defers.
bool reconnect_due(reconnect_t *r, uint32_t now_ms, bool can_page, uint8_t out_addr[6]);
// The page started by reconnect_due finished (connected or not), or could
// not be started.
void reconnect_result(reconnect_t *r, const uint8_t addr[6], bool connected, uint32_t now_ms);
bool reconnect_active(const reconnect_t *r, const uint8_t addr[6]);

#endif
