// The keyboard pipeline: devices in, USB reports out. Bluetooth adapters and
// INJECT feed devices through hub_connect/hub_keyboard/...; the USB adapter
// forwards host events and pulls reports with hub_next_report.
#ifndef CORE_HUB_H
#define CORE_HUB_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/devices.h"
#include "core/kb_merge.h"
#include "core/leds.h"
#include "core/router.h"
#include "core/settings.h"
#include "core/usb_state.h"

// Retry interval while the host stays suspended after a wakeup request.
#define HUB_WAKEUP_RETRY_MS 1000u
// Reports per second accepted from one Bluetooth device (SECURITY.md SEC-30).
#define HUB_RATE_MAX 1000u

// Keyboard states waiting for the host (see hub_t.kbq).
#define HUB_KB_QUEUE 8u

typedef struct {
    leds_push_fn set_device_leds;
    void (*remote_wakeup)(void);
} hub_io_t;

typedef struct {
    uint32_t reports_in;      // device reports accepted
    uint32_t reports_out;     // HID input reports sent to the host
    // Input lost: unknown device; keys > 0x7F on NKRO; keyboard state queue
    // overflow (a press/release the host never saw).
    uint32_t reports_dropped;
    // Device reports we don't use (other report IDs, malformed). Expected
    // with some devices; not a loss.
    uint32_t reports_ignored;
    uint32_t rate_limited;       // reports over a device's rate limit (HUB_RATE_MAX), dropped
    uint32_t wakeups;            // remote wakeup requests
    uint32_t boot_protocol_sets; // SET_PROTOCOL(boot) on interface 0 (BIOS diagnostics)
    uint8_t kbq_max;             // keyboard queue high-water mark
} hub_counters_t;

typedef struct {
    uint8_t mods;
    uint8_t keys[KB_BITMAP_BYTES];
} kb_state_t;

typedef struct {
    devices_t devices;
    usb_state_t usb;
    router_t router;
    merged_t merged;
    const settings_t *settings;
    hub_io_t io;
    hub_counters_t counters;
    bool wakeup_requested;
    uint32_t wakeup_at_ms;
    // Reports are state-based, so a press and release arriving between two
    // USB polls (e.g. a burst of Bluetooth packets) would cancel out and the
    // host would never see the key. When the keyboard state changes before
    // the previous state reached the host, the previous state is queued and
    // sent first, one per poll.
    kb_state_t kbq[HUB_KB_QUEUE];
    uint8_t kbq_head, kbq_count;
    bool kb_latest_sent; // merged keyboard state has reached the host
} hub_t;

void hub_init(hub_t *h, const settings_t *settings, const hub_io_t *io);

// Devices. Report functions return false (and count a drop) for an unknown id.
int hub_connect(hub_t *h, dev_kind_t kind);
bool hub_disconnect(hub_t *h, uint8_t id);
bool hub_keyboard(hub_t *h, uint8_t id, uint8_t mods, const uint8_t *keys, size_t n,
                  uint32_t now_ms);
bool hub_consumer(hub_t *h, uint8_t id, uint16_t usage, uint32_t now_ms);
bool hub_mouse(hub_t *h, uint8_t id, uint8_t buttons, int16_t dx, int16_t dy, int8_t wheel,
               int8_t pan, uint32_t now_ms);

// One device report carrying any of keyboard, consumer and mouse state
// (report protocol, M6). Counted as one report in.
#define HUB_IN_KEYBOARD 0x01u
#define HUB_IN_CONSUMER 0x02u
#define HUB_IN_MOUSE 0x04u
typedef struct {
    uint8_t parts; // HUB_IN_*: what to apply; the rest stays as it was
    uint8_t mods;
    const uint8_t *keys;
    size_t n_keys;
    uint16_t consumer;
    uint8_t buttons;
    int16_t dx, dy;
    int8_t wheel, pan;
} hub_input_t;
bool hub_input(hub_t *h, uint8_t id, const hub_input_t *in, uint32_t now_ms);

// Host side.
void hub_usb_mount(hub_t *h);
void hub_usb_unmount(hub_t *h);
void hub_usb_suspend(hub_t *h, bool remote_wakeup_en);
void hub_usb_resume(hub_t *h);
void hub_usb_set_protocol(hub_t *h, uint8_t iface, uint8_t protocol);
void hub_usb_led_report(hub_t *h, uint8_t iface, uint8_t report_id, const uint8_t *buf,
                        size_t len);

// Output.
bool hub_boot_route(const hub_t *h);
bool hub_next_report(hub_t *h, uint8_t iface, hid_report_t *out);
void hub_report_sent(hub_t *h, const hid_report_t *rep);
uint8_t hub_get_report(const hub_t *h, uint8_t iface, uint8_t report_id, uint8_t *out);

// A device report that couldn't be parsed or isn't used (counted, never silent).
void hub_report_ignored(hub_t *h);

#endif
