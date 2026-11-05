// Outgoing config-interface frames (responses and events), already encoded.
// Fixed-size ring; events never take the last FQ_RESPONSE_RESERVE slots, so a
// burst of log events can't block a command response, and LOG events leave
// FQ_EVENT_RESERVE more for the other events (a debug-log burst must not
// drop a PAIRING_PASSKEY).
#ifndef CORE_FRAME_QUEUE_H
#define CORE_FRAME_QUEUE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "core/proto.h"

#define FQ_SLOTS 64u // debug logs come in bursts (BTstack); 4 KB
#define FQ_RESPONSE_RESERVE 2u
#define FQ_EVENT_RESERVE 6u

typedef struct {
    uint8_t frames[FQ_SLOTS][PROTO_FRAME_SIZE];
    uint8_t head;      // next to send
    uint8_t count;
    uint8_t event_seq; // running seq stamped on events
    uint32_t dropped;  // frames that didn't fit (events and responses)
} frame_queue_t;

void fq_init(frame_queue_t *q);
void fq_clear(frame_queue_t *q);
bool fq_push_response(frame_queue_t *q, const proto_frame_t *f);
// Stamps type, seq and status; counts a drop when there's no room.
bool fq_push_event(frame_queue_t *q, uint8_t event, const uint8_t *payload, size_t len);
const uint8_t *fq_peek(const frame_queue_t *q); // NULL when empty
void fq_pop(frame_queue_t *q);
size_t fq_count(const frame_queue_t *q);

#endif
