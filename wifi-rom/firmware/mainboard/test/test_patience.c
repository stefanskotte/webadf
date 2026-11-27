// join_patience.c: a NO_ADDRESS round keeps the saved network (backoff 10/30/60 s) for up to ten minutes; other
// failures are left to the provisioning count.
#include <stdio.h>
#include "join_patience.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void test_backoff_then_the_window_ends(void) {
    join_patience_t jp = {0};
    uint32_t t = 5000;
    jp_verdict_t v = jp_round_failed(&jp, true, t);
    CHECK(v.keep && v.wait_ms == 10000);
    t += 30000 + v.wait_ms;
    v = jp_round_failed(&jp, true, t);
    CHECK(v.keep && v.wait_ms == 30000);
    t += 30000 + v.wait_ms;
    v = jp_round_failed(&jp, true, t);
    CHECK(v.keep && v.wait_ms == 60000);
    int rounds = 3;
    for (;;) {
        t += 30000 + v.wait_ms;
        v = jp_round_failed(&jp, true, t);
        if (!v.keep) break;
        CHECK(v.wait_ms <= 60000);
        CHECK(t - 5000 + v.wait_ms <= JP_WINDOW_MS);   // never waits past the window
        rounds++;
        CHECK(rounds < 100);
        if (rounds >= 100) break;
    }
    CHECK(t - 5000 >= JP_WINDOW_MS);   // gave up only once the ten minutes were spent
    CHECK(rounds >= 6);                // ~10 min of 30 s rounds + waits: many more than three
}

static void test_other_failures_are_not_kept(void) {
    join_patience_t jp = {0};
    jp_verdict_t v = jp_round_failed(&jp, false, 1000);
    CHECK(!v.keep && v.wait_ms == 0);
    CHECK(!jp.active);
}

static void test_a_join_starts_patience_over(void) {
    join_patience_t jp = {0};
    jp_round_failed(&jp, true, 0);
    jp_round_failed(&jp, true, JP_WINDOW_MS - 1000);
    jp_joined(&jp);
    jp_verdict_t v = jp_round_failed(&jp, true, JP_WINDOW_MS + 5000);
    CHECK(v.keep && v.wait_ms == 10000);
}

// A NOT_FOUND round between NO_ADDRESS ones does not restart the ten minutes: the window is from the first.
static void test_the_window_is_from_the_first_no_address_round(void) {
    join_patience_t jp = {0};
    jp_round_failed(&jp, true, 0);
    jp_round_failed(&jp, false, 60000);
    jp_verdict_t v = jp_round_failed(&jp, true, JP_WINDOW_MS);
    CHECK(!v.keep);
}

// The clock wraps (ms since boot): still ten minutes.
static void test_wrap(void) {
    join_patience_t jp = {0};
    jp_round_failed(&jp, true, 0xFFFFF000u);
    jp_verdict_t v = jp_round_failed(&jp, true, 0x00010000u);
    CHECK(v.keep);
    v = jp_round_failed(&jp, true, 0xFFFFF000u + JP_WINDOW_MS);
    CHECK(!v.keep);
}

int main(void) {
    test_backoff_then_the_window_ends();
    test_other_failures_are_not_kept();
    test_a_join_starts_patience_over();
    test_the_window_is_from_the_first_no_address_round();
    test_wrap();
    if (fails) { printf("%d failed\n", fails); return 1; }
    printf("all passed\n");
    return 0;
}
