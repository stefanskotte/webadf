// romnet.device's pace when sessions get nowhere (../../romnet/rn_link.h), run as the driver's task runs it.
#include "harness.h"
#include "../../romnet/rn_link.h"

#include <stdio.h>

// The driver's loop: a turn on the VBL (every fifth frame idle, every fourth busy) and 1 ms after a turn that left work;
// a frame always waits to go. A session that doesn't open costs 9 ms with interrupts off, one that does 5. Returns the
// share of the time spent with interrupts off (per mille) over `ms`.
typedef struct { rnl_t l; uint32_t us, sessions, refused; } drv_t;
static unsigned run(drv_t *d, uint32_t ms, bool opens, bool moves, uint32_t *longest_gap) {
    uint32_t end = d->us + ms * 1000, off = 0, next = d->us, last = d->us;
    if (longest_gap) *longest_gap = 0;
    while (d->us < end) {
        if (d->us < next) { d->us = next; continue; }
        uint32_t now = d->us / 20000;
        bool quick = false;
        if (rnl_due(&d->l, now)) {
            uint32_t cost = opens ? 5000 : 9000;
            if (longest_gap && d->us - last > *longest_gap) *longest_gap = d->us - last;
            last = d->us;
            d->us += cost; off += cost; d->sessions++;
            quick = rnl_session(&d->l, d->us / 20000, opens, moves);
        }
        if (d->l.down) d->refused++;
        next = quick ? d->us + 1000 : (d->us / 20000 + 4) * 20000;
    }
    return (unsigned)(off / ms);
}

static void t_no_board(void) {
    drv_t d = {0};
    run(&d, 2000, false, false, NULL);
    CHECK(d.l.down);               // writes refused, not kept for ever
    CHECK(!d.l.heard);
    run(&d, 10000, false, false, NULL);
    unsigned pm = run(&d, 60000, false, false, NULL);
    printf("    no wifirom, a frame always waiting: interrupts off %u.%u %% of the time\n", pm / 10, pm % 10);
    CHECK(pm <= 5);                // (it was 90 %)
}

static void t_comes_back(void) {
    drv_t d = {0};
    run(&d, 1000, true, true, NULL);
    run(&d, 30000, false, false, NULL);
    CHECK(d.l.down && d.l.heard);
    uint32_t gap;
    run(&d, 30000, false, false, &gap);
    CHECK(gap <= 5200000);         // asked again at least every 5 s or so
    run(&d, 5200, true, true, NULL);
    CHECK(!d.l.down && d.l.wait == 0 && d.l.tries == 0);   // and at full pace at once
}

static void t_few_misses_cost_nothing(void) {
    rnl_t l = {0};
    for (int i = 0; i < RNL_QUICK_SHUT; i++) CHECK(rnl_session(&l, 100, false, false) && rnl_due(&l, 100));
    CHECK(rnl_session(&l, 100, true, true));
    CHECK(rnl_session(&l, 100, false, false) && !l.down);   // counted from the start again
}

static void t_main_board_away(void) {
    drv_t d = {0};
    run(&d, 1000, true, true, NULL);
    run(&d, 2000, true, false, NULL);
    unsigned pm = run(&d, 20000, true, false, NULL);
    printf("    an adapter that answers, a main board that doesn't: interrupts off %u.%u %% of the time\n", pm / 10, pm % 10);
    CHECK(pm <= 30 && !d.l.down && d.refused == 0);
    CHECK(rnl_session(&d.l, d.us / 20000, true, true) && rnl_due(&d.l, d.us / 20000));
}

static void t_kinds_counted_apart(void) {
    rnl_t l = {0};
    for (int i = 0; i < RNL_QUICK_STUCK; i++) CHECK(rnl_session(&l, 5, true, false));
    CHECK(!rnl_session(&l, 5, true, false) && !rnl_due(&l, 5) && rnl_due(&l, 6));
    CHECK(rnl_session(&l, 6, false, false) && rnl_due(&l, 6));
}

static void t_clock_wraps(void) {
    rnl_t l = {0};
    uint32_t now = 0xffffffffu;
    for (int i = 0; i < 12; i++) rnl_session(&l, now, false, false);
    CHECK(l.wait == 8 && !rnl_due(&l, now) && !rnl_due(&l, now + 7) && rnl_due(&l, now + 8));
}

int main(void) {
    static const harness_test_t tests[] = {
        {"no wifirom: the driver all but stops asking, and refuses writes", t_no_board},
        {"the wifirom comes back: found within ~5 s, full pace at once", t_comes_back},
        {"a few sessions that don't open change nothing", t_few_misses_cost_nothing},
        {"the main board away: slower, never down", t_main_board_away},
        {"sessions that don't open and ones that move nothing are counted apart", t_kinds_counted_apart},
        {"the frame count wraps", t_clock_wraps},
    };
    return run_tests(tests, sizeof tests / sizeof tests[0]);
}
