#include "pnet_probe.h"
#include <string.h>

void pnet_probe_init(pnet_probe_t *p) {
    memset(p, 0, sizeof *p);
    p->cur = p->used = p->next = PNET_PROBE_START;
    p->learn = PNET_PROBE_LEARN;
}

uint32_t pnet_probe_us(unsigned k) { return PNET_PROBE_FIRST_US + k * PNET_PROBE_STEP_US; }

/* The share of good reads at k, 0..100, a start with no reads yet counting as bad. */
static unsigned rate(const pnet_probe_t *p, unsigned k) {
    const unsigned n = (unsigned)p->ok[k] + p->miss[k];
    return n ? 100u * p->ok[k] / n : 0u;
}

/* The middle of the run of good starts around the best one. */
static void recentre(pnet_probe_t *p) {
    unsigned best = p->cur;
    for (unsigned k = 0; k < PNET_PROBE_N; k++)
        if (rate(p, k) > rate(p, best)) best = k;
    if (rate(p, best) < 50u) return;
    const unsigned need = rate(p, best) > 10u ? rate(p, best) - 10u : 0u;
    unsigned lo = best, hi = best;
    while (lo > 0u && p->ok[lo - 1u] && rate(p, lo - 1u) >= need) lo--;
    while (hi + 1u < PNET_PROBE_N && p->ok[hi + 1u] && rate(p, hi + 1u) >= need) hi++;
    p->cur = (uint8_t)((lo + hi) / 2u);
}

/* The order a search tries the starts in: outwards from the first guess, 0, -1, +1, -2, +2, ... */
static unsigned sweep_at(unsigned i) {
    for (unsigned d = 0; d <= 2u * PNET_PROBE_N; d++) {
        const int k = (int)PNET_PROBE_START + ((d & 1u) ? -(int)((d + 1u) / 2u) : (int)(d / 2u));
        if (k < 0 || k >= (int)PNET_PROBE_N) continue;
        if (i-- == 0u) return (unsigned)k;
    }
    return PNET_PROBE_START;
}

/* Which start the next header read gets. Decided when a result comes in, not when a stream starts: the ROM blips
 * SIDE more than once per read, and each blip may start the stream again. */
static void plan(pnet_probe_t *p) {
    p->next = p->cur;
    if (p->searching) {
        p->next = (uint8_t)sweep_at(p->sweep);
        p->sweep = (uint8_t)((p->sweep + 1u) % PNET_PROBE_N);
    } else if (!p->missed && ++p->turn >= (p->learn ? 2u : PNET_PROBE_EXPLORE)) {
        p->turn = 0;
        if (p->learn) p->learn--;
        p->look = (uint8_t)((p->look + 1u) % PNET_PROBE_N);
        p->next = p->look;
    }
}

uint32_t pnet_probe_begin(pnet_probe_t *p, bool frames) {
    p->frames = frames;
    p->judged = frames && !p->payload_next && !p->third;
    p->used = frames && !p->payload_next ? p->next : p->cur;
    return pnet_probe_us(p->used);
}

void pnet_probe_void(pnet_probe_t *p) { p->judged = false; }

static pnet_probe_result_t judge(pnet_probe_t *p, bool ok) {
    /* Judged or not (its start was late), a header that was read and announces frames is followed by the payload. */
    if (ok && !p->third && p->frames) p->payload_next = true;
    p->ended = p->seek = p->third = false;
    if (!p->judged) return PNET_PROBE_NONE;
    p->judged = false;
    p->missed = !ok;
    const unsigned k = p->used;
    if (ok) { p->ok[k]++; p->n_ok++; } else { p->miss[k]++; p->n_miss++; }
    if (p->ok[k] >= 32u || p->miss[k] >= 32u) { p->ok[k] /= 2u; p->miss[k] /= 2u; }
    if (ok) {
        if (p->searching) { p->searching = false; p->cur = (uint8_t)k; }
        if (k == p->cur) p->bad_run = 0;
        recentre(p);
        plan(p);
        return PNET_PROBE_OK;
    }
    if (!p->searching && k == p->cur && ++p->bad_run >= PNET_PROBE_LOST) {
        /* What worked no longer does (another Kickstart, a faster CPU): what was learned is about the old one. */
        memset(p->ok, 0, sizeof p->ok);
        memset(p->miss, 0, sizeof p->miss);
        p->searching = true;
        p->sweep = 0;
        p->bad_run = 0;
        p->turn = 0;
        p->learn = PNET_PROBE_LEARN;
        p->searches++;
    }
    plan(p);
    return PNET_PROBE_MISS;
}

pnet_probe_result_t pnet_probe_edge(pnet_probe_t *p, uint32_t now_us, int side) {
    pnet_probe_result_t r = PNET_PROBE_NONE;
    const uint32_t stay = p->high ? now_us - p->high_us : 0u;
    if (side) {
        if (p->seek) r = judge(p, true);                          /* the next operation, and the head never stepped */
        if (stay >= PNET_PROBE_READ_US) p->ended = true;          /* the 0 between was too short to see */
        p->high = true;
        p->high_us = now_us;
        return r;
    }
    /* A 0 after a 0: the 1 between was too short to see, so it was a seek's. */
    if (p->ended && stay < PNET_PROBE_HOLD_US) {
        p->seek = true;
        p->low_us = now_us;
        if (stay > p->seek_max) p->seek_max = stay;
    } else if (stay >= PNET_PROBE_READ_US) p->ended = true;
    p->high = false;
    return r;
}

pnet_probe_result_t pnet_probe_tick(pnet_probe_t *p, uint32_t now_us) {
    if (!p->ended) return PNET_PROBE_NONE;
    if (p->seek) return now_us - p->low_us >= PNET_PROBE_SETTLE_US ? judge(p, true) : PNET_PROBE_NONE;
    return p->high && now_us - p->high_us >= PNET_PROBE_HOLD_US ? judge(p, false) : PNET_PROBE_NONE;
}

pnet_probe_result_t pnet_probe_left(pnet_probe_t *p) {
    const bool ended = p->ended;
    p->high = false;
    p->payload_next = false;
    const pnet_probe_result_t r = ended ? judge(p, false) : PNET_PROBE_NONE;
    p->judged = false;
    p->third = true;
    return r;
}

void pnet_probe_wrote(pnet_probe_t *p) { p->payload_next = p->third = false; }
