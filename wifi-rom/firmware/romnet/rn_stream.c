// romnet's file channel: see rn_stream.h.
#include "rn_stream.h"

#include <string.h>

#define AFTER(a, b) ((int32_t)((a) - (b)) > 0)    // a past b (positions wrap at 2^32)
#define BIT(k) ((uint8_t)(1u << (k)))

static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static uint32_t get32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

static void fresh(rns_t *s) {   // a connection's positions, from 0
    s->t_una = s->t_nxt = s->t_end = s->peer_edge = 0;
    s->r_pos = s->r_read = s->fin_pos = 0;
    s->adv_edge = s->rmask + 1;
    s->fin_rcvd = s->fin_want = s->fin_sent = s->fin_acked = s->ack_owed = false;
}

void rns_init(rns_t *s, uint8_t *tbuf, uint32_t tcap, uint8_t *rbuf, uint32_t rcap, uint32_t rto) {
    memset(s, 0, sizeof *s);
    s->tbuf = tbuf; s->tmask = tcap - 1;
    s->rbuf = rbuf; s->rmask = rcap - 1;
    s->rto = rto;
    s->probe = rto;
    fresh(s);
}

void rns_listen(rns_t *s) { s->listening = true; s->ctl |= BIT(RN_STR_LISTEN); }
void rns_unlisten(rns_t *s) { s->listening = false; s->ctl &= (uint8_t)~BIT(RN_STR_LISTEN); }

void rns_connect(rns_t *s, uint16_t conn) {
    fresh(s);
    s->conn = conn;
    s->state = RNS_CONNECTING;
    s->ctl = BIT(RN_STR_CONNECT);
}

void rns_close(rns_t *s) { if (s->state == RNS_OPEN) s->fin_want = true; }

void rns_reset(rns_t *s) {
    if (s->state != RNS_CLOSED) { s->rst_conn = s->conn; s->ctl |= BIT(RN_STR_RESET); }
    s->ctl &= (uint8_t)~(BIT(RN_STR_CONNECT) | BIT(RN_STR_ACCEPT));
    s->state = RNS_CLOSED;
    fresh(s);
}

static uint32_t edge(const rns_t *s) { return s->r_read + s->rmask + 1; }

// Copies into and out of a ring (mask + 1 bytes) at position pos, in at most two pieces: memcpy, not a byte loop (option
// c, optimisation 1: three byte loops cost the A500+ ~3 ms a KB each). Never in a session: the caller's turn calls these
// before or after it, where a library call is allowed.
static void ring_in(uint8_t *ring, uint32_t mask, uint32_t pos, const uint8_t *src, uint32_t n) {
    uint32_t at = pos & mask, first = mask + 1 - at;
    if (first > n) first = n;
    memcpy(ring + at, src, first);
    if (n > first) memcpy(ring, src + first, n - first);
}
static void ring_out(const uint8_t *ring, uint32_t mask, uint32_t pos, uint8_t *dst, uint32_t n) {
    uint32_t at = pos & mask, first = mask + 1 - at;
    if (first > n) first = n;
    memcpy(dst, ring + at, first);
    if (n > first) memcpy(dst + first, ring, n - first);
}

int rns_input(rns_t *s, const uint8_t *f, size_t n, uint32_t now) {
    if (n < RN_STR_HDR || f[0] != RN_STR_TAG) return 0;
    uint8_t kind = f[1];
    uint16_t conn = (uint16_t)(f[2] << 8 | f[3]);
    uint32_t pos = get32(f + 4), ack = get32(f + 8), ed = get32(f + 12);
    int ev = 0;
    if (kind == RN_STR_LISTEN) return RNS_EV_LISTEN;
    if (kind == RN_STR_PROBE) { if (s->state == RNS_OPEN && conn == s->conn) s->ack_owed = true; return 0; }   // (lazy or not)
    if (kind == RN_STR_CONNECT) {
        if (!s->listening) { s->rst_conn = conn; s->ctl |= BIT(RN_STR_RESET); return 0; }   // refused: nobody listens
        if (s->state == RNS_OPEN && conn == s->conn) { s->ctl |= BIT(RN_STR_ACCEPT); return 0; }   // (said again)
        if (s->state == RNS_OPEN) ev |= RNS_EV_RESET;   // a new connection replaces the old (the board started over)
        fresh(s);
        s->conn = conn;
        s->state = RNS_OPEN;
        s->peer_edge = ed;
        s->t_prog = now;
        s->ctl = (uint8_t)((s->ctl & BIT(RN_STR_LISTEN)) | BIT(RN_STR_ACCEPT));
        return ev | RNS_EV_CONNECTED;
    }
    if (s->state == RNS_CLOSED || conn != s->conn) {   // another (an old) connection's: it is gone
        s->dropped++;
        if (kind != RN_STR_RESET) { s->rst_conn = conn; s->ctl |= BIT(RN_STR_RESET); }
        return 0;
    }
    if (kind == RN_STR_RESET) { s->state = RNS_CLOSED; fresh(s); return RNS_EV_RESET; }
    if (kind == RN_STR_ACCEPT) {
        if (s->state != RNS_CONNECTING) return 0;
        s->state = RNS_OPEN;
        s->t_prog = now;
        ev |= RNS_EV_CONNECTED;
    }
    if (s->state != RNS_OPEN) return ev;
    // what the other side has taken (FIN counts one past the data) and may take
    uint32_t top = s->t_end + (s->fin_sent ? 1u : 0u);
    if (AFTER(ack, s->t_una) && !AFTER(ack, top)) {
        if (AFTER(ack, s->t_end)) { s->fin_acked = true; ack = s->t_end; }
        s->t_una = ack;
        if (AFTER(s->t_una, s->t_nxt)) s->t_nxt = s->t_una;
        s->t_prog = now;
        ev |= RNS_EV_ACKED;
    }
    if (AFTER(ed, s->peer_edge)) { s->peer_edge = ed; s->t_prog = now; ev |= RNS_EV_ACKED; }
    if (kind == RN_STR_DATA) {
        uint32_t len = (uint32_t)(n - RN_STR_HDR);
        if (pos != s->r_pos || s->fin_rcvd) {   // a repeat (the sender went back), or past a gap: dropped, where we are said
            s->dropped++;
            s->ack_owed = true;
            return ev;
        }
        uint32_t room = edge(s) - s->r_pos, take = len < room ? len : room;
        ring_in(s->rbuf, s->rmask, s->r_pos, f + RN_STR_HDR, take);
        s->r_pos += take;
        if (take) ev |= RNS_EV_DATA;
        if (!s->lazy_ack || take < len) s->ack_owed = true;
    } else if (kind == RN_STR_FIN) {
        if (pos == s->r_pos && !s->fin_rcvd) { s->fin_rcvd = true; ev |= RNS_EV_FIN; }
        s->ack_owed = true;
    }
    return ev;
}

uint32_t rns_writable(const rns_t *s) {
    if (s->state != RNS_OPEN || s->fin_want) return 0;
    return s->tmask + 1 - (s->t_end - s->t_una);
}

uint32_t rns_write(rns_t *s, const uint8_t *src, uint32_t n) {
    uint32_t k = rns_writable(s);
    if (k > n) k = n;
    ring_in(s->tbuf, s->tmask, s->t_end, src, k);
    s->t_end += k;
    return k;
}

uint32_t rns_readable(const rns_t *s) { return s->r_pos - s->r_read; }

uint32_t rns_read(rns_t *s, uint8_t *dst, uint32_t n) {
    uint32_t k = rns_readable(s);
    if (k > n) k = n;
    ring_out(s->rbuf, s->rmask, s->r_read, dst, k);
    s->r_read += k;
    return k;
}

// The window opened by a quarter of the buffer since it was last said: an ACK carries it.
static bool window_due(const rns_t *s) { return s->state == RNS_OPEN && edge(s) - s->adv_edge >= (s->rmask + 1) >> 2; }
static bool data_due(const rns_t *s) { return s->state == RNS_OPEN && s->t_nxt != s->t_end && AFTER(s->peer_edge, s->t_nxt); }
static bool fin_due(const rns_t *s) { return s->state == RNS_OPEN && s->fin_want && !s->fin_sent && s->t_nxt == s->t_end; }

bool rns_pending(const rns_t *s) {
    return s->ctl || data_due(s) || fin_due(s) || (s->state == RNS_OPEN && s->ack_owed) || window_due(s);
}

static size_t head(rns_t *s, uint8_t *out, uint8_t kind, uint16_t conn, uint32_t pos) {
    out[0] = RN_STR_TAG; out[1] = kind; out[2] = (uint8_t)(conn >> 8); out[3] = (uint8_t)conn;
    put32(out + 4, pos);
    put32(out + 8, s->r_pos + (s->fin_rcvd ? 1u : 0u));
    put32(out + 12, edge(s));
    if (s->state == RNS_OPEN) { s->adv_edge = edge(s); s->ack_owed = false; }
    return RN_STR_HDR;
}

size_t rns_frame(rns_t *s, uint8_t *out, uint32_t now) {
    // No progress for rto ticks with something out: back to the first byte not acknowledged (and the FIN again)
    if (s->state == RNS_OPEN && (s->t_nxt != s->t_una || (s->fin_sent && !s->fin_acked)) && now - s->t_prog >= s->rto) {
        s->t_nxt = s->t_una;
        if (!s->fin_acked) s->fin_sent = false;
        s->t_prog = now;
        s->again++;
    }
    if (s->ctl & BIT(RN_STR_RESET)) { s->ctl &= (uint8_t)~BIT(RN_STR_RESET); return head(s, out, RN_STR_RESET, s->rst_conn, 0); }
    if (s->ctl & BIT(RN_STR_CONNECT)) { s->ctl &= (uint8_t)~BIT(RN_STR_CONNECT); return head(s, out, RN_STR_CONNECT, s->conn, 0); }
    if (s->ctl & BIT(RN_STR_ACCEPT)) { s->ctl &= (uint8_t)~BIT(RN_STR_ACCEPT); return head(s, out, RN_STR_ACCEPT, s->conn, 0); }
    if (s->ctl & BIT(RN_STR_LISTEN)) { s->ctl &= (uint8_t)~BIT(RN_STR_LISTEN); return head(s, out, RN_STR_LISTEN, 0, 0); }
    if (data_due(s)) {
        uint32_t len = s->t_end - s->t_nxt, w = s->peer_edge - s->t_nxt;
        if (len > w) len = w;
        if (len > RN_STR_MAXP) len = RN_STR_MAXP;
        if (s->t_una == s->t_nxt) s->t_prog = now;   // (the first out: the clock starts)
        size_t h = head(s, out, RN_STR_DATA, s->conn, s->t_nxt);
        ring_out(s->tbuf, s->tmask, s->t_nxt, out + h, len);
        s->t_nxt += len;
        return h + len;
    }
    // The window closed with data waiting, or all of it out unacknowledged, and nothing heard: the peer's update may have been lost (an UP dropped after its
    // UPOK); ask for it again, every probe ticks
    // (and with everything sent but not acknowledged: the lazy peer's update, not our data, is the likelier loss)
    if (s->state == RNS_OPEN && s->t_una != s->t_end && (s->t_nxt == s->t_end || !AFTER(s->peer_edge, s->t_nxt)) &&
        now - s->t_prog >= s->probe && now - s->t_probe >= s->probe) {
        s->t_probe = now;
        return head(s, out, RN_STR_PROBE, s->conn, s->t_nxt);
    }
    if (fin_due(s)) {
        if (s->t_una == s->t_end) s->t_prog = now;
        s->fin_sent = true;
        return head(s, out, RN_STR_FIN, s->conn, s->t_end);
    }
    if (s->state == RNS_OPEN && (s->ack_owed || window_due(s))) return head(s, out, RN_STR_ACK, s->conn, s->t_nxt);
    return 0;
}

void rns_unsent(rns_t *s, const uint8_t *f) {
    uint8_t kind = f[1];
    uint16_t conn = (uint16_t)(f[2] << 8 | f[3]);
    if (kind == RN_STR_RESET) { s->rst_conn = conn; s->ctl |= BIT(kind); return; }
    if (kind == RN_STR_LISTEN) { if (s->listening) s->ctl |= BIT(kind); return; }
    if (conn != s->conn || s->state == RNS_CLOSED) return;   // (that connection is gone)
    if (kind == RN_STR_CONNECT || kind == RN_STR_ACCEPT) s->ctl |= BIT(kind);
    else if (kind == RN_STR_DATA) { uint32_t pos = get32(f + 4); if (AFTER(s->t_nxt, pos) && !AFTER(s->t_una, pos)) s->t_nxt = pos; }
    else if (kind == RN_STR_FIN) { if (!s->fin_acked) s->fin_sent = false; }
    else if (kind == RN_STR_ACK) s->ack_owed = true;
}
