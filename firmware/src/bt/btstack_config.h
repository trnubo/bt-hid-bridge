// BTstack configuration (SPEC §6.1). ENABLE_CLASSIC and ENABLE_BLE come from
// the pico_btstack_classic / pico_btstack_ble targets.
#ifndef BTSTACK_CONFIG_H
#define BTSTACK_CONFIG_H

#include "core/bonds.h" // BRIDGE_MAX_DEVICES, BONDS_MAX

// --- Features ----------------------------------------------------------------
#define ENABLE_LE_CENTRAL
// Not used (we never advertise), but this BTstack version's hci.c privacy code
// needs it to compile with ENABLE_LE_CENTRAL.
#define ENABLE_LE_PERIPHERAL
// Bonded keyboards that advertise with resolvable private addresses: the
// controller resolves them against the bonds' IRKs, so the reconnect filter
// accept list can hold identity addresses (used only if the controller
// supports it).
#define ENABLE_LE_PRIVACY_ADDRESS_RESOLUTION
#define ENABLE_LOG_ERROR
#define ENABLE_LOG_INFO
#define ENABLE_PRINTF_HEXDUMP
#define ENABLE_SOFTWARE_AES128
#define ENABLE_MICRO_ECC_FOR_LE_SECURE_CONNECTIONS
#define ENABLE_LE_SECURE_CONNECTIONS
// We answer IO capability requests ourselves: only the pairing target may
// pair (bt_security.c, SECURITY.md SEC-11).
#define ENABLE_EXPLICIT_IO_CAPABILITIES_REPLY

// --- CYW43 transport requirements (btstack_hci_transport_cyw43.c) ------------
#define HCI_OUTGOING_PRE_BUFFER_SIZE 4 // multiple of 4, >= CYW43 header
#define HCI_ACL_CHUNK_SIZE_ALIGNMENT 4
#define HCI_ACL_PAYLOAD_SIZE (255 + 4)
// Limit controller buffers and use controller-to-host flow control so the
// CYW43 shared bus can't overrun.
#define MAX_NR_CONTROLLER_ACL_BUFFERS 3
#define MAX_NR_CONTROLLER_SCO_PACKETS 3
#define ENABLE_HCI_CONTROLLER_TO_HOST_FLOW_CONTROL
#define HCI_HOST_ACL_PACKET_LEN (255 + 4)
#define HCI_HOST_ACL_PACKET_NUM 3
#define HCI_HOST_SCO_PACKET_LEN 120
#define HCI_HOST_SCO_PACKET_NUM 3

// --- Pools, all derived from BRIDGE_MAX_DEVICES -----------------------------
// One extra HCI connection for the device being paired.
#define MAX_NR_HCI_CONNECTIONS (BRIDGE_MAX_DEVICES + 1)
#define MAX_NR_HID_HOST_CONNECTIONS BRIDGE_MAX_DEVICES
#define MAX_NR_HIDS_CLIENTS BRIDGE_MAX_DEVICES
#define MAX_NR_BATTERY_SERVICE_CLIENTS BRIDGE_MAX_DEVICES
// One GATT client per LE link (HIDS client discovery and writes).
#define MAX_NR_GATT_CLIENTS (BRIDGE_MAX_DEVICES + 1)
// Classic HID: control + interrupt per device, plus SDP.
#define MAX_NR_L2CAP_CHANNELS (2 * BRIDGE_MAX_DEVICES + 2)
#define MAX_NR_L2CAP_SERVICES 3
#define MAX_NR_SM_LOOKUP_ENTRIES 3
#define MAX_NR_WHITELIST_ENTRIES BONDS_MAX
#define MAX_NR_LE_DEVICE_DB_ENTRIES BONDS_MAX
#define MAX_NR_SERVICE_RECORD_ITEMS 2

// Bonds kept in flash (more than can be connected at once; core/bonds.h).
#define NVM_NUM_LINK_KEYS BONDS_MAX
#define NVM_NUM_DEVICE_DB_ENTRIES BONDS_MAX

// No malloc. Our GATT server DB is the compiled bt_gatt_db.h (GAP name only).
#define MAX_ATT_DB_SIZE 512

// --- HAL ------------------------------------------------------------------------
#define HAVE_EMBEDDED_TIME_MS
#define HAVE_ASSERT
#define HCI_RESET_RESEND_TIMEOUT_MS 1000

#endif
