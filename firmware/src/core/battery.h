// Device battery levels (SPEC M8). Only what a device reports: HID battery
// fields (Classic and BLE report maps) or the BLE Battery Service. Never
// estimated; a level always comes with when it was reported.
#ifndef CORE_BATTERY_H
#define CORE_BATTERY_H

#include <stdbool.h>
#include <stdint.h>

#include "core/bonds.h"

#define BATTERY_UNKNOWN 0xFFu
#define BATTERY_AGE_UNKNOWN 0xFFFFu

typedef struct {
    uint8_t level;   // percent 0..100, BATTERY_UNKNOWN if never reported
    bool charging;
    uint32_t at_ms;  // when last reported
} battery_t;

void battery_init(battery_t *b);

// Records a report. `level` is a percent (clamped to 100). Returns true if
// the level or charging state changed (or it is the first report).
bool battery_update(battery_t *b, uint8_t level, bool charging, uint32_t now_ms);

// Seconds since the last report, saturating; BATTERY_AGE_UNKNOWN if never.
uint16_t battery_age_s(const battery_t *b, uint32_t now_ms);

// HID battery value -> percent. State-of-charge usages are percent already;
// others (Battery Strength) scale across the logical range.
uint8_t battery_percent(int32_t value, int32_t lmin, int32_t lmax, bool is_percent);

// Last known levels of devices that disconnected, by address (RAM only).
typedef struct {
    struct {
        bool used;
        uint8_t addr[6];
        battery_t battery;
    } e[BONDS_MAX];
    uint8_t next;
} battery_table_t;

void battery_table_init(battery_table_t *t);
void battery_table_store(battery_table_t *t, const uint8_t addr[6], const battery_t *b);
const battery_t *battery_table_get(const battery_table_t *t, const uint8_t addr[6]);
void battery_table_forget(battery_table_t *t, const uint8_t addr[6]);

#endif
