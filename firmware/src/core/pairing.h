// Discovery and pairing policy (SPEC §6.2, §6.4). One device at a time,
// started explicitly from the config interface, or from the BOOTSEL button
// (auto mode: pair the first HID device found in pairing mode, Just Works,
// since there is no screen for a passkey). The BTstack adapter runs the
// actions through pairing_io_t and reports what happened back.
#ifndef CORE_PAIRING_H
#define CORE_PAIRING_H

#include <stdbool.h>
#include <stdint.h>

#include "core/bonds.h"
#include "core/bt_adv.h"
#include "core/proto.h"

#define PAIRING_TIMEOUT_MS 60000u
#define PAIRING_SCAN_MAX_S 60u
#define PAIRING_SEEN_MAX 16u
// PAIR without an address type: use the one seen in the last scan, else Classic.
#define PAIRING_ATYPE_AUTO 0xFFu
// Button pairing: how long to look for a device in pairing mode.
#define PAIRING_AUTO_SCAN_S 30u
#define PAIRING_PIN_DIGITS 6u

typedef enum {
    PAIRING_IDLE = 0,
    PAIRING_SCANNING = 1,
    PAIRING_CONNECTING = 2, // pairing + HID connection in progress
} pairing_state_t;

// DEVICE_STATE event states (PROTOCOL.md).
typedef enum {
    DEV_STATE_PAIRING = 1,
    DEV_STATE_PAIRED = 2,
    DEV_STATE_CONNECTED = 3,
    DEV_STATE_DISCONNECTED = 4,
    DEV_STATE_FAILED = 5,
    DEV_STATE_FORGOTTEN = 6,
    DEV_STATE_SCAN_COMPLETE = 7, // addr all zero
} dev_state_t;

typedef struct {
    // Classic inquiry and LE scan together; pairing stops both at the deadline.
    bool (*start_scan)(uint8_t duration_s);
    void (*stop_scan)(void);
    void (*set_discoverable)(bool on);
    bool (*connect)(const uint8_t addr[6], uint8_t atype); // start pairing + HID connection
    void (*cancel)(const uint8_t addr[6], uint8_t atype);  // gave up (timeout)
    void (*device_state)(const uint8_t addr[6], dev_state_t state, uint8_t status);
    // Auto mode: claim no display/keyboard so devices pair with Just Works
    // (true when it starts, false when it ends). Optional.
    void (*set_just_works)(bool on);
} pairing_io_t;

typedef struct {
    uint8_t addr[6];
    uint8_t atype;  // bt_atype_t
    uint32_t cod;   // Classic: class of device; LE: appearance (0 = unknown)
    bool discoverable; // in pairing mode (Classic inquiry: always; LE: AD flags)
    char name[BOND_NAME_MAX + 1u];
} pairing_seen_t;

typedef struct {
    pairing_state_t state;
    bool auto_pair;            // button pairing: scan, then pair the first device found
    uint8_t target[6];
    uint8_t target_atype;
    bool allow_legacy;         // this window may use a legacy PIN (user opted in)
    uint32_t deadline_ms;      // pairing gives up
    uint32_t scan_deadline_ms; // scan ends
    pairing_seen_t seen[PAIRING_SEEN_MAX];
    uint8_t seen_count;
    pairing_io_t io;
} pairing_t;

void pairing_init(pairing_t *p, const pairing_io_t *io);

// Major class 0x05 (Peripheral): keyboards, mice, combos.
bool bt_cod_is_hid(uint32_t cod);
// A Peripheral whose minor class says pointing device only (a mouse): its
// reports must never go through the boot keyboard heuristics.
bool bt_cod_is_pointer_only(uint32_t cod);

proto_st_t pairing_scan_start(pairing_t *p, uint8_t duration_s, uint32_t now_ms);
proto_st_t pairing_scan_stop(pairing_t *p);
// Button pairing: scans for PAIRING_AUTO_SCAN_S and pairs the first HID
// device found in pairing mode (pairing_task picks it). BUSY while pairing.
proto_st_t pairing_auto_start(pairing_t *p, uint32_t now_ms);
// Classic inquiry result: returns true if it should be reported (HID, not
// yet seen this scan, or now with a name). Remembers cod/name for pairing.
bool pairing_scan_result(pairing_t *p, const uint8_t addr[6], uint32_t cod, const char *name);
// LE advertising report or scan response (parsed). Reported like Classic
// results; a scan response without the HID UUID still adds the name to a
// device already seen.
bool pairing_scan_result_le(pairing_t *p, const uint8_t addr[6], uint8_t atype,
                            const bt_adv_t *adv);

// atype: bt_atype_t, or PAIRING_ATYPE_AUTO. allow_legacy: the user accepted
// legacy PIN pairing for this device (SECURITY.md §5.4).
proto_st_t pairing_pair(pairing_t *p, const uint8_t addr[6], uint8_t atype, bool allow_legacy,
                        uint32_t now_ms);
// The HID connection to the target opened (status 0) or failed.
void pairing_finished(pairing_t *p, const uint8_t addr[6], uint8_t status);
// Ends the scan at its deadline, starts an auto-mode pairing, and gives up
// pairing after PAIRING_TIMEOUT_MS.
void pairing_task(pairing_t *p, uint32_t now_ms);

bool pairing_is_target(const pairing_t *p, const uint8_t addr[6]);
const pairing_seen_t *pairing_seen(const pairing_t *p, const uint8_t addr[6]);

// Incoming HID connection: only bonded devices, or the one being paired.
bool pairing_accept_incoming(const pairing_t *p, const uint8_t addr[6], bool bonded);

// New keys only for the target of an open pairing window (SECURITY.md
// SEC-11): a device spoofing a bonded address must not pair afresh and take
// over the bond. Bonded devices reconnect with their stored key.
bool pairing_may_pair(const pairing_t *p, const uint8_t addr[6]);

// Legacy PIN pairing only when may_pair and the user opted in for it.
bool pairing_may_use_legacy_pin(const pairing_t *p, const uint8_t addr[6]);

// A PAIRING_PIN_DIGITS-digit PIN from a random number (never a fixed one).
void pairing_pin_from_random(uint32_t random, char out[PAIRING_PIN_DIGITS + 1u]);

#endif
