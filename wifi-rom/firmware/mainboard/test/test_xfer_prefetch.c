// Transfer over romnet, the main board's path end to end on the host (bench 2026-11-30: is the prefetch taken?): the
// floppy's engine (amiga_send.c) with this board's HTTPS half (rom_xfer_ops.c on rom_client.c) over the floppy's fake
// transport, and a fake socket to Transfer. The next chunk's GET goes out while the first is still going to the Amiga.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "amiga_send.h"
#include "rom_xfer_ops.h"
#include "transport_fake.h"
#include "token_store.h"
#include "wf_log.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
bool token_store_save(const char *t) { (void)t; return true; }
void wf_logf(wf_level_t level, const char *fmt, ...) { (void)level; (void)fmt; }

static struct { int budget, sent; uint8_t out[60000]; char lines[8][120]; int nl, hl; uint32_t now; int fetches_while_first_out; } S;
static int s_connect(void *c, uint32_t ip, uint16_t port) { (void)c; (void)ip; (void)port; return 0; }
static int s_state(void *c) { (void)c; return AS_SOCK_OPEN; }
static int s_send(void *c, const uint8_t *b, int n) {
    (void)c;
    int k = n < S.budget ? n : S.budget;
    if (S.sent + k > (int)sizeof S.out) k = (int)sizeof S.out - S.sent;
    memcpy(S.out + S.sent, b, (size_t)k); S.sent += k; S.budget -= k;
    return k;
}
static int s_recv(void *c, char *out, int cap) {
    (void)c;
    if (S.hl == S.nl) return 0;
    snprintf(out, (size_t)cap, "%s", S.lines[S.hl++ % 8]);
    return 1;
}
static void s_close(void *c) { (void)c; }
static uint32_t s_now(void *c) { (void)c; return S.now; }
static void reply(const char *l) { snprintf(S.lines[S.nl++ % 8], sizeof S.lines[0], "%s", l); }

static const char *TOKEN = "tok";
static char QBUF[AS_QUEUE_BYTES + 1];
static uint8_t CBUF[AS_UP_RING_BYTES];
static uint8_t file[40000];
static uint8_t resp[3][16384 + 128];

int main(void) {
    fake_reset();
    static rom_client_t C;
    rc_init(&C, fake_transport(), "x.test", 443, "x.test");
    static as_ops_t ops;
    memset(&ops, 0, sizeof ops);
    ops.connect = s_connect; ops.sock_state = s_state; ops.send = s_send; ops.recv_line = s_recv; ops.close = s_close; ops.now_ms = s_now;
    rom_xfer_http_ops(&ops, &C, &TOKEN);
    static amiga_send_t A;
    as_init(&A, &ops, QBUF, CBUF, NULL);
    const char *ID = "11111111-2222-4333-8444-555555555555";
    static char q[600], qr[800];
    snprintf(q, sizeof q, "NEXT %s 40000 0 0 3:Big 0:\nLIST 1\n%s 40000 3:Big\n", ID, ID);
    snprintf(qr, sizeof qr, "HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n%s", (int)strlen(q), q);
    fake_push_response(qr);
    for (int i = 0; i < 40000; i++) file[i] = (uint8_t)(i * 7 + (i >> 9));
    for (int k = 0; k < 3; k++) {
        int len = k < 2 ? 16384 : 40000 - 32768;
        int h = snprintf((char *)resp[k], 128, "HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n", len);
        memcpy(resp[k] + h, file + k * 16384, (size_t)len);
        fake_push_response_ref(resp[k], h + len);
    }
    as_set_inputs(&A, true, 0x0A2A0002u, 1);
    int hello_at = -1, file_at = -1, second_fetch_sent = -1;
    for (int i = 0; i < 400 && S.sent < 40000 + 200; i++) {
        S.budget = 1000; S.now += 20;
        as_tick(&A);
        if (as_has_work(&A)) as_step(&A);
        if (hello_at < 0 && S.sent > 0) { hello_at = i; reply("READY 1"); }
        if (file_at < 0 && strstr((char *)S.out, "FILE ")) { file_at = i; char go[80]; snprintf(go, sizeof go, "GO %s", ID); reply(go); }
        // the second chunk's GET (the queue's and the first chunk's before it): with the first chunk still going out?
        if (second_fetch_sent < 0 && fake_request_count() >= 3) second_fetch_sent = S.sent;
    }
    const uint8_t *data = (const uint8_t *)strstr((char *)S.out, "3:Big 0:\n");
    int head = data ? (int)(data - S.out) + 9 : 0;
    CHECK(data != NULL);
    CHECK(S.sent - head == 40000 && !memcmp(S.out + head, file, 40000));   // every byte, in order, across the halves
    CHECK(fake_request_count() == 4);                                       // the queue and three chunks
    CHECK(second_fetch_sent >= 0 && second_fetch_sent - head < 16384);       // fetched while the first still went out
    CHECK(A.prefetches >= 1);
    printf("prefetch: the second chunk fetched with %d of the first 16384 bytes out; %lu prefetched\n",
           second_fetch_sent - head, (unsigned long)A.prefetches);
    printf("%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
