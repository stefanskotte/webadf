#include "harness.h"
#include "../src/pnet_probe.h"
#include <stdint.h>
#include <stdlib.h>

/* A model of the reads (pnet_probe.h), from Kickstart 3.1's trackdisk and disk.resource: every operation selects the
 * drive (SIDE to the current side) and releases it (SIDE to 0; `keeps`: a ROM that leaves it, and blips SIDE at the
 * next select). A read waits 1,500 us and the CPU's own overhead lo..hi, then runs the DMA; the sync leaves the board
 * 1,895 us (120 bytes) after its start and is found in the DMA's first 2,021 us. */
typedef struct { uint32_t t; unsigned lo, hi, sel_us, driver_us; bool keeps, unseen; unsigned reads, tries, lost; } amiga_t;
static pnet_probe_t P;

static bool sync_found(const amiga_t *a, uint32_t start_us) {
    const uint32_t dma = 1500u + a->lo + (a->hi > a->lo ? (uint32_t)rand() % (a->hi - a->lo) : 0u);
    const uint32_t sync = start_us + 1895u;
    return sync >= dma && sync <= dma + 2021u;
}
/* The drive selected again with SIDE at 1, as the read before left it: driver_us after its release. */
static void reselect(amiga_t *a) {
    if (a->keeps) {
        a->t += a->driver_us;
        if (!a->unseen) pnet_probe_edge(&P, a->t, 0);
        a->t += 2u;
    } else {
        pnet_probe_edge(&P, a->t, 0);
        a->t += a->driver_us;
        pnet_probe_tick(&P, a->t);
    }
    pnet_probe_edge(&P, a->t, 1);
}
/* One header poll with its retries, ending in the seek to side 0, or the head stepping away. */
static bool poll(amiga_t *a) {
    pnet_probe_edge(&P, a->t, 1);
    a->reads++;
    for (unsigned retry = 0; retry < 3u; retry++) {
        if (retry) reselect(a);
        if (retry == 2u) {                        /* Delay(1), the seek to 79 and back, Delay(1) */
            a->t += a->sel_us;
            pnet_probe_edge(&P, a->t, 0);
            a->t += 10u;
            CHECK_EQ_INT(pnet_probe_left(&P) == PNET_PROBE_OK, 0);
            a->t += 50000u;
            pnet_probe_edge(&P, a->t, 1);
        }
        a->t += PNET_PROBE_HOLD_US;
        pnet_probe_tick(&P, a->t);                /* the loop waits for the verdict before it starts a stream */
        CHECK(!P.ended, "decided in time");
        const bool ok = sync_found(a, pnet_probe_begin(&P, true));
        CHECK_EQ_INT(pnet_probe_begin(&P, true), pnet_probe_us(P.used));   /* started twice: one probe */
        a->tries++;
        a->t += 1500u + 16200u;
        if (ok) {
            const uint32_t good = P.n_ok, was = P.judged;
            reselect(a);
            a->t += a->sel_us;
            pnet_probe_tick(&P, a->t);            /* the loop looks at the worst moment */
            pnet_probe_edge(&P, a->t, 0);
            a->t += 1000u;
            pnet_probe_tick(&P, a->t);
            CHECK_EQ_INT(P.n_ok, good + was);     /* a good read is never taken for a miss */
            pnet_probe_wrote(&P);                 /* the payload read is left out here */
            return true;
        }
    }
    const uint32_t good = P.n_ok;                 /* the third miss: the driver goes on to write its batch */
    reselect(a);
    a->t += a->sel_us;
    pnet_probe_edge(&P, a->t, 0);
    a->t += 1200u;
    pnet_probe_tick(&P, a->t);
    CHECK_EQ_INT(P.n_ok, good);                   /* which is no good read */
    pnet_probe_wrote(&P);
    a->t += 9000u;
    a->lost++;
    return false;
}
static void polls(amiga_t *a, unsigned n) { a->reads = a->tries = a->lost = 0; while (n--) poll(a); }

static void test_fast_kickstart(void) {           /* MapROM on: almost no overhead; 2,360 us never worked */
    amiga_t a = {.t = 1000, .lo = 60, .hi = 300, .sel_us = 5, .driver_us = 100};
    CHECK(!sync_found(&a, 2360u), "the old fixed start misses");
    pnet_probe_init(&P);
    polls(&a, 60);
    CHECK_EQ_INT(a.lost, 0);
    polls(&a, 1000);
    CHECK_EQ_INT(a.lost, 0);
    CHECK(a.tries <= 1060u, "steady: misses come only from the few explored reads");
    CHECK(P.seek_max < PNET_PROBE_HOLD_US, "seeks and reads are told apart");
}
static void test_plain_68000(void) {              /* bench October 2026: the DMA 1.6-3.1 ms after SIDE */
    amiga_t a = {.t = 1000, .lo = 100, .hi = 1600, .sel_us = 90, .driver_us = 7000};
    pnet_probe_init(&P);
    polls(&a, 300);
    CHECK(a.lost <= 2u, "learning loses next to nothing");
    polls(&a, 1000);
    CHECK(a.lost == 0u && a.tries <= 1100u, "steady at the narrow window");
}
static void test_a_rom_that_never_releases_side(void) {
    amiga_t a = {.t = 1000, .lo = 60, .hi = 300, .sel_us = 5, .driver_us = 9000, .keeps = true};
    pnet_probe_init(&P);
    polls(&a, 60);
    polls(&a, 500);
    CHECK(a.lost == 0u && a.tries <= 540u, "the same verdicts");
}
static void test_a_slow_rom(void) {               /* another Kickstart: far outside the first guess */
    amiga_t a = {.t = 1000, .lo = 2600, .hi = 2900, .sel_us = 60, .driver_us = 500};
    pnet_probe_init(&P);
    polls(&a, 60);
    CHECK(P.searches >= 1u && a.lost <= 8u, "searched and found");
    polls(&a, 500);
    CHECK(a.lost == 0u && a.tries <= 540u, "then steady");
}
static void test_the_amiga_changes_speed(void) {  /* MapROM switched at a restart, the board left on */
    amiga_t a = {.t = 1000, .lo = 60, .hi = 200, .sel_us = 5, .driver_us = 100};
    pnet_probe_init(&P);
    polls(&a, 500);
    a.lo = 2300; a.hi = 2600;
    polls(&a, 40);
    CHECK(a.lost <= 8u, "found again within a few polls");
    polls(&a, 300);
    CHECK(a.lost == 0u, "and kept");
}
static void test_blips_the_interrupt_never_saw(void) {
    amiga_t a = {.t = 0xFFFF0000u, .lo = 2300, .hi = 2500, .sel_us = 5, .driver_us = 100, .keeps = true, .unseen = true};
    pnet_probe_init(&P);                          /* and time_us_32 wraps meanwhile */
    polls(&a, 60);
    polls(&a, 300);
    CHECK_EQ_INT(a.lost, 0);
}
static void read_of(uint32_t *t, bool frames) {   /* a read, then the ROM's release */
    pnet_probe_edge(&P, *t, 1);
    pnet_probe_begin(&P, frames);
    *t += 18000u;
    CHECK_EQ_INT(pnet_probe_edge(&P, *t, 0), PNET_PROBE_NONE);
    *t += 7000u;                                  /* the driver looks through its buffer: no verdict from that */
    CHECK_EQ_INT(pnet_probe_tick(&P, *t), PNET_PROBE_NONE);
}
static pnet_probe_result_t again(uint32_t *t) {   /* the driver reads again */
    pnet_probe_edge(&P, *t, 1);
    CHECK_EQ_INT(pnet_probe_tick(&P, *t + 300u), PNET_PROBE_NONE);
    *t += PNET_PROBE_HOLD_US;
    return pnet_probe_tick(&P, *t);
}
static void test_only_header_reads_are_judged(void) {
    uint32_t t = 100;
    pnet_probe_init(&P);
    read_of(&t, true);                            /* a header that announces frames */
    pnet_probe_edge(&P, t, 1);
    CHECK_EQ_INT(pnet_probe_edge(&P, t + 60u, 0), PNET_PROBE_NONE);
    CHECK_EQ_INT(pnet_probe_tick(&P, t + 560u), PNET_PROBE_NONE);          /* not yet: it may still step away */
    CHECK_EQ_INT(pnet_probe_tick(&P, t + 1060u), PNET_PROBE_OK);
    t += 2000u;
    read_of(&t, true);                            /* so this one is the payload: a new read right after proves nothing */
    CHECK_EQ_INT(again(&t), PNET_PROBE_NONE);
    pnet_probe_wrote(&P);
    read_of(&t, true);
    CHECK_EQ_INT(again(&t), PNET_PROBE_MISS);
    pnet_probe_edge(&P, t, 1);
    pnet_probe_begin(&P, true);
    pnet_probe_void(&P);                          /* the loop was late with this one */
    t += 18000u;
    pnet_probe_edge(&P, t, 0);
    CHECK_EQ_INT(again(&t), PNET_PROBE_NONE);
    pnet_probe_begin(&P, true);
    pnet_probe_edge(&P, t + 500u, 0);             /* a short stay on side 1 is no read */
    CHECK_EQ_INT(again(&t), PNET_PROBE_NONE);
    read_of(&t, false);                          /* an empty reply repeats every 2.5 ms: any start finds it */
    CHECK_EQ_INT(again(&t), PNET_PROBE_NONE);
    read_of(&t, true);                           /* a seek too quick for the interrupt: two edges, both read as 0 */
    pnet_probe_edge(&P, t, 0);
    CHECK_EQ_INT(pnet_probe_edge(&P, t + 300u, 1), PNET_PROBE_OK);
}
int main(void) {
    srand(1);
    RUN(test_fast_kickstart);
    RUN(test_plain_68000);
    RUN(test_a_rom_that_never_releases_side);
    RUN(test_a_slow_rom);
    RUN(test_the_amiga_changes_speed);
    RUN(test_blips_the_interrupt_never_saw);
    RUN(test_only_header_reads_are_judged);
    return REPORT();
}
