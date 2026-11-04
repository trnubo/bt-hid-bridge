// Why the chip last reset. Call reset_reason_capture() once at boot, before
// watchdog_enable(), which overwrites the scratch value it relies on.
#ifndef PLATFORM_RESET_REASON_H
#define PLATFORM_RESET_REASON_H

#include <stdint.h>

typedef enum {
    RESET_REASON_UNKNOWN = 0,
    RESET_REASON_POWER_ON,
    RESET_REASON_BROWN_OUT,
    RESET_REASON_RUN_PIN,
    RESET_REASON_DEBUGGER,
    RESET_REASON_WATCHDOG_TIMEOUT,
    RESET_REASON_SOFTWARE,      // watchdog_reboot(): REBOOT command, picotool, bootrom
    RESET_REASON_GLITCH,
    RESET_REASON_RESCUE,
} reset_reason_t;

void reset_reason_capture(void);
reset_reason_t reset_reason_get(void);
uint32_t reset_reason_raw(void);          // POWMAN CHIP_RESET as read at boot
uint32_t reset_reason_watchdog_raw(void); // WATCHDOG REASON as read at boot
const char *reset_reason_name(reset_reason_t reason);

#endif
