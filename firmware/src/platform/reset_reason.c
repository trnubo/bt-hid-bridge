#include "platform/reset_reason.h"

#include "hardware/structs/powman.h"
#include "hardware/watchdog.h"

#define WATCHDOG_RESET_BITS                                                     \
    (POWMAN_CHIP_RESET_HAD_WATCHDOG_RESET_RSM_BITS |                            \
     POWMAN_CHIP_RESET_HAD_WATCHDOG_RESET_SWCORE_BITS |                         \
     POWMAN_CHIP_RESET_HAD_WATCHDOG_RESET_POWMAN_BITS |                         \
     POWMAN_CHIP_RESET_HAD_WATCHDOG_RESET_POWMAN_ASYNC_BITS)

static reset_reason_t s_reason;
static uint32_t s_raw;

static reset_reason_t classify(uint32_t raw, bool watchdog_timeout) {
    if (watchdog_timeout) return RESET_REASON_WATCHDOG_TIMEOUT;
    if (raw & POWMAN_CHIP_RESET_HAD_POR_BITS) return RESET_REASON_POWER_ON;
    if (raw & POWMAN_CHIP_RESET_HAD_BOR_BITS) return RESET_REASON_BROWN_OUT;
    if (raw & POWMAN_CHIP_RESET_HAD_RUN_LOW_BITS) return RESET_REASON_RUN_PIN;
    if (raw & (POWMAN_CHIP_RESET_HAD_DP_RESET_REQ_BITS |
               POWMAN_CHIP_RESET_HAD_HZD_SYS_RESET_REQ_BITS)) {
        return RESET_REASON_DEBUGGER;
    }
    if (raw & POWMAN_CHIP_RESET_HAD_GLITCH_DETECT_BITS) return RESET_REASON_GLITCH;
    if (raw & POWMAN_CHIP_RESET_HAD_RESCUE_BITS) return RESET_REASON_RESCUE;
    if (raw & WATCHDOG_RESET_BITS) return RESET_REASON_SOFTWARE;
    return RESET_REASON_UNKNOWN;
}

void reset_reason_capture(void) {
    s_raw = powman_hw->chip_reset;
    s_reason = classify(s_raw, watchdog_enable_caused_reboot());
}

reset_reason_t reset_reason_get(void) {
    return s_reason;
}

uint32_t reset_reason_raw(void) {
    return s_raw;
}

const char *reset_reason_name(reset_reason_t reason) {
    static const char *const names[] = {
        [RESET_REASON_UNKNOWN] = "unknown",
        [RESET_REASON_POWER_ON] = "power-on",
        [RESET_REASON_BROWN_OUT] = "brown-out",
        [RESET_REASON_RUN_PIN] = "run-pin",
        [RESET_REASON_DEBUGGER] = "debugger",
        [RESET_REASON_WATCHDOG_TIMEOUT] = "watchdog-timeout",
        [RESET_REASON_SOFTWARE] = "software",
        [RESET_REASON_GLITCH] = "glitch",
        [RESET_REASON_RESCUE] = "rescue",
    };
    if ((unsigned)reason >= sizeof names / sizeof names[0]) return "invalid";
    return names[reason];
}
