// Backoff after failed authentication (SECURITY.md SEC-7, audit G12): a
// device address that fails to authenticate (wrong or missing key, refused
// pairing) is ignored for a while before its next attempt is accepted,
// doubling with each failure; and many failures within a minute, from any
// addresses, make the bridge ignore every new connection for the rest of
// that minute. Devices already connected are unaffected; the pairing target
// is never blocked (the user is pairing it right now).
#ifndef CORE_AUTH_BACKOFF_H
#define CORE_AUTH_BACKOFF_H

#include <stdbool.h>
#include <stdint.h>

#define AUTH_BACKOFF_SLOTS 8u
#define AUTH_BACKOFF_FIRST_MS 2000u
#define AUTH_BACKOFF_MAX_MS 300000u   // 5 minutes
#define AUTH_SAME_ATTEMPT_MS 1000u  // failures this close together are one attempt
#define AUTH_GLOBAL_WINDOW_MS 60000u
#define AUTH_GLOBAL_MAX 10u           // failures per window before everyone waits

typedef struct {
    uint8_t addr[6];
    uint8_t failures; // 0 = slot free
    uint32_t last_ms;
    uint32_t until_ms;
} auth_backoff_entry_t;

typedef struct {
    auth_backoff_entry_t e[AUTH_BACKOFF_SLOTS];
    uint32_t window_ms;    // global: start of the current minute
    uint8_t window_count;  // failures in it
} auth_backoff_t;

void auth_backoff_init(auth_backoff_t *b);
// Records a failure; returns the wait before this address is accepted again.
uint32_t auth_backoff_failed(auth_backoff_t *b, const uint8_t addr[6], uint32_t now_ms);
// Authenticated: the address starts afresh.
void auth_backoff_succeeded(auth_backoff_t *b, const uint8_t addr[6]);
// True while a new connection from `addr` should be refused.
bool auth_backoff_blocked(const auth_backoff_t *b, const uint8_t addr[6], uint32_t now_ms);

#endif
