/* pnet_probe: a simulated Amiga reads and writes the way PaulaNET's driver does (paulanetio.c: receiveFromPaulaNet,
 * paulaNetReceivePackets), with the SIDE pulses seen on the bench 2026-12-29 after every operation. */
#include "../src/pnet_probe.h"
#include "harness.h"
#include <stdlib.h>

/* lo..hi: the CPU's overhead after trackdisk's 1,500 us; the sync leaves 1,895 us after the start and is found in the
 * read's first 2,021 us. */
typedef struct { uint32_t t; unsigned lo, hi; bool lossy; unsigned floor_us, refuse, rounds, reads, lost, no_ack; } amiga_t;
static pnet_probe_t P;

static bool sync_found(const amiga_t *a, uint32_t start_us) {
    const uint32_t dma = 1500u + a->lo + (a->hi > a->lo ? (uint32_t)rand() % (a->hi - a->lo) : 0u);
    const uint32_t sync = start_us + 1895u;
    return sync >= dma && sync <= dma + 2021u;
}
/* A drive select and release between operations; an interrupt may read both edges as the same level. */
static void pulse(amiga_t *a) {
    a->t += 60u;
    pnet_probe_edge(&P, a->t, a->lossy && rand() % 2 ? 0 : 1);
    a->t += 150u;
    pnet_probe_edge(&P, a->t, 0);
}
static bool read_once(amiga_t *a, bool frames) {
    a->reads++;
    a->t += 100u;
    pnet_probe_edge(&P, a->t, 1);
    uint32_t start = pnet_probe_begin(&P, frames);
    if (start < a->floor_us) { start = a->floor_us; pnet_probe_late(&P); }   /* the board cannot start that early */
    const bool ok = !frames || sync_found(a, start);
    a->t += 17700u;
    pnet_probe_edge(&P, a->t, 0);
    pulse(a);
    return ok;
}
static bool receive(amiga_t *a, bool frames) {
    for (int retry = 0; retry < 3; retry++) {
        if (retry == 2) {
            a->t += 30000u;
            pnet_probe_left(&P, 1);
            a->t += 30000u;
        }
        if (read_once(a, frames)) return true;
    }
    return false;
}
/* One turn of the driver's loop: header, seek, payload, write. True: the frames got through. */
static bool turn(amiga_t *a, bool frames) {
    bool got = false;
    a->rounds++;
    if (receive(a, frames)) {
        pulse(a);
        if (frames) got = receive(a, true);
    }
    pulse(a);
    a->t += 9000u;
    if (a->refuse && a->rounds % a->refuse == 0u) {   /* the board could not read that write: the Amiga does it all again */
        pnet_probe_refused(&P);
        a->rounds--;
        const unsigned was = a->refuse;
        a->refuse = 0;
        got = turn(a, frames);
        a->refuse = was;
        return got;
    }
    pnet_probe_wrote(&P, got);
    if (frames && !got) a->lost++;
    return got;
}
static void turns(amiga_t *a, unsigned n) {
    a->rounds = a->reads = a->lost = 0;
    for (unsigned i = 0; i < n; i++) turn(a, i % 3u != 2u);
}
static unsigned wasted(const amiga_t *a) {       /* reads beyond header + payload (or the header alone) */
    const unsigned empty = a->rounds / 3u;
    return a->reads - (2u * (a->rounds - empty) + empty);
}

static void learns(unsigned lo, unsigned hi, unsigned max_lost) {
    amiga_t a = {.t = 1000, .lo = lo, .hi = hi};
    pnet_probe_init(&P);
    turns(&a, 60);
    CHECK(pnet_probe_learned(&P), "learned within 60 rounds");
    CHECK(a.lost <= max_lost, "learning loses few rounds");
    turns(&a, 900);
    CHECK_EQ_INT(a.lost, 0);
    CHECK(wasted(&a) <= 9u, "and then next to no retries");
}
static void test_kickstart_in_fast_memory(void) { learns(20, 120, 4); }
static void test_plain_68000(void) { learns(100, 1500, 4); }
static void test_a_slow_machine(void) { learns(1500, 2500, 8); }
static void test_very_slow(void) { learns(3300, 3500, 12); }

static void test_edges_the_interrupt_missed(void) {
    amiga_t a = {.t = 1000, .lo = 20, .hi = 120, .lossy = true};
    pnet_probe_init(&P);
    turns(&a, 60);
    turns(&a, 900);
    CHECK_EQ_INT(a.lost, 0);
}
static void test_the_amiga_changes_speed(void) {
    amiga_t a = {.t = 1000, .lo = 2300, .hi = 2600};
    pnet_probe_init(&P);
    turns(&a, 60);
    a.lo = 20; a.hi = 120;                       /* a reset into a Kickstart in fast memory; the board stays on */
    turns(&a, 60);
    CHECK(pnet_probe_learned(&P) && a.lost <= 12u, "learned again");
    turns(&a, 300);
    CHECK_EQ_INT(a.lost, 0);
}
static void test_a_start_the_board_cannot_make(void) {
    amiga_t a = {.t = 1000, .lo = 20, .hi = 120};
    pnet_probe_init(&P);
    for (int i = 0; i < 40; i++) {
        const bool early = P.cur == 0;           /* 750 us: the loop is always later than that */
        a.t += 30000u;
        pnet_probe_edge(&P, a.t, 1);
        const bool ok = sync_found(&a, pnet_probe_begin(&P, true));
        if (early) pnet_probe_late(&P);
        a.t += 18000u;
        pnet_probe_edge(&P, a.t, 0);
        pnet_probe_wrote(&P, ok || early);
    }
    CHECK(pnet_probe_learned(&P) && P.lo == 1u, "given up, and the rest learned");
}
static void test_changes_speed_with_a_board_that_is_late(void) {
    static const unsigned sp[][2] = {{2300, 2600}, {3300, 3500}, {20, 120}, {1300, 1400}};
    for (unsigned from = 0; from < 4u; from++) for (unsigned to = 0; to < 4u; to++) {
        amiga_t a = {.t = 1000, .lo = sp[from][0], .hi = sp[from][1], .floor_us = 900};
        pnet_probe_init(&P);
        turns(&a, 100);
        a.lo = sp[to][0]; a.hi = sp[to][1];
        turns(&a, 100);
        CHECK(pnet_probe_learned(&P), "learned again");
        turns(&a, 300);
        CHECK_EQ_INT(a.lost, 0);
    }
}
static void test_refused_writes(void) {
    amiga_t a = {.t = 1000, .lo = 1300, .hi = 1400, .refuse = 3};
    pnet_probe_init(&P);
    turns(&a, 60);
    CHECK(pnet_probe_learned(&P) && P.hi - P.lo >= 4u, "a refused write is no miss");
}
static void one_read(uint32_t *t, bool late) {
    *t += 1000u;
    pnet_probe_edge(&P, *t, 1);
    pnet_probe_begin(&P, true);
    if (late) pnet_probe_late(&P);
    *t += 18000u;
    pnet_probe_edge(&P, *t, 0);
}
static void test_a_trial_ends_for_good_reasons_only(void) {
    uint32_t t = 1000;
    pnet_probe_init(&P);
    for (int i = 0; i < 2; i++) { one_read(&t, false); one_read(&t, false); pnet_probe_wrote(&P, true); }
    CHECK_EQ_INT(P.cur, PNET_PROBE_START + 1u);
    for (int i = 0; i < 9; i++) { one_read(&t, true); one_read(&t, false); pnet_probe_wrote(&P, true); }
    CHECK(!P.high_done, "late says nothing against a later start");
    one_read(&t, false); one_read(&t, false);
    pnet_probe_left(&P, -77);                     /* the Amiga was reset */
    CHECK_EQ_INT(pnet_probe_left(&P, 1), PNET_PROBE_NONE);
    one_read(&t, false); one_read(&t, false);
    pnet_probe_left(&P, -1);                      /* the status read: the round goes on */
    CHECK_EQ_INT(pnet_probe_wrote(&P, false), PNET_PROBE_MISS);
    CHECK(!P.high_done, "one miss is not enough");
}
static void test_what_is_not_judged(void) {
    amiga_t a = {.t = 1000, .lo = 20, .hi = 120};
    pnet_probe_init(&P);
    for (int i = 0; i < 50; i++) turn(&a, false);
    CHECK_EQ_INT(P.ok[PNET_PROBE_START] + P.miss[PNET_PROBE_START], 0);   /* empty replies say nothing */
    pnet_probe_edge(&P, a.t, 1);
    pnet_probe_begin(&P, true);
    pnet_probe_late(&P);
    pnet_probe_edge(&P, a.t + 18000u, 0);
    CHECK_EQ_INT(pnet_probe_wrote(&P, false), PNET_PROBE_NONE);           /* nor does a read whose stream was late */
    a.t += 30000u;
    pnet_probe_edge(&P, a.t, 1);                                          /* a late start at a select that was no read */
    pnet_probe_begin(&P, true);
    pnet_probe_late(&P);
    pnet_probe_edge(&P, a.t + 200u, 0);
    a.t += 1000u;
    pnet_probe_edge(&P, a.t, 1);
    pnet_probe_begin(&P, true);
    pnet_probe_edge(&P, a.t + 18000u, 0);
    CHECK_EQ_INT(pnet_probe_wrote(&P, true), PNET_PROBE_OK);
    CHECK_EQ_INT(pnet_probe_wrote(&P, false), PNET_PROBE_NONE);           /* a write with no read before it */
    CHECK_EQ_INT(pnet_probe_left(&P, 1), PNET_PROBE_NONE);                /* a step that follows no reads */
    a.t += 30000u;
    pnet_probe_edge(&P, a.t, 1);                                          /* an empty reply read, then frames come */
    pnet_probe_begin(&P, false);
    a.t += 18000u;
    pnet_probe_edge(&P, a.t, 0);
    pnet_probe_edge(&P, a.t + 60u, 1);
    pnet_probe_begin(&P, true);                                           /* and a drive select starts their stream */
    pnet_probe_edge(&P, a.t + 200u, 0);
    CHECK_EQ_INT(pnet_probe_wrote(&P, false), PNET_PROBE_NONE);
}

int main(void) {
    RUN(test_kickstart_in_fast_memory);
    RUN(test_plain_68000);
    RUN(test_a_slow_machine);
    RUN(test_very_slow);
    RUN(test_edges_the_interrupt_missed);
    RUN(test_the_amiga_changes_speed);
    RUN(test_a_start_the_board_cannot_make);
    RUN(test_changes_speed_with_a_board_that_is_late);
    RUN(test_refused_writes);
    RUN(test_a_trial_ends_for_good_reasons_only);
    RUN(test_what_is_not_judged);
    return REPORT();
}
