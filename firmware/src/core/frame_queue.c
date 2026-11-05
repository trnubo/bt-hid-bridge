#include "core/frame_queue.h"

#include <string.h>

void fq_init(frame_queue_t *q) {
    memset(q, 0, sizeof *q);
}

// Drops queued frames (e.g. on USB unmount); counters and seq carry on.
void fq_clear(frame_queue_t *q) {
    q->head = 0;
    q->count = 0;
}

static bool push(frame_queue_t *q, const proto_frame_t *f, size_t reserve) {
    if (q->count + reserve >= FQ_SLOTS) {
        q->dropped++;
        return false;
    }
    size_t tail = (q->head + q->count) % FQ_SLOTS;
    proto_encode(f, q->frames[tail]);
    q->count++;
    return true;
}

bool fq_push_response(frame_queue_t *q, const proto_frame_t *f) {
    return push(q, f, 0);
}

bool fq_push_event(frame_queue_t *q, uint8_t event, const uint8_t *payload, size_t len) {
    proto_frame_t f = {
        .type = PROTO_TYPE_EVENT,
        .cmd = event,
        .seq = q->event_seq,
        .len = (uint8_t)(len <= PROTO_PAYLOAD_MAX ? len : PROTO_PAYLOAD_MAX),
    };
    memcpy(f.payload, payload, f.len);
    // The seq advances even for a dropped event, so the host sees the gap.
    q->event_seq++;
    size_t reserve = FQ_RESPONSE_RESERVE + (event == PROTO_EVT_LOG ? FQ_EVENT_RESERVE : 0u);
    return push(q, &f, reserve);
}

const uint8_t *fq_peek(const frame_queue_t *q) {
    return q->count == 0 ? NULL : q->frames[q->head];
}

void fq_pop(frame_queue_t *q) {
    if (q->count == 0) return;
    q->head = (uint8_t)((q->head + 1u) % FQ_SLOTS);
    q->count--;
}

size_t fq_count(const frame_queue_t *q) {
    return q->count;
}
