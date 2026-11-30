// romnet's Amiga side: see rn_client.h.
#include "rn_client.h"

static const uint32_t KEYS[8] = {RN_K0, RN_K1, RN_K2, RN_K3, RN_K4, RN_K5, RN_K6, RN_K7};

static unsigned ov_word(void *ctx, unsigned long i) { rn_client_t *c = ctx; return c->rd(c, (uint32_t)i); }

bool rnc_init(rn_client_t *c, bool is256) {
    c->ov = (uint32_t)rn_overlay(ov_word, c, is256, &c->ovn);
    if (!c->ov) return false;
    c->image0 = c->rd(c, c->ov + RN_OV_STATUS);
    return true;
}

// n ticks of the 64 us clock.
static void ticks(rn_client_t *c, unsigned n) {
    unsigned l = c->line(c) & 0xff;
    while (n) { unsigned m = c->line(c) & 0xff; if (m != l) { l = m; n--; } }
}

static uint16_t status(rn_client_t *c) {
    uint16_t s = c->rd(c, c->ov + RN_OV_STATUS), k = c->rd(c, c->ov + RN_OV_CHECK);
    return (uint16_t)~k == s ? s : 0;
}

// STATUS until want or want2, for up to n ticks. What it read last.
static uint16_t poll_for(rn_client_t *c, uint16_t want, uint16_t want2, unsigned n) {
    unsigned l = c->line(c) & 0xff;
    for (;;) {
        uint16_t s = status(c);
        if (s == want || s == want2) return s;
        unsigned m = c->line(c) & 0xff;
        if (m != l) { l = m; if (!n--) return s; }
    }
}

bool rnc_open(rn_client_t *c) {
    c->rd(c, KEYS[0]);
    c->rd(c, KEYS[1]);
    ticks(c, (RN_KNOCK_WAIT_US + 63) / 64);
    for (int i = 2; i < 8; i++) c->rd(c, KEYS[i]);
    if (poll_for(c, RN_ST_OPEN, RN_ST_OPEN, 100) != RN_ST_OPEN) { c->nosession++; return false; }
    c->sessions++;
    return true;
}

void rnc_close(rn_client_t *c) {
    c->rd(c, RN_SAY + RN_SAY_UPWAIT);
    poll_for(c, RN_ST_UPCLEAR, RN_ST_UPCLEAR, 300);
    c->rd(c, RN_SAY + RN_SAY_LOCK);
    poll_for(c, c->image0, c->image0, 50);
}

static uint32_t up_c(rn_client_t *c, const uint16_t *w, unsigned n, uint32_t s) {
    for (unsigned i = 0; i < n; i++) { s = rn_sum_step(s, w[i]); c->rd(c, RN_WIN + w[i]); }
    return s;
}
static uint32_t down_c(rn_client_t *c, uint32_t idx, uint16_t *dst, unsigned n, uint32_t s) {
    for (unsigned i = 0; i < n; i++) { uint16_t v = c->rd(c, idx + i); dst[i] = v; s = rn_sum_step(s, v); }
    return s;
}

int rnc_up(rn_client_t *c, const uint8_t *d, unsigned len) {
    if (len > RN_MTU) return RNC_BAD;
    c->rd(c, RN_SAY + RN_SAY_UPREQ);
    uint16_t s = poll_for(c, RN_ST_UPGO, RN_ST_BUSY, 100);
    if (s == RN_ST_BUSY) { c->busy++; return RNC_BUSY; }
    if (s != RN_ST_UPGO) return RNC_LOST;
    uint16_t *w = c->w;   // (the frame's words: built here, in RAM)
    unsigned D = (len + 1) / 2;
    w[0] = c->useq;
    w[1] = (uint16_t)len;
    for (unsigned i = 0; i < D; i++) w[2 + i] = (uint16_t)(d[2 * i] << 8 | (2 * i + 1 < len ? d[2 * i + 1] : 0));
    uint32_t sum = (c->up_words ? c->up_words : up_c)(c, w, 2 + D, 0);
    c->rd(c, RN_WIN + (sum >> 16));
    c->rd(c, RN_WIN + (sum & 0xffff));
    c->rd(c, RN_SAY + RN_SAY_UPEND);
    uint8_t seq = c->useq;
    s = poll_for(c, (uint16_t)(RN_ST_UPOK | seq), (uint16_t)(RN_ST_UPBAD | seq), 100);
    if (s == (RN_ST_UPOK | seq)) { c->useq++; c->ups++; return RNC_OK; }
    if (s == (RN_ST_UPBAD | seq)) { c->upbad++; return RNC_BAD; }
    return RNC_LOST;
}

int rnc_down(rn_client_t *c, uint8_t *out, unsigned *len, bool nowait) {
    c->rd(c, RN_SAY + (nowait ? RN_SAY_DOWNPOLL : RN_SAY_DOWNREQ));
    uint16_t s = poll_for(c, RN_ST_DOWN, RN_ST_NODOWN, nowait ? 20 : (RN_DOWN_WAIT_US + 20000) / 64);
    if (s != RN_ST_DOWN) return s == RN_ST_NODOWN ? RNC_NONE : RNC_LOST;
    uint32_t n = 0, total = 0xffffffffu, sum = 0;
    for (unsigned p = 0;; p++) {
        if (p && poll_for(c, (uint16_t)(RN_ST_DOWN | (p & 0xff)), 0xffff, 50) != (uint16_t)(RN_ST_DOWN | (p & 0xff))) return RNC_LOST;
        uint16_t k = c->rd(c, c->ov + RN_OV_COUNT);
        if (n + k > sizeof c->w / 2) return RNC_LOST;
        sum = (c->down_words ? c->down_words : down_c)(c, c->ov + RN_OV_DATA, c->w + n, k, sum);
        n += k;
        if (n >= 2) total = 2 + (c->w[1] + 1u) / 2 + 2;
        if (n >= total || c->w[1] > RN_MTU) break;
        c->rd(c, RN_SAY + RN_SAY_NEXT0 + (p & 1));
    }
    unsigned L = c->w[1], D = (L + 1) / 2;
    if (L > RN_MTU || n != total) { c->rd(c, RN_SAY + RN_SAY_DOWNBAD); c->downbad++; return RNC_BAD; }
    // the sum carried over every word: take the last two (the sum's own) back out (romnettest.c sum_drop_last2)
    uint16_t t1 = c->w[2 + D], t2 = c->w[3 + D];
    uint16_t a = (uint16_t)(sum - t1 - t2), b = (uint16_t)((sum >> 16) - 2u * a - 2u * t1 - t2);
    bool ok = ((uint32_t)b << 16 | a) == ((uint32_t)t1 << 16 | t2);
    c->rd(c, RN_SAY + (ok ? RN_SAY_DOWNOK : RN_SAY_DOWNBAD));
    if (!ok) { c->downbad++; return RNC_BAD; }
    uint8_t dseq = (uint8_t)c->w[0];
    if (c->have_dseq && dseq == c->last_dseq) { c->dups++; return RNC_DUP; }
    c->have_dseq = true;
    c->last_dseq = dseq;
    for (unsigned i = 0; i < L; i++) out[i] = (uint8_t)(i & 1 ? c->w[2 + i / 2] : c->w[2 + i / 2] >> 8);
    *len = L;
    c->downs++;
    return RNC_OK;
}
