#pragma once
/*
 * The link's streaming self-test, the main board's side (romnet phase 2; the frames: adapter/src/link_test.h): bytes
 * sent to the adapter's sink and read from its source in frames, each with a sequence number and a CRC-32, over any
 * exchange function (adapter_link.c's, or a host test's). Flow control is one frame in flight: the next goes when the
 * last is answered. What goes wrong is put right here, and counted:
 *   - an answer lost (a timeout, a garbled answer): the same frame again (the sink, if it had taken it, says DUP)
 *   - a frame damaged on the way (the sink says CRC; a source answer fails its CRC or its pattern): again
 *   - a frame lost (the sink says GAP, and where it is): back to that frame, the resync
 * Up to LS_TRIES in a row for one frame, then the run fails. Pure: no SDK.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "link_status.h"
#include "link_test.h"

#define LS_TRIES 8

typedef link_status_t (*ls_xfer_t)(void *ctx, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got);

typedef struct {
    uint32_t frames;     // frames that went through (taken, or a good source answer)
    uint32_t bytes;      // payload bytes that went through
    uint32_t sent;       // exchanges made
    uint32_t lost;       // answers lost (timeout, a garbled frame)
    uint32_t crc;        // frames damaged (either way)
    uint32_t gaps;       // resyncs after frames lost
    uint32_t dups;       // frames the sink had taken already
} ls_stats_t;

// The frames, for the tests too. SINK: returns its length (LT_SINK_FRAME(n)), 0 if n > LT_SINK_MAX. SOURCE request:
// its length (8). ls_source_check: the answer's payload b[0..n) is a good frame seq of len bytes of the pattern.
size_t ls_frame_sink(uint8_t *out, uint32_t seq, const uint8_t *data, uint16_t n);
size_t ls_frame_source(uint8_t out[8], uint32_t seq, uint16_t n);
bool ls_source_check(const uint8_t *b, size_t n, uint32_t seq, uint16_t len);
// The pattern frame seq carries (lt_byte), into out[0..n).
void ls_pattern(uint8_t *out, uint32_t seq, uint16_t n);

// RESET, then `bytes` to the sink in frames of `frame` bytes (the last may be shorter); the sink's own count checked at
// the end (STATS). LINK_OK, or the first error that couldn't be put right (LINK_E_CRC for a mismatch at the end).
link_status_t ls_sink(ls_xfer_t x, void *ctx, uint32_t bytes, uint16_t frame, ls_stats_t *st);
// `bytes` from the source in frames of `frame` bytes (<= LT_SOURCE_MAX).
link_status_t ls_source(ls_xfer_t x, void *ctx, uint32_t bytes, uint16_t frame, ls_stats_t *st);
