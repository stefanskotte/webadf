/* See pnet_probe.h. */
#include "pnet_probe.h"
#include <string.h>

void pnet_probe_init(pnet_probe_t *p) {
    memset(p, 0, sizeof *p);
    p->cur = PNET_PROBE_START;
}

uint32_t pnet_probe_begin(pnet_probe_t *p, bool frames) {
    p->late = false;
    p->frames = frames;
    return pnet_probe_start_us(p->cur);
}

void pnet_probe_late(pnet_probe_t *p) { p->late = true; }

/* The next trial, or the middle of what works once both ends are known. */
static void outwards(pnet_probe_t *p) {
    p->good = p->bad_run = p->late_run = 0;
    if (p->hi + 1u >= PNET_PROBE_N) p->high_done = true;
    if (p->lo == 0u) p->low_done = true;
    if (!p->high_done) p->cur = (uint8_t)(p->hi + 1u);
    else if (!p->low_done) p->cur = (uint8_t)(p->lo - 1u);
    else p->cur = (uint8_t)((p->lo + p->hi) / 2u);
}

static void trial_failed(pnet_probe_t *p) {
    if (p->cur > p->hi) p->high_done = true; else p->low_done = true;
    outwards(p);
}

/* Nothing works yet: the next start, in turn. */
static void next_start(pnet_probe_t *p) {
    p->good = p->late_run = 0;
    p->cur = (uint8_t)((p->cur + 1u) % PNET_PROBE_N);
}

/* A round with a late stream says nothing, except that the board cannot start that early when it happens again and
 * again. Nothing against a later start, though: above what works the trial goes on. */
static void late_round(pnet_probe_t *p) {
    if (pnet_probe_learned(p) || (p->found && p->cur > p->hi) || ++p->late_run < PNET_PROBE_LATE) return;
    if (p->found) trial_failed(p); else next_start(p);
}

static void search(pnet_probe_t *p) {
    p->found = p->low_done = p->high_done = false;
    p->good = p->bad_run = p->late_run = 0;
    p->searches++;
}

static pnet_probe_result_t judge(pnet_probe_t *p, bool ok) {
    if (ok) p->ok[p->cur]++; else p->miss[p->cur]++;
    p->late_run = 0;
    if (pnet_probe_learned(p)) {
        if (ok) p->bad_run = 0;
        else if (++p->bad_run >= PNET_PROBE_LOST) search(p);   /* another Kickstart or CPU speed: begin again, here */
    } else if (ok) {
        p->bad_run = 0;
        if (++p->good >= PNET_PROBE_GOOD) {
            if (!p->found) { p->found = true; p->lo = p->hi = p->cur; }
            else if (p->cur > p->hi) p->hi = p->cur;
            else if (p->cur < p->lo) p->lo = p->cur;
            outwards(p);
        }
    } else if (!p->found) {
        next_start(p);
    } else if (++p->bad_run >= PNET_PROBE_BAD) trial_failed(p);
    return ok ? PNET_PROBE_OK : PNET_PROBE_MISS;
}

void pnet_probe_edge(pnet_probe_t *p, uint32_t now_us, int side) {
    /* Two edges read as the same level are a pulse shorter than the interrupt: any edge ends the stay. */
    if (p->high && p->frames && now_us - p->high_us >= PNET_PROBE_READ_US) {
        if (p->reads < UINT8_MAX) p->reads++;
        if (p->late) p->void_round = true;
    }
    p->late = p->frames = false;
    p->high = side != 0;
    p->high_us = now_us;
}

pnet_probe_result_t pnet_probe_left(pnet_probe_t *p, int away) {
    p->high = false;
    if (away == -1) return PNET_PROBE_NONE;            /* the status read on 76: the round goes on */
    const bool late = p->void_round, judged = !late && p->reads >= 2u;
    pnet_probe_refused(p);                             /* the third try is a round of its own */
    if (away < 0) return PNET_PROBE_NONE;              /* the Amiga was reset, or uses the drive as a disk */
    if (late) late_round(p);
    return judged ? judge(p, false) : PNET_PROBE_NONE;
}

pnet_probe_result_t pnet_probe_wrote(pnet_probe_t *p, bool acked) {
    const bool late = p->void_round, judged = !late && p->reads > 0u;
    const bool ok = acked && p->reads <= 2u;
    pnet_probe_refused(p);
    if (late) late_round(p);
    return judged ? judge(p, ok) : PNET_PROBE_NONE;
}

void pnet_probe_refused(pnet_probe_t *p) {
    p->void_round = false;
    p->reads = 0;
}
