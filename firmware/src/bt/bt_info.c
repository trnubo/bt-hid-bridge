// What the bridge reports about its Bluetooth side: own address and the
// stack and controller versions (GET_INFO, SECURITY.md SEC-39).
#include <string.h>

#include "bt/bt_internal.h"
#include "btstack.h"
#include "core/log.h"
#include "cyw43.h"

static uint16_t s_hci_revision, s_lmp_subversion;

void bt_versions(uint8_t btstack[3], uint8_t cyw43[3], uint16_t *hci_revision,
                 uint16_t *lmp_subversion) {
    btstack[0] = BTSTACK_VERSION_MAJOR;
    btstack[1] = BTSTACK_VERSION_MINOR;
    btstack[2] = BTSTACK_VERSION_PATCH;
    cyw43[0] = CYW43_VERSION_MAJOR;
    cyw43[1] = CYW43_VERSION_MINOR;
    cyw43[2] = CYW43_VERSION_MICRO;
    *hci_revision = s_hci_revision;
    *lmp_subversion = s_lmp_subversion;
}

void bt_log_identity(void) {
    if (bt_ctx.state != BT_STATE_WORKING) return;
    bd_addr_t addr;
    gap_local_bd_addr(addr);
    LOG_INFO("bt working, addr %s; BTstack %s, cyw43 %u.%u.%u, controller rev 0x%04x lmp 0x%04x",
             bd_addr_to_str(addr), BTSTACK_VERSION_STRING, CYW43_VERSION_MAJOR, CYW43_VERSION_MINOR,
             CYW43_VERSION_MICRO, s_hci_revision, s_lmp_subversion);
    // Classic Secure Connections needs the controller's support (BTstack
    // turns it on at start-up if the controller has the HCI command); a bond
    // only gets it if the device supports it too.
    LOG_INFO("bt: Classic Secure Connections %s",
             gap_secure_connections_active() ? "on" : "not available on this controller");
}

// HCI Read Local Version Information, sent by BTstack at start-up.
void bt_info_on_command_complete(const uint8_t *packet, uint16_t size) {
    if (hci_event_command_complete_get_command_opcode(packet) !=
        HCI_OPCODE_HCI_READ_LOCAL_VERSION_INFORMATION) {
        return;
    }
    const uint8_t *r = hci_event_command_complete_get_return_parameters(packet);
    if (size < 5u + 9u || r[0] != ERROR_CODE_SUCCESS) return;
    s_hci_revision = little_endian_read_16(r, 2);
    s_lmp_subversion = little_endian_read_16(r, 7);
}

// Why a Classic link went (supervision timeout 0x08, remote ended 0x13,
// we ended 0x16, ...): the HID layer's "disconnected" line doesn't say.
void bt_info_on_disconnect(const uint8_t *packet) {
    if (hci_event_disconnection_complete_get_status(packet) != ERROR_CODE_SUCCESS) return;
    LOG_INFO("link 0x%04x closed, reason 0x%02x",
             hci_event_disconnection_complete_get_connection_handle(packet),
             hci_event_disconnection_complete_get_reason(packet));
}
