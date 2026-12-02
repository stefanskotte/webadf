#include "floppy_power.h"

fp_boot_t fp_boot_decide(bool sensed, bool read_ok, uint8_t input_reg) {
    if (!sensed || !read_ok) return FP_UNSENSED;
    return (input_reg & FP_BIT_FLOPPY_5V) ? FP_PRESENT : FP_ABSENT;
}

void fp_watch_init(fp_watch_t *w, fp_boot_t boot, uint32_t now_ms) {
    w->absent = boot == FP_ABSENT;
    w->highs = 0;
    w->next_ms = now_ms + FP_RECHECK_MS;
}

bool fp_watch_due(const fp_watch_t *w, uint32_t now_ms) {
    return w->absent && (int32_t)(now_ms - w->next_ms) >= 0;
}

bool fp_watch_step(fp_watch_t *w, bool read_ok, uint8_t input_reg, uint32_t now_ms) {
    if (!w->absent) return false;
    w->next_ms = now_ms + FP_RECHECK_MS;
    if (!read_ok) return false;
    if (!(input_reg & FP_BIT_FLOPPY_5V)) {
        w->highs = 0;
        return false;
    }
    if (w->highs < FP_PRESENT_READS) w->highs++;
    return w->highs >= FP_PRESENT_READS;
}
