#ifndef FLUX_CAPTURE_H
#define FLUX_CAPTURE_H
// The device half of write capture: the PIO state machine and the DMA that
// carry WDATA off the bus. Everything that is a DECISION rather than a
// register write lives in flux_bits.c/mfm.c, which are pure and host-tested;
// this file is only how the flux gets there.
//
// Device-only by construction (pio, dma), so test/run.sh excludes it -- see
// the exclusion list there, which says why for each name.
#include <stdint.h>
#include <stdbool.h>
#include "hardware/pio.h"
#include "flux_bits.h"

/** Claim a DMA channel and point it at `sm`'s RX FIFO. Call once, after
 *  flux_in_program_init and before anything arms a capture. */
void flux_capture_init(PIO pio, uint sm);

/**
 * Begin or end a capture, called from the WGATE edge ISR.
 *
 * Arming starts the state machine afresh; disarming stops
 * it and leaves whatever was captured for flux_capture_poll() to finish. Both
 * are cheap enough for an ISR: no decoding happens here.
 */
/* `track` and `token` (the disk) travel with the write to its take. An arm never touches an earlier write that has
 * ended and not been taken, or is being decoded: it waits its turn in the ring (cap_queue.h). */
void flux_capture_arm(int track, int32_t token);
void flux_capture_disarm(void);

/**
 * Abandon a capture that has run too long to be a write.
 *
 * One track write is a single revolution -- 200 ms DD, 400 ms HD. A WGATE that stays
 * asserted far past that is not a write: it is a floating input, which is
 * exactly what the bus looks like when the Amiga is switched off and stops
 * driving it. Seen on real hardware 2026-09-13, where a power event asserted
 * WGATE eight times in one microsecond alongside every other line and never
 * deasserted, leaving the capture armed indefinitely and filling its ring with
 * noise. Called from the service loop; returns true if it aborted one.
 */
bool flux_capture_timeout(uint32_t now_ms);

/* How long a capture may run before flux_capture_timeout() abandons it:
 * FLUX_CAPTURE_MAX_MS, in flux_bits.h (host-visible). */

/**
 * Drain whatever the DMA has landed since the last call and turn it into
 * bits. Call from core0's service loop.
 *
 * BOUNDED, for the reason everything else in that loop is: the ring holds
 * ~16 ms of flux, and converting the whole of it at once would cost more of
 * the loop than a track change does. Returns the number of intervals consumed.
 */
uint32_t flux_capture_poll(void);

typedef struct {
    bool     complete;        /* a capture ended and has not been read yet */
    uint32_t intervals;
    uint32_t out_of_range;
    bool     overflowed;
    const uint8_t *mfm;
    uint32_t mfm_bytes;
    // Diagnostics, added 2026-09-15 after the first real writes: one decoded
    // 10 of 11 sectors and the next two decoded none.
    uint32_t max_backlog;     /* most unread ring words seen at once */
    uint32_t max_poll_gap_ms; /* longest gap between polls while armed */
    uint32_t cells[3];        /* intervals classified as 2, 3, 4 cells */
    uint32_t ns_min, ns_max;
    uint32_t glitches;        /* intervals below FLUX_GLITCH_NS (flux_bits.h): a
                                * glitched line, not data -- see the bench note
                                * at 3ao step 3 in HANDOFF.md */
    /* The FIRST word of a capture, and where the shortest real interval sat
     * (HANDOFF 3av). Word 0 is not a flux interval -- arming only restarts
     * flux_in, so it counts from the arm to the first edge -- and measured
     * 2026-10-04 it was the only sub-3000 ns value. It is reported here as
     * lead_ns and excluded from cells, ns_min/ns_max and glitches. */
    uint32_t lead_ns;         /* the capture's first word, as ns */
    uint32_t min_at;          /* 0-based index of ns_min among the capture's words */
    int      track;           /* under the head when WGATE asserted */
    int32_t  token;           /* the disk mounted then (psram_active_token) */
    bool     overrun;         /* the ring lapped it before the loop read it; `overflowed` is set too */
} flux_capture_result_t;

/** True, once, after a capture ends: the bitstream is ready to decode.
 *  Oldest first. out->mfm is the caller's until flux_capture_done(). */
bool flux_capture_take(flux_capture_result_t *out);
/** The caller of flux_capture_take() is done with out->mfm: call it once the decode is over, on
 *  every path. Until then no other capture is read into the buffer. Harmless when nothing was taken. */
void flux_capture_done(void);

typedef struct {
    uint32_t waited;          /* writes that began behind one not yet decoded: each was a lost track before 2026-12-20 */
    uint32_t refused;         /* writes lost: every queue slot was taken */
    int      refused_track;   /* the newest of those */
} flux_capture_counts_t;
flux_capture_counts_t flux_capture_counts(void);

#if WF_WRITE_DIAG
/* An interval outside 3000-9000 ns in the last taken write: its word number and ns[4] it, ns[0..3] the four before,
 * ns[5..8] the four after (0 where the capture had none). Valid until the next write is read. */
#define FLUX_ODD_MAX 16u
typedef struct { uint32_t at; uint32_t ns[9]; } flux_odd_t;
unsigned flux_capture_odd(const flux_odd_t **out, uint32_t *more);
#endif

#if WF_PNET_LOOP
/*
 * PaulaNET loopback TEST builds (plan 2026-10-09-paulanet-phase0-loopback): the same PIO, DMA,
 * ring and buffer, but the intervals go to pnet_rx.c (raw 2 us cells, any count) instead of
 * flux_bits.c (MFM, 2-4 cells). A raw capture is taken with flux_capture_take_raw() only;
 * flux_capture_take() never returns one, so DF0's write-back cannot see a network batch.
 */
void flux_capture_arm_raw(void);

typedef struct {
    const uint8_t *bytes;     /* from the first bit after the 00 01 00 01 sync */
    uint32_t nbytes;
    uint32_t words;           /* PIO words, the lead included */
    uint32_t lead_ns;         /* word 0: arm to first edge (X is reset on a raw arm) */
    uint32_t sync_ns;         /* the interval that ended the sync hunt: taken or refused */
    int32_t  pw_ns;
    uint32_t hunt_n;          /* intervals hunted through before it (pnet_rx.h) */
    bool     implied;         /* armed between the sync's pulses: the sync was implied (pnet_rx.h) */
    bool     sync_ok;
    bool     overflowed;
    uint32_t out_of_range;
    uint32_t max_backlog;     /* most unread ring words seen at once */
    uint64_t ended_us;        /* time_us_64() when WGATE released */
    bool     prearmed;        /* armed ahead of the write (the pre-arm): lead_ns is idle time */
} flux_capture_raw_t;

/** True, once, after a RAW capture ends. */
bool flux_capture_take_raw(flux_capture_raw_t *out);
/** Nothing armed, nothing finished waiting to be taken, and no taken DF0 capture still being
 *  decoded (flux_capture_done): an arm now destroys no capture. */
bool flux_capture_idle(void);

/*
 * The PRE-ARM (pnet_loop.h, 2026-10-10): a raw capture armed ahead of a DF1 batch, from core0's
 * loop, so the write's first pulse is not lost to the WGATE ISR's latency. While one stands the
 * capture is armed, the poll leaves the ring alone, and the timeout does not run.
 *   prearm_raw    loop, interrupts off: arm one if flux_capture_idle(); true if it did.
 *   prearm_claim  WGATE ISR, a DF1 cylinder-77 assert: the standing pre-arm becomes this write's
 *                 capture (its timeout starts now); false if none stands.
 *   prearm_cancel any arm, any other WGATE assert, the loop: abandon it, as the timeout does
 *                 (never taken); false if none stood.
 *   prearm_edges  loop: the standing pre-arm has captured something.
 */
bool flux_capture_prearm_raw(void);
bool flux_capture_prearm_claim(void);
bool flux_capture_prearm_cancel(void);
bool flux_capture_prearmed(void);
bool flux_capture_prearm_edges(void);
#endif

#endif
