// Host tests for romnet's echo endpoint (net_echo.c) against a C model of the adapter's NET POLL (adapter
// romnet_proto.h: an UP frame held until acked, a DOWN frame taken only in a session), with faults: answers lost, UP
// frames damaged, DOWN frames refused by the Amiga, no session. Every frame must come back once, unchanged, in order.
// Run: make -C wifi-rom/firmware/mainboard/test
#include <stdio.h>
#include <string.h>
#include "crc32.h"
#include "net_echo.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

// ---- the adapter, as the main board sees it

typedef struct {
    bool open;            // a session is open
    bool held;            // an UP frame waits for the main board
    uint8_t useq;
    uint16_t ulen;
    uint8_t up[RN_MTU];
    int corrupt_next;     // damage the next n UP answers
    int lose_every, n;    // every n-th answer lost (a timeout), after the adapter acted on it
    int refuse_downs;     // the Amiga's check fails for the next n DOWN frames
    // what reached the Amiga
    uint8_t got[64][RN_MTU];
    uint16_t got_len[64];
    int ngot;
    uint8_t next_useq;
    bool have_dseq;
    bool hold_downs;      // the Amiga isn't taking DOWN frames yet (each POLL's answered: not delivered)
    uint8_t last_dseq;
    uint8_t waiting;      // the last POLL's: the DOWN frames held besides the one it carried
} adapter_t;

static void amiga_send(adapter_t *a, const uint8_t *d, uint16_t len) {   // the driver's UP, taken by the adapter
    a->held = true;
    a->useq = a->next_useq++;
    a->ulen = len;
    memcpy(a->up, d, len);
}

static void wr32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> 8 * i); }

static link_status_t xfer(void *ctx, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got) {
    adapter_t *a = ctx;
    (void)max;
    *got = 0;
    if (n < 5 || req[0] != RN_LINK_CMD || req[1] != RN_LINK_POLL) return LINK_E_ARGS;
    if (a->held && req[2] == (uint8_t)(a->useq + 1)) a->held = false;
    uint16_t dl = (uint16_t)(req[3] | req[4] << 8);
    if (n != (dl ? 5u + 1 + dl + 4 : 5u) + 1) return LINK_E_ARGS;   // (and its last byte: the frames waiting besides)
    a->waiting = req[n - 1];
    uint8_t f = a->open ? RN_NF_OPEN : 0;
    if (dl) {
        uint32_t c = crc32_update(0, req + 5, 1u + dl);
        bool good = n == 5u + 1 + dl + 4 + 1 && c == (uint32_t)(req[6 + dl] | req[7 + dl] << 8 | req[8 + dl] << 16 | (uint32_t)req[9 + dl] << 24);
        if (!good || !a->open || a->refuse_downs || a->hold_downs) { f |= RN_NF_REFUSED; if (a->refuse_downs) a->refuse_downs--; }
        else {   // the Amiga has it; one with the dseq it had last is a repeat (romnettest drops it, as here)
            f |= RN_NF_DELIVERED;
            if (!a->have_dseq || req[5] != a->last_dseq) { memcpy(a->got[a->ngot], req + 6, dl); a->got_len[a->ngot++] = dl; }
            a->have_dseq = true;
            a->last_dseq = req[5];
        }
    }
    out[0] = f;
    out[1] = a->useq;
    out[2] = out[3] = 0;
    size_t len = 4;
    if (a->held) {
        out[0] |= RN_NF_UP;
        out[2] = (uint8_t)a->ulen;
        out[3] = (uint8_t)(a->ulen >> 8);
        memcpy(out + 4, a->up, a->ulen);
        uint32_t c = crc32_update(crc32_update(0, &a->useq, 1), a->up, a->ulen);
        if (a->corrupt_next) { a->corrupt_next--; out[4] ^= 0x40; }
        wr32(out + 4 + a->ulen, c);
        len += a->ulen + 4u;
    }
    if (a->lose_every && ++a->n % a->lose_every == 0) return LINK_E_TIMEOUT;   // (acted on; its answer lost)
    *got = len;
    return LINK_OK;
}

static void frame(uint8_t *d, uint16_t len, int k) { for (int i = 0; i < len; i++) d[i] = (uint8_t)(k * 31 + i * 7); }

// The Amiga sends frames 0..count-1 (one at a time, as the driver: the next once the last is out of the adapter),
// the main board pumps; then every frame must have come back once, in order.
static void run(adapter_t *a, int count, int pumps) {
    net_echo_t e;
    net_echo_reset(&e, 0);
    e.on = true;
    int sent = 0;
    for (int t = 0; t < pumps; t++) {
        if (!a->held && sent < count && a->ngot == sent) {   // (the driver: the next frame once this one's echo is in)
            uint8_t d[RN_MTU];
            uint16_t l = (uint16_t)(1 + (sent * 97) % RN_MTU);
            frame(d, l, sent);
            amiga_send(a, d, l);
            sent++;
        }
        net_echo_step(&e, xfer, a);
    }
    CHECK(a->ngot == count);
    for (int k = 0; k < a->ngot; k++) {
        uint8_t d[RN_MTU];
        uint16_t l = (uint16_t)(1 + (k * 97) % RN_MTU);
        frame(d, l, k);
        CHECK(a->got_len[k] == l && !memcmp(a->got[k], d, l));
    }
}

static void test_clean(void) {
    adapter_t a = {.open = true};
    run(&a, 20, 200);
}

static void test_faults(void) {
    adapter_t a = {.open = true, .lose_every = 3};
    run(&a, 20, 400);                      // answers lost: frames neither lost nor doubled
    adapter_t b = {.open = true, .corrupt_next = 5};
    run(&b, 10, 300);                      // damaged UP frames: not acked, offered again, taken once good
    adapter_t c = {.open = true, .refuse_downs = 4};
    run(&c, 10, 300);                      // the Amiga refuses DOWN frames: sent again
}

static void test_no_session(void) {
    // No session when the UP comes: acked at once (the adapter holds nothing for us), its echo dropped (it belongs to
    // a session that is gone), never delivered into a later one
    adapter_t a = {.open = false};
    net_echo_t e;
    net_echo_reset(&e, 0);
    uint8_t d[10];
    frame(d, 10, 0);
    amiga_send(&a, d, 10);
    for (int t = 0; t < 10; t++) net_echo_step(&e, xfer, &a);
    CHECK(!a.held && a.ngot == 0 && e.qn == 0 && e.ups == 1 && e.dropped == 1);
    a.open = true;
    for (int t = 0; t < 3; t++) net_echo_step(&e, xfer, &a);
    CHECK(a.ngot == 0);
}

static void test_in_step(void) {
    // A main board started late (uack from long ago) and a driver run again (seq back to 0): every frame taken
    adapter_t a = {.open = true};
    net_echo_t e;
    net_echo_reset(&e, 0);
    e.uack = 77;
    e.on = true;
    uint8_t d[20];
    for (int k = 0; k < 6; k++) {
        if (k == 3) a.next_useq = 0;   // romnettest again
        frame(d, 20, k);
        amiga_send(&a, d, 20);
        for (int t = 0; t < 3; t++) net_echo_step(&e, xfer, &a);
        CHECK(!a.held && a.ngot == k + 1 && !memcmp(a.got[k], d, 20));
    }
    CHECK(e.ups == 6 && e.dups == 0);
    // the same frame offered again (its ack lost): a repeat, not echoed twice
    amiga_send(&a, d, 20);
    a.useq = (uint8_t)(a.next_useq - 2);   // (the seq of the last one)
    a.next_useq--;
    e.uack = 2;   // (as if the ack hadn't got there: the adapter offers it again)
    net_echo_step(&e, xfer, &a);
    CHECK(e.dups == 1 && e.ups == 6 && a.ngot == 6);
}

static void test_queue(void) {
    // The Amiga sends ahead (phase 3b's streaming) while not taking DOWNs: NET_ECHO_Q echoes queue, the next UP isn't
    // acked (the adapter holds it: BUSY to the Amiga); then it takes them: all of them, in order, the held ones too
    adapter_t a = {.open = true, .hold_downs = true};
    net_echo_t e;
    net_echo_reset(&e, 0);
    int sent = 0;
    for (int t = 0; t < 60; t++) {
        if (!a.held && sent < 10) { uint8_t d[30]; frame(d, 30, sent); amiga_send(&a, d, 30); sent++; }
        net_echo_step(&e, xfer, &a);
    }
    CHECK(e.qn == NET_ECHO_Q && a.held && sent == NET_ECHO_Q + 1 && a.ngot == 0 && e.ups == NET_ECHO_Q);
    CHECK(a.waiting == NET_ECHO_Q - 1);   // (the adapter answers the Amiga's DOWNPOLL "soon": one is coming)
    a.hold_downs = false;
    for (int t = 0; t < 60; t++) {
        if (!a.held && sent < 10) { uint8_t d[30]; frame(d, 30, sent); amiga_send(&a, d, 30); sent++; }
        net_echo_step(&e, xfer, &a);
    }
    CHECK(a.ngot == 10 && e.downs == 10 && e.qn == 0 && a.waiting == 0);
    for (int k = 0; k < a.ngot; k++) { uint8_t d[30]; frame(d, 30, k); CHECK(a.got_len[k] == 30 && !memcmp(a.got[k], d, 30)); }
}

int main(void) {
    test_clean();
    test_faults();
    test_no_session();
    test_in_step();
    test_queue();
    printf("%s (%d failures)\n", failures ? "FAILED" : "ok", failures);
    return failures != 0;
}
