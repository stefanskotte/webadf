#include "cap_queue.h"
#include <string.h>

void cq_init(cap_queue_t *q) { memset(q, 0, sizeof *q); }

bool cq_empty(const cap_queue_t *q) { return q->head == q->tail; }

// Only the newest can be open.
static cq_span_t *newest(cap_queue_t *q) { return &q->s[(uint8_t)(q->head - 1u) % CQ_SLOTS]; }

bool cq_is_open(const cap_queue_t *q) {
    return q->head != q->tail && q->s[(uint8_t)(q->head - 1u) % CQ_SLOTS].open;
}

bool cq_front_ended(const cap_queue_t *q) { return !cq_empty(q) && !q->s[q->tail % CQ_SLOTS].open; }

bool cq_begin(cap_queue_t *q, uint32_t w, int track, int32_t token, uint32_t now_ms, bool busy) {
    if (cq_is_open(q)) return false;
    if ((uint8_t)(q->head - q->tail) >= CQ_SLOTS) { q->refused++; q->refused_track = (int16_t)track; return false; }
    if (busy || !cq_empty(q)) q->waited++;
    q->s[q->head % CQ_SLOTS] = (cq_span_t){
        .start = w, .end = w, .begin_ms = now_ms, .track = (int16_t)track, .token = token, .open = true,
    };
    q->head++;
    return true;
}

bool cq_end(cap_queue_t *q, uint32_t w) {
    if (!cq_is_open(q)) return false;
    newest(q)->end = w;
    newest(q)->open = false;
    return true;
}

bool cq_timeout(cap_queue_t *q, uint32_t now_ms, uint32_t max_ms) {
    if (!cq_is_open(q) || (uint32_t)(now_ms - newest(q)->begin_ms) <= max_ms) return false;
    q->head--;
    if (cq_empty(q)) q->started = false;     // it was the one being read
    return true;
}

uint32_t cq_ready(cap_queue_t *q, uint32_t w, uint32_t ring_words, uint32_t max, uint32_t *first, bool *fresh) {
    *fresh = false;
    if (cq_empty(q)) return 0;
    cq_span_t *s = &q->s[q->tail % CQ_SLOTS];
    if (!q->started) { q->started = true; q->read = s->start; *fresh = true; }
    const uint32_t limit = s->open ? w : s->end;
    if (limit != q->read && w - q->read > ring_words) s->overrun = true;
    if (s->overrun) { q->read = limit; return 0; }
    uint32_t n = limit - q->read;
    if (n > max) n = max;
    *first = q->read;
    return n;
}

void cq_consumed(cap_queue_t *q, uint32_t w, uint32_t ring_words, uint32_t first, uint32_t n) {
    // The oldest span is still the one cq_ready answered for: only the loop pops or times out.
    if (w - first > ring_words) q->s[q->tail % CQ_SLOTS].overrun = true;
    q->read = first + n;
}

bool cq_pop(cap_queue_t *q, cq_span_t *out) {
    if (cq_empty(q) || !q->started) return false;
    const cq_span_t *s = &q->s[q->tail % CQ_SLOTS];
    if (s->open || q->read != s->end) return false;
    *out = *s;
    q->tail++;
    q->started = false;
    return true;
}
