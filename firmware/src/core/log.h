// Leveled logging. Portable: no SDK includes. Output goes to a sink supplied
// by the app (UART now, the config-interface log stream from M1).
#ifndef CORE_LOG_H
#define CORE_LOG_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
    LOG_LEVEL_DEBUG = 0,
    LOG_LEVEL_INFO = 1,
    LOG_LEVEL_WARN = 2,
    LOG_LEVEL_ERROR = 3,
    LOG_LEVEL_NONE = 4,
} log_level_t;

// Longest line handed to the sink, excluding the terminating NUL.
#define LOG_LINE_MAX 120u

// Levels below this are compiled out (Release sets it to LOG_LEVEL_INFO).
#ifndef BRIDGE_LOG_COMPILE_MIN
#define BRIDGE_LOG_COMPILE_MIN 0
#endif

typedef void (*log_sink_fn)(log_level_t level, const char *line, size_t len);
typedef uint32_t (*log_clock_fn)(void);

typedef struct {
    uint32_t lines;     // lines delivered to the sink
    uint32_t truncated; // lines cut to LOG_LINE_MAX
    uint32_t dropped;   // lines lost (no sink)
} log_counters_t;

void log_init(log_sink_fn sink, log_clock_fn clock_ms);
void log_set_level(log_level_t min_level);
log_level_t log_get_level(void);
const log_counters_t *log_counters(void);

void log_write(log_level_t level, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));

#if BRIDGE_LOG_COMPILE_MIN <= 0
#define LOG_DEBUG(...) log_write(LOG_LEVEL_DEBUG, __VA_ARGS__)
#else
// Compiled out, but arguments still count as used and are format-checked.
#define LOG_DEBUG(...)                                                         \
    do {                                                                       \
        if (0) log_write(LOG_LEVEL_DEBUG, __VA_ARGS__);                        \
    } while (0)
#endif
#define LOG_INFO(...) log_write(LOG_LEVEL_INFO, __VA_ARGS__)
#define LOG_WARN(...) log_write(LOG_LEVEL_WARN, __VA_ARGS__)
#define LOG_ERROR(...) log_write(LOG_LEVEL_ERROR, __VA_ARGS__)

#endif
