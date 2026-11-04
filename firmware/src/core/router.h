// Which report goes out on which interface, and when (SPEC §5.2-5.4).
//
// Keyboard state goes out on exactly one route: interface 0 (boot report)
// when the host selected boot protocol or force_6kro is set, else interface
// 1 (NKRO). Reports are state-based: one is offered only when it differs from
// what the host last received, so a busy endpoint just coalesces changes.
// The inactive route's desired state is "all released", which also releases
// keys held across a route switch. Consumer and mouse always use interface 1.
#ifndef CORE_ROUTER_H
#define CORE_ROUTER_H

#include <stdbool.h>
#include <stdint.h>

#include "core/hid_reports.h"
#include "core/kb_merge.h"

typedef enum {
    CH_BOOT_KBD,
    CH_NKRO,
    CH_CONSUMER,
    CH_MOUSE,
    CH_COUNT
} report_ch_t;

#define HID_REPORT_BODY_MAX (HID_NKRO_SIZE - 1u)

typedef struct {
    uint8_t iface;
    uint8_t report_id; // 0 for interface 0
    uint8_t channel;   // report_ch_t
    uint8_t len;       // body length, excluding the report ID
    uint8_t data[HID_REPORT_BODY_MAX];
    int32_t dx, dy, wheel, pan; // motion carried by a mouse report
} hid_report_t;

typedef struct {
    uint8_t sent_boot[HID_BOOT_KBD_SIZE];
    uint8_t sent_nkro[HID_REPORT_BODY_MAX];
    uint16_t sent_consumer;
    uint8_t sent_buttons;
    bool force[CH_COUNT]; // re-send even if unchanged
    int32_t dx, dy, wheel, pan; // motion not yet sent
} router_t;

void router_init(router_t *r);
// Bus reset / (re-)enumeration: the host now considers everything released.
void router_host_reset(router_t *r);
// Resume: re-send the current state on the active keyboard route, consumer
// and mouse. The inactive keyboard interface stays silent.
void router_resend(router_t *r, bool boot_route);
void router_add_motion(router_t *r, int32_t dx, int32_t dy, int32_t wheel, int32_t pan);
void router_drop_motion(router_t *r);

// Next report due on `iface`, if any. Interface 1 priority: NKRO, consumer,
// mouse.
bool router_next(const router_t *r, const merged_t *m, bool boot_route, uint8_t iface,
                 hid_report_t *out);
// The report was accepted by the USB stack: record it as sent.
void router_sent(router_t *r, const hid_report_t *rep);

// Current input report for GET_REPORT (body only). Returns length, 0 if none.
uint8_t router_current(const merged_t *m, bool boot_route, uint8_t iface, uint8_t report_id,
                       uint8_t *out);

#endif
