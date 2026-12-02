// Transfer over romnet's file channel, the board's side: see rom_stream.h.
#include "rom_stream.h"
#include "rom_psram.h"

#include <string.h>

static void lock(rom_stream_t *r) { if (r->lock) r->lock(); }
static void unlock(rom_stream_t *r) { if (r->unlock) r->unlock(); }

void rs_init(rom_stream_t *r, uint8_t *ring, int ring_bytes, uint32_t (*now)(void), void (*lk)(void), void (*ul)(void)) {
    memset(r, 0, sizeof *r);
    rns_init(&r->s, r->tbuf, RS_TBUF, r->rbuf, RS_RBUF, RS_RTO_MS);
    r->s.probe = RS_PROBE_MS;
    rr_init(&r->ring, ring, ring_bytes);
    r->now = now; r->lock = lk; r->unlock = ul;
    r->next_conn = (uint16_t)(now() | 1u);
}

bool rs_listener(rom_stream_t *r) {
    lock(r);
    // (signed: heard_ms is now | 1, a ms ahead of an even now, whose unsigned difference wrapped: no listener that ms)
    bool yes = r->heard_ms && (int32_t)(r->now() - r->heard_ms) < (int32_t)RS_LISTEN_MS;
    unlock(r);
    return yes;
}

// What came from the Amiga, out of the stream's buffer into the line ring (or an upload's raw section), as far as the
// ring has room: the stream's window opens by what is taken (its backpressure, as lwIP's window for amiga_tcp.c).
static void drain(rom_stream_t *r) {
    static ROM_PSRAM_COMBO("rsb") uint8_t b[512];
    while (rns_readable(&r->s)) {
        uint32_t k = rns_readable(&r->s), free = (uint32_t)(r->ring.size - 1 - rr_used(&r->ring));
        if (k > sizeof b) k = sizeof b;
        if (!r->raw && k > free) k = free;   // (raw bytes go to the upload ring: its credit paces them)
        if (!r->ring.buf || !k) break;
        rns_read(&r->s, b, k);
        uint32_t ack = 0;
        as_raw_t *w = r->raw;
        if (rr_feed(&r->ring, &w, b, (int)k, &ack) < 0) { r->failed = true; rns_reset(&r->s); w = NULL; }
        r->raw = w;
        if (r->failed) break;
    }
}

void rs_up(rom_stream_t *r, const uint8_t *f, size_t n) {
    lock(r);
    uint32_t now = r->now();
    bool connecting = r->s.state == RNS_CONNECTING;
    int ev = rns_input(&r->s, f, n, now);
    if (ev & RNS_EV_LISTEN) r->heard_ms = now | 1u;
    if (ev & RNS_EV_RESET) {
        r->failed = true;
        if (connecting) { r->refused = true; r->heard_ms = 0; }   // nobody listens after all: TCP next (rs_dual_ops)
    }
    if (n > RN_STR_HDR && f[1] == RN_STR_DATA) r->bytes_up += (uint32_t)(n - RN_STR_HDR);
    r->frames_up++;
    drain(r);
    unlock(r);
}

size_t rs_down(rom_stream_t *r, uint8_t *out) {
    lock(r);
    uint32_t now = r->now();
    if (r->s.state == RNS_CONNECTING && now - r->conn_ms > RS_CONNECT_MS) {   // no ACCEPT: an older driver, or none
        rns_reset(&r->s);
        r->failed = true;
        r->heard_ms = 0;
    }
    size_t n = rns_frame(&r->s, out, now);
    if (n) { r->frames_down++; if (out[1] == RN_STR_DATA) r->bytes_down += (uint32_t)(n - RN_STR_HDR); }
    unlock(r);
    return n;
}

bool rs_pending(rom_stream_t *r) {
    lock(r);
    bool p = rns_pending(&r->s);
    unlock(r);
    return p;
}

// ---- amiga_send.c's socket ops

static int s_connect(void *ctx, uint32_t ip, uint16_t port) {
    (void)ip; (void)port;   // (the stream has one peer, Transfer's listener on the Amiga's end of the link)
    rom_stream_t *r = ctx;
    if (!rs_listener(r)) return -1;
    lock(r);
    rns_connect(&r->s, r->next_conn++);
    r->conn_ms = r->now();
    r->failed = r->refused = false;
    (void)rr_drain(&r->ring);
    r->raw = NULL;
    unlock(r);
    return 0;
}

static int s_state(void *ctx) {
    rom_stream_t *r = ctx;
    lock(r);
    int st = r->refused ? AS_SOCK_REFUSED
           : r->failed ? AS_SOCK_CLOSED
           : r->s.state == RNS_CONNECTING ? AS_SOCK_CONNECTING
           : r->s.state == RNS_OPEN && !r->s.fin_rcvd ? AS_SOCK_OPEN
           : AS_SOCK_CLOSED;
    unlock(r);
    return st;
}

static int s_send(void *ctx, const uint8_t *b, int n) {
    rom_stream_t *r = ctx;
    lock(r);
    int k = r->failed || r->s.state != RNS_OPEN ? -1 : (int)rns_write(&r->s, b, (uint32_t)n);
    unlock(r);
    return k;
}

static int s_recv_line(void *ctx, char *out, int cap) {
    rom_stream_t *r = ctx;
    lock(r);
    drain(r);
    int ack = 0;
    int got = rr_take_line(&r->ring, out, cap, &ack);
    if (got == 0 && (r->failed || r->s.state != RNS_OPEN || (r->s.fin_rcvd && !rns_readable(&r->s)))) got = -1;
    unlock(r);
    return got;
}

static void s_close(void *ctx) {
    rom_stream_t *r = ctx;
    lock(r);
    if (r->s.state == RNS_OPEN) rns_close(&r->s);   // (its FIN goes after what was written)
    else if (r->s.state == RNS_CONNECTING) rns_reset(&r->s);
    r->failed = true;
    (void)rr_drain(&r->ring);
    r->raw = NULL;
    unlock(r);
}

static void s_raw_arm(void *ctx, as_raw_t *w) {
    rom_stream_t *r = ctx;
    lock(r);
    r->raw = (w && w->got < w->total) ? w : NULL;   // (as amiga_tcp.c: an empty section is never armed)
    unlock(r);
}

void rs_sock_ops(rom_stream_t *r, as_ops_t *ops) {
    ops->ctx = r;
    ops->connect = s_connect;
    ops->sock_state = s_state;
    ops->send = s_send;
    ops->recv_line = s_recv_line;
    ops->close = s_close;
    ops->raw_arm = s_raw_arm;
}

// ---- the stream, or TCP

static int d_connect(void *ctx, uint32_t ip, uint16_t port) {
    rs_dual_t *d = ctx;
    d->tcp.close(d->tcp.ctx);
    d->on_stream = rs_listener(d->rs);
    return d->on_stream ? s_connect(d->rs, ip, port) : d->tcp.connect(d->tcp.ctx, ip, port);
}
static int d_state(void *ctx) { rs_dual_t *d = ctx; return d->on_stream ? s_state(d->rs) : d->tcp.sock_state(d->tcp.ctx); }
static int d_send(void *ctx, const uint8_t *b, int n) { rs_dual_t *d = ctx; return d->on_stream ? s_send(d->rs, b, n) : d->tcp.send(d->tcp.ctx, b, n); }
static int d_recv_line(void *ctx, char *out, int cap) {
    rs_dual_t *d = ctx;
    return d->on_stream ? s_recv_line(d->rs, out, cap) : d->tcp.recv_line(d->tcp.ctx, out, cap);
}
static void d_close(void *ctx) { rs_dual_t *d = ctx; if (d->on_stream) s_close(d->rs); else d->tcp.close(d->tcp.ctx); }
// On the file channel the board checks each file's CRC-32 itself and Transfer (2.16) skips its own (amiga_send.c)
static int d_board_checks(void *ctx) { rs_dual_t *d = ctx; return d->on_stream; }
static void d_raw_arm(void *ctx, as_raw_t *w) { rs_dual_t *d = ctx; if (d->on_stream) s_raw_arm(d->rs, w); else d->tcp.raw_arm(d->tcp.ctx, w); }

bool rs_move_to_stream(rs_dual_t *d, char rx) {
    if (d->moving) {
        if (rx != 'c') d->moving = false;   // let go: the next connect (d_connect) takes the stream
        return d->moving;
    }
    if (d->on_stream || rx != 'c' || !rs_listener(d->rs)) return false;
    uint32_t now = d->rs->now();
    if (d->moved_ms && (int32_t)(now - d->moved_ms) < (int32_t)RS_MOVE_MS) return false;
    d->moving = true;
    d->moved_ms = now | 1u;
    return true;
}

void rs_dual_ops(rs_dual_t *d, rom_stream_t *rs, const as_ops_t *tcp, as_ops_t *ops) {
    d->rs = rs;
    d->tcp = *tcp;
    d->on_stream = false;
    d->moving = false;
    d->moved_ms = 0;
    *ops = *tcp;   // (the HTTPS half and the clock stay as given)
    ops->ctx = d;
    ops->connect = d_connect;
    ops->sock_state = d_state;
    ops->send = d_send;
    ops->recv_line = d_recv_line;
    ops->close = d_close;
    ops->raw_arm = d_raw_arm;
    ops->board_checks = d_board_checks;
}
