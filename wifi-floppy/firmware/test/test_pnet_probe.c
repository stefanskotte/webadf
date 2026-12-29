#include "harness.h"
#include "../src/pnet_probe.h"
#include <stdint.h>
#include <stdlib.h>

/* A model of the reads (pnet_probe.h): the drive select's blip, 1,500 us, the CPU's own overhead lo..hi, then the
 * DMA; the sync leaves the board 1,895 us (120 bytes) after its start and is found in the DMA's first 2,021 us. */
typedef struct { uint32_t t; unsigned lo, hi, seek_us, driver_us, gap_us; bool unseen_blips; unsigned reads, tries, lost; } amiga_t;
static pnet_probe_t P;

static bool sync_found(const amiga_t *a, uint32_t start_us) {
    const uint32_t dma = 1500u + a->lo + (a->hi > a->lo ? (uint32_t)rand() % (a->hi - a->lo) : 0u);
    const uint32_t sync = start_us + 1895u;
    return sync >= dma && sync <= dma + 2021u;
}
static void blip(amiga_t *a) {
    if (!a->unseen_blips) pnet_probe_edge(&P, a->t, 0, false);
    a->t += 2u;
    pnet_probe_edge(&P, a->t, 1, false);
}
/* One header poll with its retries, ending in the seek to side 0, or the head stepping away. */
static bool poll(amiga_t *a) {
    pnet_probe_edge(&P, a->t, 1, false);
    a->reads++;
    for (unsigned retry = 0; retry < 3u; retry++) {
        blip(a);
        a->t += PNET_PROBE_HOLD_US;
        pnet_probe_tick(&P, a->t, false);         /* the loop waits for the verdict before it starts a stream */
        CHECK(!P.ended, "decided in time");
        pnet_probe_begin(&P);
        const uint32_t start = pnet_probe_begin(&P);
        const bool ok = sync_found(a, start);
        a->tries++;
        a->t += 1500u + 16200u + a->driver_us;
        if (ok) {
            blip(a);                              /* the seek selects the drive as well, then sets side 0 */
            a->t += a->gap_us;
            pnet_probe_tick(&P, a->t, false);     /* the loop looks at the worst moment */
            pnet_probe_edge(&P, a->t, 0, false);
            a->t += a->seek_us;
            pnet_probe_tick(&P, a->t, false);
            return true;
        }
    }
    blip(a);
    a->t += a->gap_us;
    pnet_probe_edge(&P, a->t, 0, false);
    a->t += 30u;
    pnet_probe_left(&P);
    a->t += 60000u;
    a->lost++;
    return false;
}
static void polls(amiga_t *a, unsigned n) { a->reads = a->tries = a->lost = 0; while (n--) poll(a); }

static void test_fast_kickstart(void) {           /* MapROM on: almost no overhead; 2,360 us never worked */
    amiga_t a = {.t = 1000, .lo = 60, .hi = 300, .seek_us = 40, .gap_us = 5, .driver_us = 100};
    CHECK(!sync_found(&a, 2360u), "the old fixed start misses");
    pnet_probe_init(&P);
    polls(&a, 60);
    CHECK_EQ_INT(a.lost, 0);
    polls(&a, 1000);
    CHECK_EQ_INT(a.lost, 0);
    CHECK(a.tries <= 1060u, "steady: misses come only from the few explored reads");
    CHECK(P.blip_max <= PNET_PROBE_BLIP_US && P.seek_min >= 40u, "blips and seeks are told apart");
}
static void test_plain_68000(void) {              /* bench October 2026: the DMA 1.6-3.1 ms after SIDE */
    amiga_t a = {.t = 1000, .lo = 100, .hi = 1600, .seek_us = 400, .gap_us = 90, .driver_us = 7000};
    pnet_probe_init(&P);
    polls(&a, 300);
    CHECK(a.lost <= 2u, "learning loses next to nothing");
    polls(&a, 1000);
    CHECK(a.lost == 0u && a.tries <= 1100u, "steady at the narrow window");
}
static void test_a_slow_rom(void) {               /* another Kickstart: far outside the first guess */
    amiga_t a = {.t = 1000, .lo = 2600, .hi = 2900, .seek_us = 300, .gap_us = 60, .driver_us = 500};
    pnet_probe_init(&P);
    polls(&a, 60);
    CHECK(P.searches >= 1u && a.lost <= 5u, "searched and found");
    polls(&a, 500);
    CHECK(a.lost == 0u && a.tries <= 540u, "then steady");
}
static void test_the_amiga_changes_speed(void) {  /* MapROM switched at a restart, the board left on */
    amiga_t a = {.t = 1000, .lo = 60, .hi = 200, .seek_us = 40, .gap_us = 5, .driver_us = 100};
    pnet_probe_init(&P);
    polls(&a, 500);
    a.lo = 2300; a.hi = 2600;
    polls(&a, 40);
    CHECK(a.lost <= 5u, "found again within a few polls");
    polls(&a, 300);
    CHECK(a.lost == 0u, "and kept");
}
static void test_blips_the_interrupt_never_saw(void) {
    amiga_t a = {.t = 0xFFFF0000u, .lo = 2300, .hi = 2500, .seek_us = 60, .gap_us = 5, .driver_us = 100, .unseen_blips = true};
    pnet_probe_init(&P);                          /* and time_us_32 wraps meanwhile */
    polls(&a, 60);
    polls(&a, 300);
    CHECK_EQ_INT(a.lost, 0);
}
static void read_then(uint32_t *t) { pnet_probe_edge(&P, *t, 1, false); pnet_probe_begin(&P); *t += 18000u; }
static pnet_probe_result_t again(uint32_t *t) {   /* the drive select's blip, then SIDE stays 1 */
    pnet_probe_edge(&P, *t, 0, false);
    pnet_probe_edge(&P, *t + 2u, 1, false);
    CHECK_EQ_INT(pnet_probe_tick(&P, *t + 100u, false), PNET_PROBE_NONE);
    *t += 2u + PNET_PROBE_HOLD_US;
    return pnet_probe_tick(&P, *t, false);
}
static void test_only_header_reads_are_judged(void) {
    uint32_t t = 100;
    pnet_probe_init(&P);
    read_then(&t);                                /* a header that announces frames */
    pnet_probe_edge(&P, t, 0, true);
    pnet_probe_edge(&P, t + 2u, 1, true);
    CHECK_EQ_INT(pnet_probe_edge(&P, t + 90u, 0, true), PNET_PROBE_NONE);
    CHECK_EQ_INT(pnet_probe_tick(&P, t + 590u, true), PNET_PROBE_NONE);    /* not yet: it may still step away */
    CHECK_EQ_INT(pnet_probe_tick(&P, t + 1090u, true), PNET_PROBE_OK);
    t += 2000u;
    read_then(&t);                                /* so this one is the payload: a new read right after proves nothing */
    CHECK_EQ_INT(again(&t), PNET_PROBE_NONE);
    pnet_probe_wrote(&P);
    read_then(&t);
    CHECK_EQ_INT(again(&t), PNET_PROBE_MISS);
    read_then(&t);
    pnet_probe_void(&P);                          /* the loop was late with this one */
    CHECK_EQ_INT(again(&t), PNET_PROBE_NONE);
    pnet_probe_edge(&P, t, 1, false);             /* a short stay on side 1 is no read */
    pnet_probe_begin(&P);
    t += 500u;
    CHECK_EQ_INT(again(&t), PNET_PROBE_NONE);
}
int main(void) {
    srand(1);
    RUN(test_fast_kickstart);
    RUN(test_plain_68000);
    RUN(test_a_slow_rom);
    RUN(test_the_amiga_changes_speed);
    RUN(test_blips_the_interrupt_never_saw);
    RUN(test_only_header_reads_are_judged);
    return REPORT();
}
