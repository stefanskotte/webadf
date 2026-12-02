#include "harness.h"
#include "../src/status_pace.h"

/*
 * The combined board's status before a poll (status_pace.h, review 2026-12-02 HIGH 1): the ROM host's watch cut every
 * held poll while the `rom` object was unsent, and the status that would send it ran only after a whole poll. Now a
 * pass with a status owed or due sends it before polling; a failing one is retried before a poll only after a backoff,
 * so the polls go on.
 */

#define PERIOD 60000u

static void nothing_owed_nothing_due(void) {
    status_pace_t p;
    status_pace_init(&p);
    CHECK(!status_pace_due(&p, false, 10000, 5000, PERIOD), "nothing owed, the period not passed: poll");
}

static void an_owed_rom_object_goes_first(void) {
    status_pace_t p;
    status_pace_init(&p);
    CHECK(status_pace_due(&p, true, 10000, 5000, PERIOD), "the rom object owed: a status before the poll");
}

static void the_period_goes_first_however_the_polls_end(void) {
    // A poll cut short on every pass (it `continue`s past Item 4): the heartbeat is still due before the next one.
    status_pace_t p;
    status_pace_init(&p);
    CHECK(status_pace_due(&p, false, 65000, 5000, PERIOD), "60 s since the last status: one before the poll");
    CHECK(!status_pace_due(&p, false, 64999, 5000, PERIOD), "not quite 60 s: poll");
}

static void a_failed_status_waits_out_a_backoff(void) {
    status_pace_t p;
    status_pace_init(&p);
    status_pace_result(&p, false, 10000);
    CHECK(!status_pace_due(&p, true, 10000, 0, PERIOD), "failed just now: poll instead");
    CHECK(!status_pace_due(&p, true, 10999, 0, PERIOD), "inside the first second: poll");
    CHECK(status_pace_due(&p, true, 11000, 0, PERIOD), "a second later: try again");
}

static void the_backoff_doubles_to_a_minute_and_resets(void) {
    status_pace_t p;
    status_pace_init(&p);
    uint32_t want[] = {1000, 2000, 4000, 8000, 16000, 32000, 60000, 60000};
    for (unsigned i = 0; i < sizeof want / sizeof want[0]; i++) {
        status_pace_result(&p, false, 0);
        CHECK(p.backoff == want[i], "1, 2, 4 ... 32 s, then capped at 60 s");
    }
    status_pace_result(&p, true, 500);
    CHECK(p.backoff == 0, "one that went: no backoff");
    CHECK(status_pace_due(&p, true, 501, 500, PERIOD), "and the next owed one goes at once");
}

static void the_wrap(void) {
    status_pace_t p;
    status_pace_init(&p);
    status_pace_result(&p, false, 0xfffffe00u);   // backoff 1000: at = 0xfffffe00 + 1000 wraps to 0x1e8
    CHECK(!status_pace_due(&p, true, 0xffffffffu, 0, PERIOD), "before the wrapped deadline: wait");
    CHECK(status_pace_due(&p, true, 0x00000400u, 0, PERIOD), "after it: try");
    status_pace_init(&p);
    CHECK(status_pace_due(&p, false, 0x00000010u, 0xffff0000u, PERIOD), "the period across the wrap");
}

// Review 2026-12-02 item 2: a job's result owed and the server down. main.c's chain: a pass sends the result first only
// when status_pace_due says so (else it polls, with no romAck: rom_combo.c combo_hold_ack); a status fails at once, a
// poll waits out the poll's own backoff (here 5 s). Over ten minutes the polls must keep going (the board's OTA and the
// network side live on them), and the status must be retried no faster than its backoff allows.
static void a_result_owed_never_stops_the_polls(void) {
    status_pace_t p;
    status_pace_init(&p);
    uint32_t now = 1000, polls = 0, tries = 0, last_try = 0, min_gap = UINT32_MAX;
    while (now < 1000 + 600000u) {
        if (status_pace_due(&p, true, now, 0, PERIOD)) {
            if (tries && now - last_try < min_gap) min_gap = now - last_try;
            tries++;
            last_try = now;
            status_pace_result(&p, false, now);   // the server is down
            now += 50;                            // (a failed connect)
        } else {
            polls++;
            now += 5000;                          // a failed poll, then its backoff
        }
    }
    CHECK(polls >= 100, "the polls go on while the result is owed");
    CHECK(tries >= 10 && tries <= 20, "the result is retried on the backoff, 1 s doubling to 60 s");
    CHECK(min_gap >= STATUS_PACE_FIRST_MS, "never two tries inside the first backoff");
    // The server back: the next try goes, and nothing is owed after it.
    while (!status_pace_due(&p, true, now, 0, PERIOD)) now += 1000;
    status_pace_result(&p, true, now);
    CHECK(p.backoff == 0, "sent: the backoff over");
}

int main(void) {
    RUN(nothing_owed_nothing_due);
    RUN(an_owed_rom_object_goes_first);
    RUN(the_period_goes_first_however_the_polls_end);
    RUN(a_failed_status_waits_out_a_backoff);
    RUN(the_backoff_doubles_to_a_minute_and_resets);
    RUN(the_wrap);
    RUN(a_result_owed_never_stops_the_polls);
    return REPORT();
}
