// Transfer over romnet: see rom_xfer.h. Device-only: every decision is amiga_send.c's (host-tested in wifi-floppy) or
// rom_xfer_ops.c's (test/test_xfer.c); this file holds the buffers, the key and the inputs.
#include "rom_xfer.h"
#include "rom_psram.h"

#include <stdio.h>
#include <string.h>
#include "amiga_send.h"
#include "amiga_tcp.h"
#include "hardware/psram.h"
#include "key_store.h"
#include "pico/rand.h"
#include "pico/time.h"
#include "rom_xfer_ops.h"
#include "rom_console.h"
#include "net_nat.h"   // RN_NAT_AMIGA
#include "romnet_router.h"
#include "rom_stream.h"
#include "pico/critical_section.h"
#include "wf_log.h"

#define AMIGA_LIVE_MS 10000u   // the Amiga sent a datagram this lately: its driver runs (the floppy's 10 s)

// In PSRAM, as on the floppy (wifi-floppy main.c): SRAM would come out of the heap TLS allocates from.
static __uninitialized_psram("xq") char s_queue[AS_QUEUE_BYTES + 1];
static __uninitialized_psram("xc") uint8_t s_chunk[AS_UP_RING_BYTES];
static __uninitialized_psram("xu") as_up_t s_up;
static __uninitialized_psram("xr") as_req_t s_req;
#if !WF_ROM_HOST
static __uninitialized_psram("xt") uint8_t s_ring[AMIGA_TCP_RING_BYTES];   // (the combined board lends the floppy's)
#endif
static __uninitialized_psram("xs") uint8_t s_sring[AMIGA_TCP_RING_BYTES];   // the file channel's line ring

// romnet's file channel (option c): Transfer's protocol over rn_stream.c when a listener answers, else over TCP
// (rom_stream.h). core0 (the engine) and core1 (the pump: romnet_router.c) share it under a spin lock.
static ROM_PSRAM_COMBO("xstream") rom_stream_t s_stream;   // (rs_init clears it)
static rs_dual_t s_dual;
static critical_section_t s_scs;
static void s_lock(void) { critical_section_enter_blocking(&s_scs); }
static void s_unlock(void) { critical_section_exit(&s_scs); }
static uint32_t s_now_ms(void) { return to_ms_since_boot(get_absolute_time()); }

static ROM_PSRAM_COMBO("xsend") amiga_send_t s_send;   // (as_init clears it)
static rom_client_t *s_client;   // its transport's wait hook pumps the chunk going out (pump_hook)
static as_ops_t s_ops, s_http;   // s_http: the HTTPS ops untimed (s_ops' are timed: where a transfer's time goes)
static int w_queue(void *x, char *b, int cap);
static int w_chunk(void *x, const char *id, uint32_t off, uint32_t len, uint8_t *b);
static int w_done(void *x, const char *id, const char *j);
static int w_open(void *x, const char *j, char *r, int cap);
static int w_upchunk(void *x, const char *id, uint32_t off, const uint8_t *b, uint32_t n, char *r, int cap);
static int w_close(void *x, const char *id, const char *j, char *r, int cap);
static void print_stats(void);
static bool s_on;
static uint32_t s_xfer_v, s_req_v;
static bool s_xfer_seen, s_req_seen, s_standby;
static bool s_local_standby;   // the combined board: its other engine (PaulaNET) serves this Amiga
static rom_poll_xfer_t s_poll;
static char s_key_hex[2 * KEY_STORE_BYTES + 1];

static bool backed(void *p, size_t n) { return psram_check_address((uint8_t *)p + n - 1); }

static bool buffers_backed(const uint8_t *ring) {
    return psram_is_available() && backed(s_queue, sizeof s_queue) && backed(s_chunk, sizeof s_chunk) &&
           backed(&s_up, sizeof s_up) && backed(&s_req, sizeof s_req) && backed((void *)ring, AMIGA_TCP_RING_BYTES) &&
           backed(s_sring, sizeof s_sring) && backed(&s_stream, sizeof s_stream) && backed(&s_send, sizeof s_send);
}

static void init_with(rom_client_t *c, const char *const *token, uint8_t *ring);

#if !WF_ROM_HOST
bool rom_xfer_init(rom_client_t *c, const char *const *token) {
    if (s_on) return true;
    if (!buffers_backed(s_ring)) {
        wf_logf(WF_ERR, "transfer: no PSRAM for its buffers: Transfer over romnet is off");
        return false;
    }
    // The board key (the trust key Transfer checks for uploads and NET: volumes), as the floppy's: loaded, or made
    // now and stored (once: nothing else on this board competes for the flash, so no deferred write).
    uint8_t raw[KEY_STORE_BYTES];
    bool stored = key_store_load(raw);
    if (!stored) {
        rng_128_t r;
        get_rand_128(&r);
        memcpy(raw, &r, KEY_STORE_BYTES);
        stored = key_store_save(raw);
    }
    key_store_hex(raw, s_key_hex);
    wf_logf(WF_INFO, "transfer: board key %.4s%s", s_key_hex, stored ? "" : " (not stored: a new one next boot)");
    init_with(c, token, s_ring);
    rom_console_xfer_print = print_stats;
    return true;
}
#else
bool rom_xfer_init_combo(rom_client_t *c, const char *const *token, const char *key_hex, uint8_t *tcp_ring) {
    if (s_on) return true;
    if (!key_hex || !key_hex[0] || !tcp_ring || !buffers_backed(tcp_ring)) {
        wf_logf(WF_ERR, "transfer: no board key or no PSRAM for its buffers: Transfer over romnet is off");
        return false;
    }
    snprintf(s_key_hex, sizeof s_key_hex, "%s", key_hex);   // the floppy's key: one board, one key
    init_with(c, token, tcp_ring);
    (void)print_stats;   // (no rom console on the combined board)
    return true;
}
#endif

static void init_with(rom_client_t *c, const char *const *token, uint8_t *ring) {
    s_client = c;
    as_ops_t tcp;
    memset(&tcp, 0, sizeof tcp);
    amiga_tcp_sock_ops(&tcp, ring);
    critical_section_init(&s_scs);
    rs_init(&s_stream, s_sring, sizeof s_sring, s_now_ms, s_lock, s_unlock);
    rs_dual_ops(&s_dual, &s_stream, &tcp, &s_ops);
    romnet_router_set_stream(&s_stream);
    rom_xfer_http_ops(&s_ops, c, token);
    s_http = s_ops;   // the HTTPS ops, timed (where a transfer's time goes)
    s_ops.fetch_queue = w_queue; s_ops.fetch_chunk = w_chunk; s_ops.post_done = w_done;
    s_ops.upload_open = w_open; s_ops.upload_chunk = w_upchunk; s_ops.upload_close = w_close;
    as_init(&s_send, &s_ops, s_queue, s_chunk, &s_up);
    as_set_key(&s_send, s_key_hex);
    as_set_req(&s_send, &s_req);
    s_on = true;
}

void rom_xfer_body_take(char *body) {
    if (s_on) rom_xfer_body(body, &s_xfer_v, &s_xfer_seen, &s_req_v, &s_req_seen, &s_standby);
}

// Each file's start and end with its rate, in the log (bench 2026-11-30: Transfer said 13-14 KB/s; this says what the
// board saw): a file down (AS_FILE_SENT .. AS_AWAIT_OK) and up (AS_UP_OPEN .. AS_UP_CLOSE), by the engine's phase.
// And where its time went: in HTTPS requests (the web side), the rest the Amiga side; the longest gap between two of
// the engine's ticks (the poll loop's other work holding it up). The last 8, for `rom xfer stats`.
// overlap_ms: HTTPS time with a chunk going out meanwhile; pre0/pump0: the engine's counters at the file's start.
static struct { int dir; uint32_t t0, size, https_ms, https_n, tick_gap, t_tick, overlap_ms, pre0, pump0; tw_counts_t tw0; char name[AS_ID_MAX + 1]; } s_f;
static ROM_PSRAM_COMBO("xrecs") rom_xfer_rec_t s_recs[8];   // (read only up to s_nrec, each written first)
static unsigned s_nrec;
static uint32_t ms_now(void) { return to_ms_since_boot(get_absolute_time()); }

// The HTTPS half, timed (each op is one request on the board's one connection).
// While a request waits (tls_read asks the transport's hook every ms), the chunk already queued for the Amiga keeps
// going out (as_pump), so the next chunk's fetch and this one's push overlap (bench 2026-11-30: 3.9 s of HTTPS and 11.9
// s of Amiga side, one after the other). The hook in place before (the reboot service) still runs.
static bool (*s_prev_hook)(void *ctx);
static void *s_prev_ctx;
static bool pump_hook(void *ctx) {
    (void)ctx;
    as_pump(&s_send);
    return s_prev_hook ? s_prev_hook(s_prev_ctx) : false;
}
static void hook_on(void) {
    transport_t *t = s_client->t;
    s_prev_hook = t->interrupted; s_prev_ctx = t->interrupt_ctx;
    t->interrupted = pump_hook; t->interrupt_ctx = NULL;
}
static void hook_off(void) { transport_t *t = s_client->t; t->interrupted = s_prev_hook; t->interrupt_ctx = s_prev_ctx; }
#define TIMED(call) do { uint32_t t_ = ms_now(); bool out_ = s_send.out_n > 0; hook_on(); int r_ = (call); hook_off(); \
    uint32_t d_ = ms_now() - t_; s_f.https_ms += d_; s_f.https_n++; if (out_) s_f.overlap_ms += d_; return r_; } while (0)
static int w_queue(void *x, char *b, int cap) { TIMED(s_http.fetch_queue(x, b, cap)); }
static int w_chunk(void *x, const char *id, uint32_t off, uint32_t len, uint8_t *b) { TIMED(s_http.fetch_chunk(x, id, off, len, b)); }
static int w_done(void *x, const char *id, const char *j) { TIMED(s_http.post_done(x, id, j)); }
static int w_open(void *x, const char *j, char *r, int cap) { TIMED(s_http.upload_open(x, j, r, cap)); }
static int w_upchunk(void *x, const char *id, uint32_t off, const uint8_t *b, uint32_t n, char *r, int cap) {
    TIMED(s_http.upload_chunk(x, id, off, b, n, r, cap));
}
static int w_close(void *x, const char *id, const char *j, char *r, int cap) { TIMED(s_http.upload_close(x, id, j, r, cap)); }
// What TCP to the Amiga did during a file (tcp_watch.h), one line; log: to the log (else the console).
static void print_tcp(const char *lead, const tw_counts_t *t, bool log) {
    char b[400];
    snprintf(b, sizeof b, "%stcp: %lu segments (%lu bytes), %lu again: %lu RTO (%lu spurious, %lu tail; %lu ms waiting for "
             "them), %lu fast; %lu dup ACKs of %lu; %lu lost to a full ring; nothing in flight %lu ms; the longest wait for an "
             "ACK %lu ms; RTT %lu ms average, %lu at most; the Amiga's window down to %lu, holding the board back %lu ms",
             lead, (unsigned long)t->segs, (unsigned long)t->bytes, (unsigned long)t->again, (unsigned long)t->rto,
             (unsigned long)t->rto_spurious, (unsigned long)t->rto_tail, (unsigned long)t->rto_wait_ms, (unsigned long)t->fast,
             (unsigned long)t->dupacks, (unsigned long)t->acks, (unsigned long)t->ring_lost, (unsigned long)t->idle_ms,
             (unsigned long)t->gap_max_ms, (unsigned long)(t->rtt_n ? t->rtt_sum_ms / t->rtt_n : 0), (unsigned long)t->rtt_max_ms,
             (unsigned long)t->wnd_min, (unsigned long)t->rwnd_ms);
    if (log) wf_logf(WF_INFO, "%s", b);
    else printf("%s\n", b);
}
static void observe(void) {
    as_phase_t ph = s_send.phase;
    int dir = ph >= AS_FILE_SENT && ph <= AS_AWAIT_OK ? 1 : ph >= AS_UP_OPEN && ph <= AS_UP_CLOSE ? 2 : 0;
    if (dir == s_f.dir) return;
    if (s_f.dir) {
        uint32_t ms = ms_now() - s_f.t0;
        uint32_t pre = s_send.prefetches - s_f.pre0, pumped = s_send.pumped - s_f.pump0;
        wf_logf(WF_INFO, "transfer: %s %.12s %lu bytes in %lu ms: %lu KB/s (HTTPS %lu ms in %lu, %lu of it while a chunk went "
                "out; %lu prefetched, %lu bytes pushed during HTTPS; the longest tick gap %lu ms)",
                s_f.dir == 1 ? "to the Amiga" : "from the Amiga", s_f.name, (unsigned long)s_f.size, (unsigned long)ms,
                (unsigned long)(ms ? s_f.size / ms : 0), (unsigned long)s_f.https_ms, (unsigned long)s_f.https_n,
                (unsigned long)s_f.overlap_ms, (unsigned long)pre, (unsigned long)pumped, (unsigned long)s_f.tick_gap);
        rom_xfer_rec_t *r = &s_recs[s_nrec++ % 8];
        r->dir = s_f.dir; r->bytes = s_f.size; r->ms = ms; r->https_ms = s_f.https_ms; r->https_n = s_f.https_n;
        r->tick_gap = s_f.tick_gap; r->overlap_ms = s_f.overlap_ms; r->prefetches = pre; r->pumped = pumped;
        tw_counts_t now;
        romnet_router_tcp(&now, false);
        tw_diff(&s_f.tw0, &now, &r->tcp);
        print_tcp("transfer:   ", &r->tcp, true);
    }
    s_f.dir = dir;
    s_f.https_ms = s_f.https_n = s_f.tick_gap = s_f.overlap_ms = 0;
    s_f.pre0 = s_send.prefetches; s_f.pump0 = s_send.pumped;
    if (dir) {
        romnet_router_tcp(&s_f.tw0, true);   // (its start: the time with nothing in flight counts from here)
        s_f.t0 = ms_now();
        s_f.size = dir == 1 ? s_send.size : s_up.size;
        snprintf(s_f.name, sizeof s_f.name, "%s", dir == 1 ? s_send.id : s_up.tag);
        wf_logf(WF_INFO, "transfer: %s %.12s, %lu bytes", dir == 1 ? "to the Amiga" : "from the Amiga", s_f.name,
                (unsigned long)s_f.size);
    }
}

void rom_xfer_tick(void) {
    if (!s_on) return;
    uint32_t t = ms_now();
    if (s_f.dir && t - s_f.t_tick > s_f.tick_gap) s_f.tick_gap = t - s_f.t_tick;
    s_f.t_tick = t;
    bool net_on = romnet_router_on();
    // The Amiga is always 10.42.0.2 on romnet (romnet_proto.h); Network "on" is the router's `rom net on`.
    as_set_inputs(&s_send, net_on, net_on ? RN_NAT_AMIGA : 0, s_xfer_v);
    as_set_req_version(&s_send, s_req_v);
    uint32_t up = romnet_router_last_up_ms(), now = to_ms_since_boot(get_absolute_time());
    as_set_amiga_live(&s_send, net_on && up && now - up < AMIGA_LIVE_MS);
    // one Amiga, two boards: the other board serves it (romnet spec phase 5, rule 2); or, on TCP while the file channel
    // is there, briefly, to move Transfer over to it (rs_move_to_stream)
    as_set_standby(&s_send, s_standby || s_local_standby || rs_move_to_stream(&s_dual, as_rx(&s_send)));
    as_tick(&s_send);
    observe();
}

bool rom_xfer_has_work(void) { return s_on && as_has_work(&s_send); }
bool rom_xfer_step(void) {
    if (!s_on) return false;
    bool moved = as_step(&s_send);
    observe();
    return moved;
}
bool rom_xfer_reconnect_due(void) { return s_on && as_reconnect_due(&s_send); }

void rom_xfer_set_local_standby(bool standby) { s_local_standby = standby; }
bool rom_xfer_idle(void) { return !s_on || s_send.phase == AS_IDLE; }
bool rom_xfer_driver_live(void) {
    uint32_t up = romnet_router_last_up_ms(), now = to_ms_since_boot(get_absolute_time());
    return s_on && romnet_router_on() && up && now - up < AMIGA_LIVE_MS;
}

const rom_poll_xfer_t *rom_xfer_poll(void) {
    if (!s_on) return NULL;
    s_poll.xfer_ack = as_acked_version(&s_send);
    s_poll.rx = as_rx(&s_send);
    s_poll.req_on = as_req_capable(&s_send);
    s_poll.req_ack = as_req_acked(&s_send);
    s_poll.proto = (unsigned)as_rx_proto(&s_send);
    s_poll.browse = as_browse(&s_send);
    s_poll.write = as_write(&s_send);
    s_poll.standby = s_standby;
    return &s_poll;
}

const char *rom_xfer_up_key(void) {
    static char k[5];
    if (!s_on) return NULL;
    memcpy(k, s_key_hex, 4);
    k[4] = 0;
    return k;
}

unsigned rom_xfer_recs(rom_xfer_rec_t *out, unsigned max) {
    unsigned n = s_nrec < 8 ? s_nrec : 8, k = 0;
    for (unsigned i = 0; i < n && k < max; i++) out[k++] = s_recs[(s_nrec - 1 - i) % 8];   // newest first
    return k;
}

// `rom xfer stats`, Transfer's side (rom_console_xfer_print): the last files, newest first, and TCP to the Amiga now.
static void print_stats(void) {
    rom_xfer_rec_t r[8];
    unsigned n = rom_xfer_recs(r, 8);
    if (!n) printf("transfer: no file yet\n");
    for (unsigned i = 0; i < n; i++) {
        // (HTTPS and the rest add up to the total by definition: overlap is what says the two ran together)
        printf("transfer: %s %lu bytes in %lu ms, %lu KB/s: HTTPS %lu ms in %lu requests, %lu ms of it while a chunk went out "
               "(%lu prefetched, %lu bytes pushed during HTTPS); longest tick gap %lu ms\n",
               r[i].dir == 1 ? "to the Amiga" : "from the Amiga", (unsigned long)r[i].bytes, (unsigned long)r[i].ms,
               (unsigned long)(r[i].ms ? r[i].bytes / r[i].ms : 0), (unsigned long)r[i].https_ms, (unsigned long)r[i].https_n,
               (unsigned long)r[i].overlap_ms, (unsigned long)r[i].prefetches, (unsigned long)r[i].pumped,
               (unsigned long)r[i].tick_gap);
        if (r[i].dir == 1) print_tcp("transfer:   ", &r[i].tcp, false);
    }
    // romnet's file channel (option c): a listener heard, the connection on it, its frames and bytes each way
    rom_stream_t *fc = &s_stream;
    printf("transfer: file channel: %s, %s; %lu frames down (%lu bytes), %lu up (%lu bytes), %lu sent again\n",
           fc->s.state == RNS_OPEN ? "connected (a listener says LISTEN only while unconnected)"
           : rs_listener(fc) ? "a listener (Transfer 2.16) heard" : "no listener heard",
           s_dual.on_stream ? "Transfer reached over it" : "Transfer reached over TCP", (unsigned long)fc->frames_down,
           (unsigned long)fc->bytes_down, (unsigned long)fc->frames_up, (unsigned long)fc->bytes_up, (unsigned long)fc->s.again);
    amiga_tcp_stats_t t;
    amiga_tcp_stats(&t);
    if (!t.open) printf("transfer: tcp: not connected (rx %c); lwIP TCP %lu sent, %lu dropped\n", as_rx(&s_send),
                        (unsigned long)t.xmit_all, (unsigned long)t.drop_all);
    else printf("transfer: tcp: Amiga window %lu, cwnd %lu (ssthresh %lu), %lu unacked, %lu queued segs, send buffer free %lu, "
                "mss %lu, rto %lu ms, retries now %lu, our window %lu; lwIP TCP %lu sent, %lu dropped\n",
                (unsigned long)t.snd_wnd, (unsigned long)t.cwnd, (unsigned long)t.ssthresh, (unsigned long)t.unacked,
                (unsigned long)t.queuelen, (unsigned long)t.sndbuf, (unsigned long)t.mss, (unsigned long)t.rto_ms,
                (unsigned long)t.nrtx, (unsigned long)t.rcv_wnd, (unsigned long)t.xmit_all, (unsigned long)t.drop_all);
    // lwIP's drops are segments that came in to any of its connections (TLS's too) and went nowhere, never one the board
    // sent the Amiga: by a bad checksum, or for no connection (answered with a RST: an old connection's last segments)
    printf("transfer: lwIP TCP dropped %lu in all: %lu bad checksum, %lu for no connection (RST sent)\n",
           (unsigned long)t.drop_all, (unsigned long)t.drop_chk, (unsigned long)t.drop_nopcb);
}
