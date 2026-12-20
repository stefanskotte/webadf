#include "harness.h"
#include "../src/cap_queue.h"
#include "../src/flux_bits.h"
#include "../src/mfm.h"
#include "../src/write_back.h"
#include <stdio.h>
#include <string.h>

/*
 * The write queue over the capture ring, with the service loop played by a small model of flux_capture.c:
 * words land in a 4096-word ring, the loop reads at most 512 a pass, and a decode stops it for a while.
 */
#define RING 4096u
#define TRACK_MFM_BYTES 12668

static uint32_t ring[RING];
static uint32_t w;                       // words the DMA has written
static cap_queue_t q;
static flux_bits_t fb;
static uint8_t buf[FLUX_CAPTURE_BUF_BYTES];

static void reset(void) { cq_init(&q); w = 0; memset(ring, 0, sizeof ring); }
static void push(uint32_t ns) { ring[w % RING] = ns; w++; }

static void loop_pass(void) {            // flux_capture_poll
    uint32_t first = 0; bool fresh;
    const uint32_t n = cq_ready(&q, w, RING, 512u, &first, &fresh);
    if (fresh) flux_bits_init(&fb, buf, sizeof buf);
    for (uint32_t i = 0; i < n; i++) flux_bits_feed(&fb, ring[(first + i) % RING]);
    if (n) cq_consumed(&q, w, RING, first, n);
}

static uint32_t gaps[2][60000]; static size_t ngaps[2];
static bool load(int t) {
    char path[128]; static uint8_t mfm[TRACK_MFM_BYTES];
    snprintf(path, sizeof path, "../../../src/lib/adfmfm/fixtures/prng-t%03d.mfm", t);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    const bool ok = fread(mfm, 1, sizeof mfm, f) == sizeof mfm;
    fclose(f);
    size_t prev = 0, n = 0; bool any = false;
    for (size_t i = 0; i < sizeof mfm * 8; i++) {
        if (!((mfm[i >> 3] >> (7 - (i & 7))) & 1u)) continue;
        if (any) gaps[t][n++] = (uint32_t)(i - prev) * 2000u;
        prev = i; any = true;
    }
    ngaps[t] = n;
    return ok;
}

static uint32_t decode(uint8_t *track_no) {
    static uint8_t out[MFM_TRACK_DATA_BYTES]; mfm_decode_result_t d;
    mfm_decode_track(buf, flux_bits_bytes(&fb), out, &d);
    *track_no = d.track_no;
    return d.found;
}

// The bug: WGATE asserts for the next write while the finished one waits. Both must come out whole, each under its
// own track and disk -- also with the first still being decoded while `stall` words of the second land.
static void both_writes_survive(uint32_t stall) {
    reset();
    CHECK(load(0) && load(1), "fixtures");
    CHECK(cq_begin(&q, w, 0, 7, 100, false), "the first write");
    for (size_t i = 0; i < ngaps[0]; i++) { push(gaps[0][i]); if (i % 64 == 0) loop_pass(); }
    CHECK(cq_end(&q, w), "ends");
    CHECK(cq_begin(&q, w, 1, 9, 101, false), "the second begins before the first is taken");
    CHECK_EQ_INT(q.waited, 1);
    size_t i = 0;
    for (; i < stall; i++) push(gaps[1][i]);           // the loop is busy
    cq_span_t s; uint8_t trk;
    while (!cq_pop(&q, &s)) loop_pass();
    CHECK(!s.overrun, "the first is whole");
    CHECK_EQ_INT(s.track, 0); CHECK_EQ_INT(s.token, 7);
    CHECK_EQ_INT(fb.intervals, (int)ngaps[0]);
    CHECK_EQ_INT(decode(&trk), 0x7ff); CHECK_EQ_INT(trk, 0);
    for (; i < ngaps[1]; i++) { push(gaps[1][i]); if (i % 64 == 0) loop_pass(); }
    CHECK(cq_end(&q, w), "the second ends");
    while (!cq_pop(&q, &s)) loop_pass();
    CHECK(!s.overrun, "the second is whole");
    CHECK_EQ_INT(s.track, 1); CHECK_EQ_INT(s.token, 9);
    CHECK_EQ_INT(decode(&trk), 0x7ff); CHECK_EQ_INT(trk, 1);
    CHECK(cq_empty(&q), "nothing left");
}
static void a_write_behind_an_untaken_one_wipes_nothing(void) { both_writes_survive(0); }
static void nor_while_the_first_is_being_decoded(void) { both_writes_survive(3000); }

static void a_bounce_after_a_write_leaves_the_write_alone(void) {
    reset();
    CHECK(load(0), "fixture");
    cq_begin(&q, w, 0, 1, 0, false);
    for (size_t i = 0; i < ngaps[0]; i++) { push(gaps[0][i]); if (i % 64 == 0) loop_pass(); }
    cq_end(&q, w);
    for (int b = 0; b < 3; b++) { cq_begin(&q, w, 0, 1, 1, false); push(4000); cq_end(&q, w); }
    cq_span_t s; uint8_t trk;
    while (!cq_pop(&q, &s)) loop_pass();
    CHECK_EQ_INT(decode(&trk), 0x7ff);
    for (int b = 0; b < 3; b++) {
        while (!cq_pop(&q, &s)) loop_pass();
        CHECK_EQ_INT(fb.intervals, 1);
    }
    CHECK(cq_empty(&q), "each bounce is its own short capture");
}

static void a_lapped_write_is_refused_not_half_decoded(void) {
    reset();
    cq_begin(&q, w, 5, 1, 0, false);
    for (uint32_t i = 0; i < RING + 1u; i++) push(4000);
    cq_end(&q, w);
    cq_span_t s;
    for (int i = 0; i < 3; i++) loop_pass();
    CHECK(cq_pop(&q, &s), "it still comes out");
    CHECK(s.overrun, "and says the ring lapped it");
    // Exactly a ring's worth is whole.
    cq_begin(&q, w, 5, 1, 0, false);
    for (uint32_t i = 0; i < RING; i++) push(4000);
    cq_end(&q, w);
    while (!cq_pop(&q, &s)) loop_pass();
    CHECK(!s.overrun, "a full ring is not an overrun");
    CHECK_EQ_INT(fb.intervals, (int)RING);
    // Lapped between the two calls: the words just read are not trusted.
    uint32_t first; bool fresh;
    cq_begin(&q, w, 5, 1, 0, false);
    for (int i = 0; i < 100; i++) push(4000);
    const uint32_t n = cq_ready(&q, w, RING, 512u, &first, &fresh);
    CHECK_EQ_INT(n, 100);
    w += RING;
    cq_consumed(&q, w, RING, first, n);
    cq_end(&q, w);
    while (!cq_pop(&q, &s)) loop_pass();
    CHECK(s.overrun, "lapped while being read");
}

static void an_old_finished_write_is_not_lapped_by_idle_words(void) {
    // Read to its end, then much later words: nothing unread was lost.
    reset();
    cq_begin(&q, w, 5, 1, 0, false); push(4000); cq_end(&q, w);
    loop_pass();
    cq_begin(&q, w, 6, 1, 0, false);
    for (uint32_t i = 0; i < RING + 5u; i++) push(4000);
    loop_pass();
    cq_span_t s;
    CHECK(cq_pop(&q, &s) && !s.overrun, "the read one is whole");
}

static void a_glitch_inside_a_write_keeps_its_track(void) {
    reset();
    CHECK(cq_begin(&q, 10, 133, 1, 0, false), "open");
    CHECK(!cq_begin(&q, 20, 134, 2, 0, false), "asserted again without a release");
    CHECK_EQ_INT(q.s[0].track, 133); CHECK_EQ_INT(q.s[0].start, 10);
    CHECK_EQ_INT(q.refused, 0); CHECK_EQ_INT(q.waited, 0);
    CHECK(cq_end(&q, 30), "closed"); CHECK(!cq_end(&q, 31), "once");
}

static void full_is_counted(void) {
    reset();
    for (unsigned i = 0; i < CQ_SLOTS; i++) { CHECK(cq_begin(&q, i, (int)i, 1, 0, false), "slot"); cq_end(&q, i + 1); }
    CHECK(!cq_begin(&q, 99, 99, 1, 0, false), "full");
    CHECK_EQ_INT(q.refused, 1);
    CHECK(!cq_end(&q, 100), "its release closes nobody else's");
    CHECK_EQ_INT(q.waited, (int)CQ_SLOTS - 1);
}

static void a_timeout_drops_only_the_open_one(void) {
    reset();
    cq_begin(&q, w, 1, 1, 0, false); push(4000); cq_end(&q, w);
    cq_begin(&q, w, 2, 1, 1000, false);
    CHECK(!cq_timeout(&q, 1800, 800), "not yet");
    CHECK(cq_timeout(&q, 1801, 800), "too long to be a write");
    CHECK(!cq_is_open(&q), "gone");
    loop_pass();
    cq_span_t s;
    CHECK(cq_pop(&q, &s), "the finished one before it stays"); CHECK_EQ_INT(s.track, 1);
    // The one being read times out; the next starts afresh.
    cq_begin(&q, w, 3, 1, 0, false); push(4000); loop_pass();
    CHECK(cq_timeout(&q, 900, 800), "timed out");
    cq_begin(&q, w, 4, 1, 900, false); push(4000); push(4000); cq_end(&q, w); loop_pass();
    CHECK(cq_pop(&q, &s), "next"); CHECK_EQ_INT(s.track, 4); CHECK_EQ_INT(fb.intervals, 2);
}

static void the_counts_wrap(void) {
    cq_init(&q); w = 0xfffffff0u; q.head = q.tail = 254u;
    for (int k = 0; k < 4; k++) {
        cq_begin(&q, w, k, 1, 0, false);
        for (int i = 0; i < 10; i++) push(4000);
        cq_end(&q, w);
        loop_pass();
        cq_span_t s;
        CHECK(cq_pop(&q, &s) && !s.overrun, "whole across the wrap");
        CHECK_EQ_INT(s.track, k); CHECK_EQ_INT(fb.intervals, 10);
    }
}

int main(void) {
    RUN(a_write_behind_an_untaken_one_wipes_nothing);
    RUN(nor_while_the_first_is_being_decoded);
    RUN(a_bounce_after_a_write_leaves_the_write_alone);
    RUN(a_lapped_write_is_refused_not_half_decoded);
    RUN(an_old_finished_write_is_not_lapped_by_idle_words);
    RUN(a_glitch_inside_a_write_keeps_its_track);
    RUN(full_is_counted);
    RUN(a_timeout_drops_only_the_open_one);
    RUN(the_counts_wrap);
    return REPORT();
}
