// Log lines as LOG events on the config interface (LOG_SUBSCRIBE).
#ifndef CORE_LOG_STREAM_H
#define CORE_LOG_STREAM_H

#include <stdbool.h>
#include <stddef.h>

#include "core/frame_queue.h"
#include "core/log.h"

void log_stream_set_enabled(bool on);
bool log_stream_enabled(void);

// Splits `line` into LOG events (PROTO_LOG_FLAG_MORE on all but the last)
// and queues them. No-op when not subscribed. Must not log (re-entrancy).
void log_stream_push(frame_queue_t *q, log_level_t level, const char *line, size_t len);

#endif
