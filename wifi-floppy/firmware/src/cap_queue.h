#ifndef CAP_QUEUE_H
#define CAP_QUEUE_H
// The Amiga's DF0 writes as spans of the capture ring (flux_capture.c), oldest first.
//
// WHY. Until 2026-12-20 a WGATE assert re-initialised the one capture buffer whatever it held. A track that had
// finished but had not been taken by the service loop, or was still being decoded, was wiped with nothing logged
// (found after an A1200 lost track writes). Now an assert only records where in the ring its write starts; the
// loop turns one span at a time into bits, and the next waits in the ring meanwhile. No second buffer: SRAM has
// no room for one, and the ring's 4096 words (~16 ms and more) outlast a decode (~3-7 ms).
//
// Words are counted, not indexed: `w` is how many the DMA has ever written, so a span the ring has since lapped is
// DETECTED (`overrun`) and refused, never decoded as if whole.
//
// Pure C, host-tested (test_cap_queue.c). cq_begin/cq_end run in the WGATE ISR
// and everything else in core0's loop, with interrupts off for the call.
#include <stdint.h>
#include <stdbool.h>

#define CQ_SLOTS 4u      // the ring holds ~16 ms: more writes than this cannot be waiting in it whole

typedef struct {
    uint32_t start, end;      // ring words [start, end); end is meaningless while open
    uint32_t begin_ms;
    int32_t  token;           // the disk mounted then
    int16_t  track;           // under the head when WGATE asserted
    bool     open;            // WGATE still asserted
    bool     overrun;         // the ring lapped it before it was read
} cq_span_t;

typedef struct {
    cq_span_t s[CQ_SLOTS];
    uint32_t  read;           // the next word of the oldest span, once started
    uint32_t  waited;         // writes that began behind an uncollected one: each was a lost track before
    uint32_t  refused;        // writes refused because every slot was taken, and the newest one's track
    int16_t   refused_track;
    uint8_t   head, tail;     // counts mod 256: s[tail % CQ_SLOTS] is the oldest
    bool      started;
} cap_queue_t;

void cq_init(cap_queue_t *q);
bool cq_empty(const cap_queue_t *q);
bool cq_is_open(const cap_queue_t *q);
/** The oldest write has ended: it can be read to its end and popped. */
bool cq_front_ended(const cap_queue_t *q);

/** WGATE asserted. `busy`: a taken write is still being decoded. False if a write is already open (a glitch inside
 *  it: the span stays as it began) or every slot is taken (`refused`). */
bool cq_begin(cap_queue_t *q, uint32_t w, int track, int32_t token, uint32_t now_ms, bool busy);
/** WGATE released. False if none was open. */
bool cq_end(cap_queue_t *q, uint32_t w);
/** Drop the open span if it has stood longer than max_ms: not a write. Finished ones before it stay. */
bool cq_timeout(cap_queue_t *q, uint32_t now_ms, uint32_t max_ms);

/** Up to `max` words of the oldest span that are ready, from *first on. *fresh: they are its first, so the
 *  accumulator starts over. A span already lapped is marked and skipped to what there is to skip (0 words). */
uint32_t cq_ready(cap_queue_t *q, uint32_t w, uint32_t ring_words, uint32_t max, uint32_t *first, bool *fresh);
/** The `n` words from `first` have been read; `w` is the count now. Marks an overrun that happened meanwhile. */
void cq_consumed(cap_queue_t *q, uint32_t w, uint32_t ring_words, uint32_t first, uint32_t n);
/** The oldest span, once it is closed and wholly read. */
bool cq_pop(cap_queue_t *q, cq_span_t *out);

#endif
