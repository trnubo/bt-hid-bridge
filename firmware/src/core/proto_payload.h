// Payload layouts for GET_INFO, GET_STATUS and the LOG event.
// Byte offsets are documented in protocol/PROTOCOL.md.
#ifndef CORE_PROTO_PAYLOAD_H
#define CORE_PROTO_PAYLOAD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define PROTO_INFO_GIT_LEN 20u
#define PROTO_INFO_BOARD_LEN 16u
#define PROTO_INFO_SIZE (6u + PROTO_INFO_GIT_LEN + PROTO_INFO_BOARD_LEN + 10u)

// GET_INFO build_flags
#define PROTO_BUILD_DEBUG (1u << 0)
#define PROTO_BUILD_INJECT (1u << 1)
#define PROTO_BUILD_RESET_IFACE (1u << 2)

typedef struct {
    uint8_t fw_major, fw_minor, fw_patch;
    uint16_t build_flags;
    const char *git;   // truncated to PROTO_INFO_GIT_LEN
    const char *board; // truncated to PROTO_INFO_BOARD_LEN
    // Bluetooth stack versions (SECURITY.md SEC-39): BTstack, cyw43-driver,
    // and the controller firmware (HCI revision, LMP subversion; 0 = unknown).
    uint8_t btstack[3];
    uint8_t cyw43[3];
    uint16_t ctrl_hci_revision;
    uint16_t ctrl_lmp_subversion;
} proto_info_t;

// GET_STATUS flags
#define PROTO_STATUS_MOUNTED (1u << 0)
#define PROTO_STATUS_SUSPENDED (1u << 1)
#define PROTO_STATUS_WAKEUP_ENABLED (1u << 2)
#define PROTO_STATUS_LOG_SUBSCRIBED (1u << 3)

#define PROTO_STATUS_SIZE 57u

typedef struct {
    uint8_t flags;
    uint8_t protocol_if0; // 0 = boot, 1 = report
    uint8_t protocol_if1;
    uint8_t leds;
    uint8_t reset_reason;
    uint32_t uptime_s;
    uint32_t reports_in;
    uint32_t reports_out;
    uint32_t reports_dropped;
    uint32_t cfg_rx;
    uint32_t cfg_tx;
    uint32_t cfg_errors;
    uint32_t events_dropped;
    uint32_t reset_chip_raw;
    uint32_t reset_wd_raw;
    uint32_t wakeups;            // remote wakeup requests
    uint32_t boot_protocol_sets; // SET_PROTOCOL(boot) on interface 0
    uint8_t devices;             // connected devices (Bluetooth and virtual)
    uint8_t bt_state;            // 0 off, 1 starting, 2 working, 3 failed
    uint8_t pairing_state;       // pairing_state_t
} proto_status_t;

// GET_STATS (benchmark counters). Request: [] or [flags]; flag bit 0 starts a
// new measurement window after reading.
#define PROTO_STATS_FLAG_RESET (1u << 0)
// PAIR [addr][atype][flags]: bit 0 allows legacy PIN pairing for this device.
#define PROTO_PAIR_ALLOW_LEGACY (1u << 0)
#define PROTO_STATS_SLOTS_MAX 7u
#define PROTO_STATS_HEADER 23u
#define PROTO_STATS_SLOT_SIZE 5u

typedef struct {
    uint32_t window_ms;      // since the window started (boot or last reset)
    uint32_t loops;          // main loop iterations in the window
    uint32_t loop_max_us;    // longest iteration in the window
    uint32_t reports_ignored;
    uint8_t kbq_max;         // keyboard state queue high-water mark (since boot)
    uint8_t busy_pct;        // share of the window the loop was working, not sleeping
    uint8_t slots;           // entries in slot[] (BRIDGE_MAX_DEVICES)
    uint32_t rate_limited;   // reports dropped by the per-device rate limit (since boot)
    struct {
        uint8_t kind;        // dev_kind_t, 0 = free
        uint32_t reports;    // accepted since the device connected
    } slot[PROTO_STATS_SLOTS_MAX];
} proto_stats_t;

// LOG event: [level][flags][text...]. FLAG_MORE: the line continues in the
// next LOG event.
#define PROTO_LOG_FLAG_MORE (1u << 0)
#define PROTO_LOG_TEXT_MAX 57u

size_t proto_info_encode(const proto_info_t *info, uint8_t *out);     // PROTO_INFO_SIZE
size_t proto_status_encode(const proto_status_t *st, uint8_t *out);   // PROTO_STATUS_SIZE
size_t proto_stats_encode(const proto_stats_t *st, uint8_t *out);
// Encodes up to PROTO_LOG_TEXT_MAX bytes of text; returns payload length.
size_t proto_log_encode(uint8_t level, bool more, const char *text, size_t len, uint8_t *out);

#endif
