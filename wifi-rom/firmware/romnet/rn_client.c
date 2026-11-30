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

// The session clock: line() is 8 bits of a 64 us count, read often enough (every wait loop) to never wrap unseen.
static void clk(rn_client_t *c) {
    unsigned m = c->line(c);
    if (m > c->lines_max) c->lines_max = m;
    // back to a lower line: the frame turned over (its length: the last line seen + 1, 312 PAL until one has been seen;
    // an NTSC frame then counts a few lines long once, ending a budget a little early, never late)
    unsigned frame = c->lines_max >= 200 ? c->lines_max + 1 : 312;
    c->clk += m >= c->clk_last ? m - c->clk_last : m + frame - c->clk_last;
    c->clk_last = m;
}
static bool spent(rn_client_t *c) { clk(c); return c->budget_on && (int32_t)(c->clk - c->deadline) >= 0; }

// n ticks of the 64 us clock.
static void ticks(rn_client_t *c, unsigned n) {
    unsigned l = c->line(c);
    while (n) { unsigned m = c->line(c); if (m != l) { l = m; n--; clk(c); } }
}

static uint16_t status(rn_client_t *c) {
    uint16_t s = c->rd(c, c->ov + RN_OV_STATUS), k = c->rd(c, c->ov + RN_OV_CHECK);
    return (uint16_t)~k == s ? s : 0;
}

// STATUS until want or want2, for up to n ticks. What it read last.
static uint16_t poll_for(rn_client_t *c, uint16_t want, uint16_t want2, unsigned n) {
    unsigned l = c->line(c);
    for (;;) {
        uint16_t s = status(c);
        if (s == want || s == want2 || (want == RN_ST_UPCLEAR && s == RN_ST_UPCLEAR_DOWN)) { clk(c); return s; }
        unsigned m = c->line(c);
        if (m != l) {
            l = m; clk(c);
            if (!n--) return s;
            // The hard stop: 3 ms past a session's budget every wait ends (a session's Disable() stays bounded whatever
            // the adapter or the main board do; what it was waiting for counts as lost).
            if (c->budget_on && (int32_t)(c->clk - c->deadline) > RN_HARD_TICKS) return s;
            // ... and no wait past the session's hard end, the opening's included (bench 2026-11-30: 19.9 ms)
            if (c->hard_on && (int32_t)(c->clk - c->hard_end) >= 0) return s;
        }
    }
}

void rnc_knock(rn_client_t *c) {
    c->rd(c, KEYS[0]);
    c->rd(c, KEYS[1]);
}

bool rnc_open(rn_client_t *c) {
    if (c->knocked) {   // knocked and waited for by the caller, interrupts on (rnc_knock)
        c->knocked = false;
        ticks(c, 2);   // (the adapter through the OS's last reads before the unlock's first: ~128 us)
    } else {
        rnc_knock(c);
        ticks(c, (RN_KNOCK_WAIT_US + 63) / 64);
    }
    for (int i = 2; i < 8; i++) c->rd(c, KEYS[i]);
    uint16_t s = poll_for(c, RN_ST_OPEN, RN_ST_OPEN_KT, 100);
    if (s != RN_ST_OPEN && s != RN_ST_OPEN_KT) { c->nosession++; return false; }
    c->adapter_kt = s == RN_ST_OPEN_KT;   // (the adapter says whether the knock's wait may be with interrupts on)
    c->sessions++;
    return true;
}

// UPWAIT's answer is the adapter's at the moment it was said (it isn't updated when the main board's ack comes): said
// again every 16 ticks (1 ms), up to ~20 ms. True: no UP waits.
static bool upwait(rn_client_t *c) {
    // In a budgeted session (the driver's, with an adapter that keeps an UP past the LOCK) one look only: it says
    // whether a DOWN is coming; the UP needn't be waited for with interrupts off (bench 2026-11-30: UP sessions of 9 ms)
    for (int i = 0; i < (c->budget_on ? 1 : 19) && !(i >= 1 && spent(c)); i++) {   // (1 ms more at most once spent)
        c->rd(c, RN_SAY + RN_SAY_UPWAIT);
        uint16_t s = poll_for(c, RN_ST_UPCLEAR, RN_ST_UPCLEAR_DOWN, c->budget_on ? 2 : 16);
        // UPCLEAR_DOWN (bench 2026-11-30): no UP waits, but a DOWN is in or the main board holds one: more to come,
        // even if this session stops now (it would otherwise be refused late and the next turn come at the idle pace)
        if (s == RN_ST_UPCLEAR_DOWN) c->more_down = true;
        if (s == RN_ST_UPCLEAR || s == RN_ST_UPCLEAR_DOWN) return true;
    }
    return false;
}

void rnc_close(rn_client_t *c) {
    upwait(c);
    c->rd(c, RN_SAY + RN_SAY_LOCK);
    // the image's own word back (raw: status() would take it for no status and the wait would run its whole 3 ms); past
    // the budget, 8 lines at most (the adapter restores it at the LOCK read itself)
    unsigned l = c->line(c);
    for (unsigned n = c->budget_on && (int32_t)(c->clk - c->deadline) > 0 ? 8 : 50; c->rd(c, c->ov + RN_OV_STATUS) != c->image0;) {
        unsigned m = c->line(c);
        if (m != l) { l = m; if (!n--) break; }
    }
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

// A frame's words as they come from the window: its header (dseq, length) into w[0..1], its data straight into the
// caller's buffer (16-bit words: the 68000's byte order is the frame's, so no unpacking pass), its sum's two words into
// w[2..3]. at: the frame's word the piece starts at; *dw: data words (from the header, once read). The sum carried.
static uint32_t place(rn_client_t *c, uint32_t idx, unsigned at, unsigned k, uint16_t *data, unsigned *dw, uint32_t sum) {
    while (k) {
        unsigned m;
        uint16_t *dst;
        if (at < 2) { m = 2 - at; dst = c->w + at; }
        else if (at < 2 + *dw) { m = 2 + *dw - at; dst = data + (at - 2); }
        else { m = 2 + *dw + 2 - at; dst = c->w + 2 + (at - 2 - *dw); }
        if (m > k) m = k;
        if (!m) break;   // (past the frame: the caller's count says so)
        sum = (c->down_words ? c->down_words : down_c)(c, idx, dst, m, sum);
        idx += m; at += m; k -= m;
        if (at == 2) *dw = c->w[1] > RN_MTU ? 0 : (c->w[1] + 1u) / 2;   // (the header in: the data's length known)
    }
    return sum;
}

int rnc_down(rn_client_t *c, uint8_t *out, unsigned *len, bool nowait) {
    uint16_t s;
    uint16_t *data = (uint16_t *)(void *)out;   // (2-byte aligned: rn_client.h)
    // The piece that comes first: 0, or where a DOWN read in part stopped (the adapter held it: RN_HOLD_US)
    uint16_t first = (uint16_t)(RN_ST_DOWN | (c->dn_part ? c->dn_p : 0));
    if (nowait) {   // DOWNPOLL: none, one, or soon (the main board has one coming)
        // In a budgeted session (the driver's) "soon" is waited for a little, while the budget has room for a whole DOWN
        // after it: the next frame's POLL takes ~0.1 ms on the board (bench: 64 us a POLL), and a new session costs ~1 ms
        // of opening and closing plus the turn's wake and knock (option c, optimisation 3). Unbudgeted: up to 30 ms.
        clk(c);
        uint32_t w0 = c->clk;
        for (int i = 0;; i++) {
            c->rd(c, RN_SAY + RN_SAY_DOWNPOLL);
            s = poll_for(c, first, RN_ST_NODOWN, c->budget_on ? 2 : 16);
            if (s != RN_ST_DOWNSOON || i == RN_DOWN_WAIT_US / 1000 || spent(c)) break;
            // (bench 731bba27, summed over a 200 KB copy: half a frame a session, the next DOWN still on the link when
            // ~5 looks, 0.6 ms, gave up; a new session for it costs ~3 ms with the wake and the knock. So up to 2 ms.)
            if (c->budget_on && ((int32_t)(c->deadline - c->clk) < (int32_t)(4u * c->down_cost + 8u) || c->clk - w0 >= RN_SOON_TICKS)) break;
        }
        clk(c);
        c->t_soon += c->clk - w0;
    } else {
        c->rd(c, RN_SAY + RN_SAY_DOWNREQ);
        s = poll_for(c, first, RN_ST_NODOWN, (RN_DOWN_WAIT_US + 20000) / 64);
    }
    c->soon = s == RN_ST_DOWNSOON;   // (none yet, but the main board holds one: rnc_turn's more_down)
    if ((s & 0xff00) != RN_ST_DOWN) return s == RN_ST_NODOWN || s == RN_ST_DOWNSOON ? RNC_NONE : RNC_LOST;
    unsigned p = s & 0xff, dw = 0;
    uint32_t n = 0, total = 0xffffffffu, sum = 0;
    if (c->dn_part && p == c->dn_p) {   // the rest of it: what came before, back from w into this buffer
        clk(c);
        uint32_t t0 = c->clk;
        n = c->dn_n; total = c->dn_total; sum = c->dn_sum;
        dw = n >= 2 && c->w[1] <= RN_MTU ? (c->w[1] + 1u) / 2 : 0;
        for (unsigned i = 0; n > 2 && i < n - 2 && i < dw; i++) data[i] = c->w[4 + i];
        clk(c);
        c->t_place += c->clk - t0;
    } else if (p != 0) { c->dn_part = false; return RNC_LOST; }   // (not a piece we can take)
    c->dn_part = false;   // (a fresh one from piece 0: the main board sent it again, the held one went)
    for (unsigned first_p = p;; p++) {
        // The next piece comes within microseconds of its NEXT. In a budgeted session the wait for it ends with the
        // budget (8 ticks at least): bench 2026-11-30, a DOWN phase of 8.6 ms was one such wait run to its 50 ticks
        // past the budget (86 + 50 ticks from the opening); counted (INFO), the read stops there (RNC_LOST, as before).
        int32_t left = (int32_t)(c->deadline - c->clk);
        unsigned w = !c->budget_on ? 50 : left < 8 ? 8 : left > 50 ? 50 : (unsigned)left;
        if (p != first_p && poll_for(c, (uint16_t)(RN_ST_DOWN | (p & 0xff)), 0xffff, w) != (uint16_t)(RN_ST_DOWN | (p & 0xff))) {
            c->piece_late++;
            return RNC_LOST;
        }
        // Each piece, the first too, only if it fits the session's budget; else the rest next session from this piece
        // (the adapter holds it presented: RN_HOLD_US). What came so far is kept in w (the next session's buffer differs).
        if (c->budget_on && (spent(c) || (int32_t)(c->deadline - c->clk) < (int32_t)c->down_cost + 2)) {
            clk(c);
            uint32_t t0 = c->clk;
            for (unsigned i = 0; n > 2 && i < n - 2 && i < dw; i++) c->w[4 + i] = data[i];
            clk(c);
            c->t_place += c->clk - t0;
            c->dn_part = true; c->dn_p = (uint8_t)p; c->dn_n = n; c->dn_sum = sum; c->dn_total = total;
            return RNC_PARTIAL;
        }
        uint16_t k = c->rd(c, c->ov + RN_OV_COUNT);
        if (n + k > 2u + RN_MTU / 2u + 2u) return RNC_LOST;
        clk(c);
        uint32_t r0 = c->clk;
        sum = place(c, c->ov + RN_OV_DATA, (unsigned)n, k, data, &dw, sum);
        clk(c);
        c->t_rom += c->clk - r0;
        c->pieces++;
        if (k + RN_OV_DATA == c->ovn) {   // (a full piece says the pace, averaged in: shifts, no divide)
            uint32_t t = c->clk - r0;
            c->down_cost = (uint16_t)(((uint32_t)c->down_cost * 3u + (t > 400 ? 400 : t)) >> 2);
        }
        n += k;
        if (n >= 2) total = 2 + dw + 2;
        if (n >= total || c->w[1] > RN_MTU) break;
        c->rd(c, RN_SAY + RN_SAY_NEXT0 + (p & 1));
    }
    unsigned L = c->w[1];
    if (L > RN_MTU || n != total) { c->rd(c, RN_SAY + RN_SAY_DOWNBAD); c->downbad++; return RNC_BAD; }
    // the sum carried over every word: take the last two (the sum's own) back out (romnettest.c sum_drop_last2)
    uint16_t t1 = c->w[2], t2 = c->w[3];
    uint16_t a = (uint16_t)(sum - t1 - t2), b = (uint16_t)((sum >> 16) - 2u * a - 2u * t1 - t2);
    bool ok = ((uint32_t)b << 16 | a) == ((uint32_t)t1 << 16 | t2);
    c->rd(c, RN_SAY + (ok ? RN_SAY_DOWNOK : RN_SAY_DOWNBAD));
    if (!ok) { c->downbad++; return RNC_BAD; }
    uint8_t dseq = (uint8_t)c->w[0];
    if (c->have_dseq && dseq == c->last_dseq) { c->dups++; return RNC_DUP; }
    c->have_dseq = true;
    c->last_dseq = dseq;
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    for (unsigned i = 0; i < dw; i++) data[i] = (uint16_t)(data[i] >> 8 | data[i] << 8);   // (the host: its words, swapped)
#endif
    *len = L;
    c->downs++;
    return RNC_OK;
}

int rnc_turn(rn_client_t *c, uint8_t (*tx)[RN_MTU], const uint16_t *txlen, int ntx, bool *sent, uint8_t (*rx)[RN_MTU],
             uint16_t *rxlen, int rxmax, unsigned budget, int *ntried) {
    for (int i = 0; i < ntx; i++) sent[i] = false;
    *ntried = 0;
    c->budget_on = false;
    c->clk_last = c->line(c);
    uint32_t t0 = c->clk, t_open, t_up, t_down;
    c->hard_end = t0 + RN_SESSION_HARD;
    c->hard_on = budget != 0;
    if (!rnc_open(c)) {
        if (c->hard_on) { c->rd(c, RN_SAY + RN_SAY_LOCK); }   // (an OPEN cut off by the hard end: let the adapter go)
        c->hard_on = false;
        return -1;
    }
    clk(c);
    t_open = c->clk;
    c->deadline = c->clk + budget;
    // and the frame work ends early enough to close by the hard end (UPWAIT and LOCK: ~1 ms)
    if (c->hard_on && (int32_t)(c->hard_end - 16 - c->deadline) < 0) c->deadline = c->hard_end - 16;
    if (!c->up_cost) c->up_cost = 40;     // (until measured: the cycle counts' estimate)
    if (!c->down_cost) c->down_cost = 8;   // (a piece, until measured)
    c->budget_on = budget != 0;
    if (c->info) {   // who the driver is and how it runs (romnet_proto.h RN_SAY_INFO): the adapter keeps it for the board
        c->rd(c, RN_SAY + RN_SAY_INFO);
        c->rd(c, RN_WIN + RN_INFO_WORDS);   // (its word count first: romnet_proto.h)
        for (int i = 0; i < RN_INFO_WORDS; i++) c->rd(c, RN_WIN + c->info[i]);
        c->info = 0;
    }
    int nrx = 0;
    unsigned l;
    for (int i = 0; i < ntx; i++) {
        // (the first always goes: a turn sends at least one); another only if its words fit what is left (~len/16 + 4
        // ticks: the hot loop's 52 cycles a word, the handshakes)
        // this frame, at this machine's measured pace: cost x len / 576, as x len / 512 (no 32-bit divide in a session:
        // libnix's is utility.library, ROM; a little over, the safe side)
        // (twice the average for a later one: the copy's time varies with the bus, bench 2026-11-30, UPs 10.2 ms), and never
        // past the hard end less the close
        uint32_t need = (((uint32_t)(uint16_t)c->up_cost * (uint16_t)txlen[i] >> 9) << (i ? 1 : 0)) + 2;
        if (i && c->hard_on && (int32_t)(c->hard_end - 16 - c->clk) < (int32_t)need) break;
        if (i && (spent(c) || (c->budget_on && (int32_t)(c->deadline - c->clk) < (int32_t)need))) break;
        *ntried = i + 1;
        int u = RNC_BUSY;
        for (int t = 0; t < 40 && !(t && spent(c)); t++) {   // (bench 2026-11-30: BUSY retries ran a session to 22 ms)
            clk(c);
            uint32_t f0 = c->clk;
            u = rnc_up(c, tx[i], txlen[i]);
            if (u == RNC_OK) {
                clk(c);
                if (txlen[i] == RN_MTU) {   // (a full one says the pace, averaged in: shifts, no divide)
                    uint32_t full = c->clk - f0;
                    c->up_cost = (uint16_t)(((uint32_t)c->up_cost * 3u + (full > 400 ? 400 : full)) >> 2);
                }
                sent[i] = true;
                break;
            }
            if (u == RNC_LOST) break;
            // (the last UP on the link: a DOWN meanwhile, within the budget: bench 2026-11-30, this loop's DOWNs ran
            // the UP phase to 7 ms)
            if (u == RNC_BUSY && nrx < rxmax && !spent(c) && rnc_down(c, rx[nrx], &l, true) == RNC_OK) rxlen[nrx++] = (uint16_t)l;
        }
        if (!sent[i] && u == RNC_BUSY) { *ntried = i; break; }   // not taken for the budget: untried, next turn
    }
    // The UPs taken by the main board before the DOWNs: its POLL that acks them says how many frames it holds by then,
    // the replies it makes at once among them (a ping of the gateway), so DOWNPOLL waits for those ("soon") and they
    // come in this session, not the next turn's (bench 2026-11-30: the reply refused at the LOCK, 31 ms a ping).
    clk(c);
    t_up = c->clk;
    if (ntx && !spent(c) && !c->budget_on) upwait(c);   // (budgeted: the close's look is the one; else before the DOWNs)
    int last = RNC_NONE;
    // (one DOWNPOLL always: a reply waiting); another only if a DOWN fits what is left, at this machine's pace
    // (the budget is the session's, across its phases: none of the DOWN phase once it is spent; bench 2026-11-30, UPs 7.0
    // ms and DOWNs 6.7 ms in one session)
    for (int t = 0; nrx < rxmax && t < 32 && !spent(c) && !(t && c->budget_on && (int32_t)(c->deadline - c->clk) < (int32_t)c->down_cost + 4); t++) {
        int d = last = rnc_down(c, rx[nrx], &l, true);
        if (d == RNC_OK) rxlen[nrx++] = (uint16_t)l;
        else if (d != RNC_DUP) break;   // (RNC_PARTIAL: the rest next session)
    }
    // Stopped by the budget (or the room) while frames kept coming: more are likely waiting. The caller turns again
    // soon, not at the next VBL (model 2026-11-30: two DOWNs a session, then a VBL's wait: 55 KB/s).
    c->more_down = last == RNC_OK || last == RNC_DUP || last == RNC_PARTIAL || (last == RNC_NONE && c->soon);
    clk(c);
    t_down = c->clk;
    rnc_close(c);   // (its UPWAIT may say a DOWN came meanwhile: more_down)
    clk(c);
    uint32_t all = c->clk - t0;
    if (all > c->worst[0]) {   // the longest session, by phase (INFO)
        c->worst[0] = (uint16_t)all; c->worst[1] = (uint16_t)(t_open - t0); c->worst[2] = (uint16_t)(t_up - t_open);
        c->worst[3] = (uint16_t)(t_down - t_up); c->worst[4] = (uint16_t)(c->clk - t_down);
    }
    c->budget_on = false;
    c->hard_on = false;
    return nrx;
}
