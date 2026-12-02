#include "harness.h"
#include "../src/floppy_power.h"

/*
 * Rev D's floppy-power sense (floppy_power.h): the power-on decision from U8's IO2, and the recheck that reboots
 * into normal floppy operation once the floppy side's power has come and stayed.
 */

static void no_sense_is_as_before(void) {
    CHECK(fp_boot_decide(false, true, 0x00) == FP_UNSENSED, "a board without the sense: never absent");
    CHECK(fp_boot_decide(true, false, 0x00) == FP_UNSENSED, "U8 silent: as before the sense existed");
}

static void io2_decides(void) {
    CHECK(fp_boot_decide(true, true, 0xFF) == FP_PRESENT, "IO2 high: floppy power");
    CHECK(fp_boot_decide(true, true, 0xFB) == FP_ABSENT, "IO2 low: none");
    CHECK(fp_boot_decide(true, true, 0x04) == FP_PRESENT, "only IO2 counts (DET low, EN_N low)");
    CHECK(fp_boot_decide(true, true, 0x03) == FP_ABSENT, "only IO2 counts (the rest high)");
}

static void present_boot_never_rechecks(void) {
    fp_watch_t w;
    fp_watch_init(&w, FP_PRESENT, 0);
    CHECK(!fp_watch_due(&w, 5000), "nothing to recheck");
    CHECK(!fp_watch_step(&w, true, 0xFF, 5000), "never a reboot");
    fp_watch_init(&w, FP_UNSENSED, 0);
    CHECK(!fp_watch_due(&w, 5000) && !fp_watch_step(&w, true, 0xFF, 5000), "unsensed: the same");
}

static void absent_reboots_after_two_highs(void) {
    fp_watch_t w;
    fp_watch_init(&w, FP_ABSENT, 100);
    CHECK(!fp_watch_due(&w, 1099), "not before a second");
    CHECK(fp_watch_due(&w, 1100), "every second");
    CHECK(!fp_watch_step(&w, true, 0xFB, 1100), "still absent");
    CHECK(!fp_watch_due(&w, 2099) && fp_watch_due(&w, 2100), "the next one a second later");
    CHECK(!fp_watch_step(&w, true, 0xFF, 2100), "one high read: not yet (a glitch, a supply coming up)");
    CHECK(fp_watch_step(&w, true, 0xFF, 3100), "two in a row: reboot into the floppy side");
}

static void a_low_between_starts_again(void) {
    fp_watch_t w;
    fp_watch_init(&w, FP_ABSENT, 0);
    CHECK(!fp_watch_step(&w, true, 0xFF, 1000), "high");
    CHECK(!fp_watch_step(&w, true, 0x00, 2000), "low again: start over");
    CHECK(!fp_watch_step(&w, true, 0xFF, 3000), "high: one");
    CHECK(fp_watch_step(&w, true, 0xFF, 4000), "high: two");
}

static void failed_reads_count_nothing(void) {
    fp_watch_t w;
    fp_watch_init(&w, FP_ABSENT, 0);
    CHECK(!fp_watch_step(&w, true, 0xFF, 1000), "high");
    CHECK(!fp_watch_step(&w, false, 0x00, 2000), "a NAK: neither low nor high");
    CHECK(fp_watch_step(&w, true, 0xFF, 3000), "the next high is the second in a row");
    fp_watch_init(&w, FP_ABSENT, 0);
    for (int i = 1; i <= 10; i++) CHECK(!fp_watch_step(&w, false, 0xFF, (uint32_t)i * 1000u), "reads that fail never reboot");
}

static void wraps(void) {
    fp_watch_t w;
    fp_watch_init(&w, FP_ABSENT, 0xFFFFFF00u);
    CHECK(!fp_watch_due(&w, 0xFFFFFFFFu), "before the wrap: not due");
    CHECK(fp_watch_due(&w, 0x300u), "after the wrap: due");
}

int main(void) {
    RUN(no_sense_is_as_before);
    RUN(io2_decides);
    RUN(present_boot_never_rechecks);
    RUN(absent_reboots_after_two_highs);
    RUN(a_low_between_starts_again);
    RUN(failed_reads_count_nothing);
    RUN(wraps);
    return REPORT();
}
