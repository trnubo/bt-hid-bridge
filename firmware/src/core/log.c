#include "core/log.h"

#include <stdarg.h>
#include <stdio.h>

static log_sink_fn s_sink;
static log_clock_fn s_clock;
static log_level_t s_min_level = LOG_LEVEL_INFO;
static log_counters_t s_counters;

static const char k_level_chars[] = {'D', 'I', 'W', 'E'};

void log_init(log_sink_fn sink, log_clock_fn clock_ms) {
    s_sink = sink;
    s_clock = clock_ms;
    s_min_level = LOG_LEVEL_INFO;
    s_counters = (log_counters_t){0};
}

void log_set_level(log_level_t min_level) {
    s_min_level = min_level;
}

log_level_t log_get_level(void) {
    return s_min_level;
}

const log_counters_t *log_counters(void) {
    return &s_counters;
}

void log_write(log_level_t level, const char *fmt, ...) {
    if (level < s_min_level || level >= LOG_LEVEL_NONE) {
        return;
    }
    if (s_sink == NULL) {
        s_counters.dropped++;
        return;
    }

    // One extra byte so truncation is detectable.
    char line[LOG_LINE_MAX + 1u];
    uint32_t now = s_clock != NULL ? s_clock() : 0u;
    int head = snprintf(line, sizeof line, "%lu.%03lu %c ",
                        (unsigned long)(now / 1000u), (unsigned long)(now % 1000u),
                        k_level_chars[level]);
    if (head < 0) {
        s_counters.dropped++;
        return;
    }

    va_list ap;
    va_start(ap, fmt);
    int body = vsnprintf(line + head, sizeof line - (size_t)head, fmt, ap);
    va_end(ap);
    if (body < 0) {
        s_counters.dropped++;
        return;
    }

    size_t len = (size_t)head + (size_t)body;
    if (len > LOG_LINE_MAX) {
        len = LOG_LINE_MAX;
        line[len] = '\0';
        s_counters.truncated++;
    }
    s_counters.lines++;
    s_sink(level, line, len);
}
