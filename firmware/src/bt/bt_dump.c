// BTstack's own diagnostics (log_info/log_error and HCI events/commands)
// forwarded into our log at debug level, so `bridgectl logs --level debug`
// shows them without the UART. Costs nothing above debug level.
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>

#include "bt/bt_internal.h"
#include "btstack.h"
#include "core/log.h"
#include "hci_dump.h"

static void dump_reset(void) {
}

// HCI packets that carry keys, PINs or IRKs: never logged, not even at debug
// level (SECURITY.md SEC-34).
static bool carries_secret(uint8_t packet_type, const uint8_t *packet, uint16_t len) {
    if (packet_type == HCI_EVENT_PACKET) {
        return len > 0 && (packet[0] == HCI_EVENT_LINK_KEY_NOTIFICATION ||
                           packet[0] == HCI_EVENT_RETURN_LINK_KEYS);
    }
    if (len < 2) return false;
    switch ((uint16_t)(packet[0] | (packet[1] << 8))) {
    case 0x040B: // Link Key Request Reply
    case 0x040D: // PIN Code Request Reply
    case 0x2017: // LE Encrypt
    case 0x2019: // LE Enable Encryption (LTK)
    case 0x201A: // LE Long Term Key Request Reply
    case 0x2027: // LE Add Device To Resolving List (IRKs)
        return true;
    default:
        return false;
    }
}

static void dump_packet(uint8_t packet_type, uint8_t in, uint8_t *packet, uint16_t len) {
    if (log_get_level() > LOG_LEVEL_DEBUG) return;
    // Events and commands only: ACL data would flood the log stream.
    if (packet_type != HCI_EVENT_PACKET && packet_type != HCI_COMMAND_DATA_PACKET) return;
    if (packet_type == HCI_EVENT_PACKET && len > 0 &&
        (packet[0] == HCI_EVENT_NUMBER_OF_COMPLETED_PACKETS ||
         packet[0] == HCI_EVENT_TRANSPORT_PACKET_SENT || packet[0] == GAP_EVENT_ADVERTISING_REPORT ||
         packet[0] == HCI_EVENT_LE_META)) {
        return; // periodic noise
    }
    if (carries_secret(packet_type, packet, len)) {
        LOG_DEBUG("hci %s %s(%u): (key material, not shown)", in ? "<" : ">",
                  packet_type == HCI_EVENT_PACKET ? "evt" : "cmd", len);
        return;
    }
    char hex[3 * 14 + 1] = {0};
    for (uint16_t i = 0; i < len && i < 14u; i++) snprintf(hex + 3 * i, 4, "%02x ", packet[i]);
    LOG_DEBUG("hci %s %s(%u): %s", in ? "<" : ">",
              packet_type == HCI_EVENT_PACKET ? "evt" : "cmd", len, hex);
}

static void dump_message(int level, const char *format, va_list args) {
    (void)level;
    if (log_get_level() > LOG_LEVEL_DEBUG) return;
    char line[96];
    vsnprintf(line, sizeof line, format, args);
    LOG_DEBUG("bts: %s", line);
}

static const hci_dump_t k_dump = {
    .reset = dump_reset,
    .log_packet = dump_packet,
    .log_message = dump_message,
};

void bt_dump_init(void) {
    hci_dump_init(&k_dump);
}
