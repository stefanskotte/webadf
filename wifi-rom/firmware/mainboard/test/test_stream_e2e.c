// romnet's file channel end to end on the host (option c): the floppy's engine (amiga_send.c) with this board's HTTPS
// half (rom_xfer_ops.c on the fake transport) and its stream ops (rom_stream.c, the TCP fallback a fake), the stream
// endpoint (rn_stream.c) on both sides, and Transfer's core (rx_proto.c) on an in-memory disk. Between them a pipe that
// loses UPs (an UP the adapter dropped after its UPOK), as the link can. The exact protocol code of all three; only the
// session timing is the model's (sim/test/test_romnet.c).
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "amiga_send.h"
#include "rom_stream.h"
#include "rom_xfer_ops.h"
#include "transport_fake.h"
#include "token_store.h"
#include "wf_log.h"
#include "rx_proto.h"
#include "rx_crc.h"
#include "fakefs.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
bool token_store_save(const char *t) { (void)t; return true; }
void wf_logf(wf_level_t level, const char *fmt, ...) { (void)level; (void)fmt; }

static uint32_t NOW;
static uint32_t now_fn(void) { return NOW; }
static uint32_t now_ctx(void *c) { (void)c; return NOW; }
// The TCP fallback: counted, never connects
static int tcp_connects;
static int t_connect(void *c, uint32_t ip, uint16_t port) { (void)c; (void)ip; (void)port; tcp_connects++; return -1; }
static int t_state(void *c) { (void)c; return AS_SOCK_CLOSED; }
static int t_send(void *c, const uint8_t *b, int n) { (void)c; (void)b; (void)n; return -1; }
static int t_recv(void *c, char *o, int cap) { (void)c; (void)o; (void)cap; return -1; }
static void t_close(void *c) { (void)c; }
static void t_raw(void *c, as_raw_t *w) { (void)c; (void)w; }

static fakefs F; static rx_fs FS; static rx_session S;
static void on_ev(void *u, const rx_event *e) { (void)u; (void)e; }

static rom_stream_t RS;
static rns_t AM;   // the Amiga's endpoint (romnet.device's)
static uint8_t am_t[4096], am_r[16384], ring[49152];
static unsigned up_frames, up_lost, down_frames;
static int lose_every;

// One tick of the link and the Amiga: DOWNs to the Amiga's endpoint, Transfer reading and writing, UPs to the board.
static void link_tick(void) {
    static uint8_t f[RN_MTU], b[2048];
    for (int k = 0; k < 8; k++) {   // (a session takes a few)
        size_t n = rs_down(&RS, f);
        if (!n) break;
        down_frames++;
        int ev = rns_input(&AM, f, n, NOW / 20);
        if (ev & RNS_EV_CONNECTED) rx_init(&S, &FS, on_ev, NULL);   // Transfer: a connection (RNS_CMD_ACCEPT)
    }
    uint32_t k;
    while ((k = rns_read(&AM, b, sizeof b)) != 0) if (rx_feed(&S, b, k) != 0) rns_close(&AM);
    while (rx_want_output(&S)) {
        int n = rx_take_output(&S, (char *)b, rns_writable(&AM) < sizeof b ? rns_writable(&AM) : sizeof b);
        if (n <= 0) break;
        rns_write(&AM, b, (uint32_t)n);
    }
    for (int j = 0; j < 4; j++) {
        size_t n = rns_frame(&AM, f, NOW / 20);
        if (!n) break;
        if (lose_every && ++up_frames % (unsigned)lose_every == 0) { up_lost++; continue; }
        rs_up(&RS, f, n);
    }
    NOW += 20;
}

static const char *TOKEN = "tok";
static char QBUF[AS_QUEUE_BYTES + 1];
static uint8_t CBUF[AS_UP_RING_BYTES];
static uint8_t file[40000];
static uint8_t resp[3][16384 + 128];

// A 40000-byte file sent: the queue says crc, each chunk is served; true when the board finished (its OK posted).
static amiga_send_t A;
static void run_file(const char *id, uint32_t crc) {
    static char q[600], qr[800];
    snprintf(q, sizeof q, "NEXT %s 40000 %lx 0 3:Big 0:\nLIST 1\n%s 40000 3:Big\n", id, (unsigned long)crc, id);
    snprintf(qr, sizeof qr, "HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n%s", (int)strlen(q), q);
    fake_push_response(qr);
    for (int k = 0; k < 3; k++) {
        int len = k < 2 ? 16384 : 40000 - 32768;
        int h = snprintf((char *)resp[k], 128, "HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n", len);
        memcpy(resp[k] + h, file + k * 16384, (size_t)len);
        fake_push_response_ref(resp[k], h + len);
    }
    fake_push_response("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}");
}

int main(void) {
    for (int i = 0; i < 40000; i++) file[i] = (uint8_t)(i * 7 + (i >> 9));
    uint32_t crc = (uint32_t)rx_crc32_update(0, file, 40000);
    fake_reset();
    static rom_client_t C;
    rc_init(&C, fake_transport(), "x.test", 443, "x.test");
    static as_ops_t tcp, ops;
    memset(&tcp, 0, sizeof tcp);
    tcp.connect = t_connect; tcp.sock_state = t_state; tcp.send = t_send; tcp.recv_line = t_recv; tcp.close = t_close;
    tcp.raw_arm = t_raw; tcp.now_ms = now_ctx;
    rs_init(&RS, ring, sizeof ring, now_fn, NULL, NULL);
    static rs_dual_t D;
    rs_dual_ops(&D, &RS, &tcp, &ops);
    rom_xfer_http_ops(&ops, &C, &TOKEN);
    ff_init(&F, &FS);
    rns_init(&AM, am_t, sizeof am_t, am_r, sizeof am_r, 25);
    AM.lazy_ack = true;

    // 1. No listener yet: the board connects over TCP (an older Transfer or driver), never the stream
    as_init(&A, &ops, QBUF, CBUF, NULL);
    run_file("11111111-2222-4333-8444-555555555555", crc);
    as_set_inputs(&A, true, 0x0A2A0002u, 1);
    for (int i = 0; i < 100; i++) { as_tick(&A); if (as_has_work(&A)) as_step(&A); link_tick(); }
    CHECK(tcp_connects > 0 && !D.on_stream);

    // 2. Transfer 2.16 listens: the file goes over the stream, the board checks its CRC, Transfer doesn't
    rns_listen(&AM);
    lose_every = 9;
    fake_reset();
    as_init(&A, &ops, QBUF, CBUF, NULL);
    run_file("22222222-2222-4333-8444-555555555555", crc);
    as_set_inputs(&A, true, 0x0A2A0002u, 1);
    int done_at = -1;
    for (int i = 0; i < 4000 && done_at < 0; i++) {
        as_tick(&A);
        if (as_has_work(&A)) as_step(&A);
        link_tick();
        if (ff_find(&F, "Big") >= 0 && A.phase == AS_READY) done_at = i;
    }
    int at = ff_find(&F, "Big");
    CHECK(D.on_stream);
    CHECK(at >= 0 && F.e[at].len == 40000 && !memcmp(F.e[at].data, file, 40000));
    CHECK(A.crc_board && A.crc_run == crc);     // the board checked it
    CHECK(S.cur_crc_skip && S.cur_crc == 0);    // ... and Transfer didn't
    CHECK(up_lost > 0);                         // with UPs lost on the way
    printf("stream: 40000 bytes over the file channel in %d ticks: %u frames down, %u up (%u lost), board CRC %08lx\n",
           done_at, down_frames, up_frames, up_lost, (unsigned long)A.crc_run);

    // 3. A file whose bytes don't match the queue's CRC: the board doesn't send its last chunk; Transfer keeps nothing
    ff_init(&F, &FS);
    fake_reset();
    as_init(&A, &ops, QBUF, CBUF, NULL);
    run_file("33333333-2222-4333-8444-555555555555", crc ^ 1u);
    as_set_inputs(&A, true, 0x0A2A0002u, 1);
    for (int i = 0; i < 3000; i++) { as_tick(&A); if (as_has_work(&A)) as_step(&A); link_tick(); }
    CHECK(ff_find(&F, "Big") < 0);
    // 4. On TCP while a listener is heard (romnet0 up at boot: TCP connected first): stand by until the engine lets go,
    // then the next connect takes the stream; not again within RS_MOVE_MS (no flapping)
    {
        static rom_stream_t R2;
        static uint8_t ring2[4096];
        rs_init(&R2, ring2, sizeof ring2, now_fn, NULL, NULL);
        static rs_dual_t D2;
        static as_ops_t ops2;
        rs_dual_ops(&D2, &R2, &tcp, &ops2);
        CHECK(!rs_move_to_stream(&D2, 'c'));              // no listener: stay on TCP
        static uint8_t lf[RN_STR_HDR];
        static rns_t L;
        static uint8_t lt[256], lr[256];
        rns_init(&L, lt, sizeof lt, lr, sizeof lr, 25);
        rns_listen(&L);
        size_t ln = rns_frame(&L, lf, 0);
        CHECK(ln > 0 && lf[1] == RN_STR_LISTEN);
        rs_up(&R2, lf, ln);                                // the Amiga says LISTEN
        CHECK(!rs_move_to_stream(&D2, '-'));             // not connected: nothing to move
        CHECK(rs_move_to_stream(&D2, 'c'));              // on TCP with a listener: stand by
        CHECK(rs_move_to_stream(&D2, 'c'));              // ... until the engine lets go (a file may still be moving)
        CHECK(!rs_move_to_stream(&D2, '-'));             // let go: serve again
        ops2.connect(ops2.ctx, 0x0A2A0002u, 6800);
        CHECK(D2.on_stream);                              // ... and the connect takes the stream
        CHECK(!rs_move_to_stream(&D2, 'c'));             // on the stream: nothing to move
        D2.on_stream = false;                             // (back on TCP, say the stream failed)
        NOW += 1000;
        rs_up(&R2, lf, ln);
        CHECK(!rs_move_to_stream(&D2, 'c'));             // within a minute: not again
        NOW += RS_MOVE_MS;
        rs_up(&R2, lf, ln);
        CHECK(rs_move_to_stream(&D2, 'c'));              // after it: again
    }
    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
