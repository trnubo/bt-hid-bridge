// Main loop timing for GET_STATS (M4 benchmark): how long one pass of the
// cooperative loop takes bounds the latency every device sees.
#ifndef CORE_LOOP_STATS_H
#define CORE_LOOP_STATS_H

#include <stdint.h>

// From M5 the loop sleeps between passes until there is work, so a pass is
// "busy time"; busy percent is the share of the window spent working.
typedef struct {
    uint32_t window_start_ms;
    uint32_t loops;
    uint32_t max_us;
    uint64_t busy_us;
} loop_stats_t;

void loop_stats_reset(loop_stats_t *s, uint32_t now_ms);
// One pass's busy time (excluding the sleep).
void loop_stats_record(loop_stats_t *s, uint32_t loop_us);
uint32_t loop_stats_window_ms(const loop_stats_t *s, uint32_t now_ms);
uint8_t loop_stats_busy_pct(const loop_stats_t *s, uint32_t now_ms); // 0..100

#endif
