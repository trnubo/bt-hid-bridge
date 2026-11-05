#include "core/loop_stats.h"

void loop_stats_reset(loop_stats_t *s, uint32_t now_ms) {
    s->window_start_ms = now_ms;
    s->loops = 0;
    s->max_us = 0;
}

void loop_stats_record(loop_stats_t *s, uint32_t loop_us) {
    if (s->loops != UINT32_MAX) s->loops++;
    if (loop_us > s->max_us) s->max_us = loop_us;
}

uint32_t loop_stats_window_ms(const loop_stats_t *s, uint32_t now_ms) {
    return now_ms - s->window_start_ms;
}
