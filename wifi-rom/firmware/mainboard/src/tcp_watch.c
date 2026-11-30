// The board's TCP to the Amiga, as the link sees it: see tcp_watch.h.
#include "tcp_watch.h"

#include <string.h>

static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
#define LT(a, b) ((int32_t)((a) - (b)) < 0)
#define LEQ(a, b) ((int32_t)((a) - (b)) <= 0)

// The TCP header of an IPv4 datagram: its offset, and the payload's length. False: not TCP, or cut short.
static bool tcp_of(const uint8_t *ip, size_t n, size_t *th, uint32_t *len) {
    if (n < 40 || ip[0] >> 4 != 4 || ip[9] != 6) return false;
    size_t hl = (size_t)(ip[0] & 15) * 4, tot = be16(ip + 2);
    if (tot > n || hl < 20 || tot < hl + 20) return false;
    size_t doff = (size_t)(ip[hl + 12] >> 4) * 4;
    if (doff < 20 || tot < hl + doff) return false;
    *th = hl;
    *len = (uint32_t)(tot - hl - doff);
    return true;
}

void tw_reset(tcp_watch_t *w) { memset(w, 0, sizeof *w); w->n.wnd_min = 0xffff; }

#define MSS 536u   // (romnet's: RN_MTU 576 less the headers)

// Time since the last event, in the state it was in: held back by the Amiga's window?
static void elapse(tcp_watch_t *w, uint32_t ms) {
    if (w->on && w->hi != w->una && w->hi - w->una + MSS > w->wnd) w->n.rwnd_ms += ms - w->t_ev;
    w->t_ev = ms;
}

static void start(tcp_watch_t *w, uint16_t sp, uint16_t dp, uint32_t seq, uint32_t ms) {
    tw_counts_t keep = w->n;
    tw_reset(w);
    w->n = keep;
    w->on = true;
    w->sport = sp;
    w->dport = dp;
    w->hi = w->una = seq;
    w->idle = true;
    w->t_idle = w->t_progress = w->t_ev = ms;
    w->wnd = 0xffff;
}

void tw_down(tcp_watch_t *w, const uint8_t *ip, size_t n, uint32_t ms, bool queued) {
    size_t h;
    uint32_t len;
    if (!tcp_of(ip, n, &h, &len)) return;
    const uint8_t *t = ip + h;
    uint16_t sp = be16(t), dp = be16(t + 2);
    uint32_t seq = be32(t + 4);
    if (t[13] & 0x02) { start(w, sp, dp, seq + 1, ms); return; }   // SYN: a new connection
    if (!len) return;
    if (!w->on || sp != w->sport || dp != w->dport) start(w, sp, dp, seq, ms);   // (one seen mid-way)
    elapse(w, ms);
    w->n.segs++;
    w->n.bytes += len;
    if (!queued) w->n.ring_lost++;
    uint32_t end = seq + len;
    if (LEQ(end, w->hi)) {   // sent before: a retransmission
        w->n.again++;
        w->n.again_bytes += len;
        if (!(w->rec && LEQ(end, w->rec_hi))) {   // a new episode (a go-back-N's later segments belong to it)
            w->rec = true;
            w->rec_hi = w->hi;
            if (w->dup_run >= 3) w->n.fast++;
            else {
                w->n.rto++;
                w->n.rto_wait_ms += ms - w->t_progress;
                w->check = true;
                w->chk_end = end;
                w->chk_dups = w->dup_run;
            }
        }
        if (w->timing && LEQ(seq, w->rt_end) && LT(w->rt_end - 1, end)) w->timing = false;   // (resent: no sample, Karn)
        return;
    }
    if (w->idle) { w->n.idle_ms += ms - w->t_idle; w->idle = false; w->t_progress = ms; }
    if (!w->timing) { w->timing = true; w->rt_end = end; w->t_rt = ms; }
    w->hi = end;
}

void tw_up(tcp_watch_t *w, const uint8_t *ip, size_t n, uint32_t ms) {
    size_t h;
    uint32_t len;
    if (!w->on || !tcp_of(ip, n, &h, &len)) return;
    const uint8_t *t = ip + h;
    if (be16(t) != w->dport || be16(t + 2) != w->sport || !(t[13] & 0x10)) return;
    uint32_t ack = be32(t + 8), win = be16(t + 14);
    elapse(w, ms);
    w->n.acks++;
    if (win < w->n.wnd_min) w->n.wnd_min = win;
    if (LT(w->una, ack) && LEQ(ack, w->hi)) {   // new data acked
        uint32_t gap = ms - w->t_progress;
        if (gap > w->n.gap_max_ms) w->n.gap_max_ms = gap;
        if (w->check) {   // the RTO's verdict: what this first ACK after it says the Amiga had
            if (!w->chk_dups) { if (LT(w->chk_end, ack)) w->n.rto_spurious++; else w->n.rto_tail++; }
            w->check = false;
        }
        if (w->timing && LEQ(w->rt_end, ack)) {
            uint32_t r = ms - w->t_rt;
            if (r > w->n.rtt_max_ms) w->n.rtt_max_ms = r;
            w->n.rtt_sum_ms += r;
            w->n.rtt_n++;
            w->timing = false;
        }
        w->una = ack;
        w->dup_run = 0;
        w->t_progress = ms;
        if (w->rec && LEQ(w->rec_hi, ack)) w->rec = false;
        if (ack == w->hi) { w->idle = true; w->t_idle = ms; }
    } else if (ack == w->una && !len && win == w->wnd && LT(w->una, w->hi)) {
        w->n.dupacks++;
        if (w->dup_run < 255) w->dup_run++;
    }
    w->wnd = win;
}

void tw_mark(tcp_watch_t *w, uint32_t ms) {
    if (w->idle) w->t_idle = ms;
    w->n.gap_max_ms = w->n.rtt_max_ms = 0;   // (the maxima and the minimum are the file's)
    w->n.wnd_min = 0xffff;
}

void tw_diff(const tw_counts_t *a, const tw_counts_t *b, tw_counts_t *d) {
    enum { N = sizeof(tw_counts_t) / sizeof(uint32_t) };
    uint32_t va[N], vb[N];
    memcpy(va, a, sizeof va);
    memcpy(vb, b, sizeof vb);
    for (int i = 0; i < N; i++) va[i] = vb[i] - va[i];
    memcpy(d, va, sizeof va);
    d->gap_max_ms = b->gap_max_ms;   // (the maxima and the minimum: since tw_mark)
    d->rtt_max_ms = b->rtt_max_ms;
    d->wnd_min = b->wnd_min;
}
