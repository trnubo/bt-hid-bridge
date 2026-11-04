#include "core/log_stream.h"

#include "core/proto.h"
#include "core/proto_payload.h"

static bool s_enabled;

void log_stream_set_enabled(bool on) {
    s_enabled = on;
}

bool log_stream_enabled(void) {
    return s_enabled;
}

void log_stream_push(frame_queue_t *q, log_level_t level, const char *line, size_t len) {
    if (!s_enabled) return;
    uint8_t payload[PROTO_PAYLOAD_MAX];
    size_t off = 0;
    do {
        size_t chunk = len - off;
        if (chunk > PROTO_LOG_TEXT_MAX) chunk = PROTO_LOG_TEXT_MAX;
        bool more = off + chunk < len;
        size_t n = proto_log_encode((uint8_t)level, more, line + off, chunk, payload);
        // A drop is counted by the queue and shows as an event seq gap.
        (void)fq_push_event(q, PROTO_EVT_LOG, payload, n);
        off += chunk;
    } while (off < len);
}
