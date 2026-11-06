// Magic Mouse 2 multitouch (SPEC M9): scrolling from finger drags on its
// surface, as Linux's hid-magicmouse does it (docs/investigations/M8-apple.md).
//
// Once switched to multitouch mode (Feature SET_REPORT 0xF1 = 02 01), the
// mouse's report 0x12 grows from 7 bytes to 13 + 8 x N: the same buttons and
// X/Y as before (so the descriptor still decodes pointer and clicks), then
// one 8-byte record per finger. This module reads the records and turns
// drags into wheel / AC Pan detents, and optionally a middle click from where
// a single firm finger is when the mouse clicks.
//
// Pure and fuzzed: the report comes from the radio.
#ifndef CORE_MAGIC_MOUSE_H
#define CORE_MAGIC_MOUSE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/hid_desc.h"

#define MM_REPORT_ID 0x12u          // mouse input report
#define MM_ENABLE_REPORT_ID 0xF1u   // feature report switching multitouch on
#define MM_ENABLE_LEN 2u            // its payload: k_mm_enable
#define MM_PLAIN_LEN 7u             // body without touch data (buttons, X, Y, padding)
#define MM_HEADER_LEN 13u           // body bytes before the first touch record
#define MM_TOUCH_LEN 8u
#define MM_TOUCHES_MAX 15u
#define MM_TOUCH_IDS 16u            // touch ids are 4 bits
#define MM_SPEED_MAX 63u            // setting magic_mouse_scroll: 0 off, 1..63
#define MM_SPEED_DEFAULT 48u          // chosen on hardware (Linux: 32)
#define MM_ACCEL 7                  // Linux's SCROLL_ACCEL_DEFAULT (acceleration off)
#define MM_MIDDLE_HALF_WIDTH 350    // |x| below this: middle click (Linux)
#define MM_FIRM_SIZE 8u             // touches smaller than this are ignored for clicks

extern const uint8_t k_mm_enable[MM_ENABLE_LEN];

typedef struct {
    bool down;
    int16_t x, y;                // y up is positive (as Linux)
    int16_t anchor_x, anchor_y;  // position the next detent is measured from
    uint8_t size;
} mm_touch_t;

typedef struct {
    bool active;     // the device is a Magic Mouse 2 (multitouch requested)
    bool mt_seen;    // a report in multitouch format arrived: the mode is really on
    uint8_t plain;   // plain-format reports since the enable was accepted (saturates)
    uint8_t buttons; // last buttons passed on (bit 2 = emulated middle)
    mm_touch_t t[MM_TOUCH_IDS];
} mm_t;

typedef struct {
    uint8_t buttons;
    int8_t wheel, pan;
} mm_out_t;

void mm_init(mm_t *m);

// A Magic Mouse 2, recognised by its descriptor: mouse X in report 0x12,
// Apple's vendor feature report 0x55 and battery report 0x90.
bool mm_detect(const hid_layout_t *l);

// One decoded touch record (exposed for tests).
typedef struct {
    uint8_t id, size, state;
    int16_t x, y;
} mm_record_t;
void mm_parse_record(const uint8_t rec[MM_TOUCH_LEN], mm_record_t *out);

// Body of report 0x12 (without its ID). `speed` 0 disables scrolling;
// `middle` enables the middle click. Returns false if `len` is not a valid
// report 0x12 length (7, or 13 + 8 x N with N <= 15); `out` is then untouched.
bool mm_report(mm_t *m, const uint8_t *body, size_t len, uint8_t speed, bool middle,
               mm_out_t *out);

// The mouse accepted the multitouch enable (call when it does): from now on,
// plain-format reports count as evidence that it didn't switch.
void mm_enable_accepted(mm_t *m);
// Accepted, yet only plain reports since (MM_PLAIN_LIMIT of them): the mouse
// ignored the enable (seen after some bridge restarts, M11); send it again.
#define MM_PLAIN_LIMIT 8u
bool mm_enable_ignored(const mm_t *m);

#endif
