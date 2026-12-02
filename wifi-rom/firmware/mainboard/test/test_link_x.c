// test_link_x: adapter_link.c's non-blocking exchange (link_x_*) compiled in place against a fake adapter that keeps
// the adapter's link rules (firmware/adapter/src/link.c): the request arrives by DMA into rx whatever the main loop is
// doing; the main loop sees it (link_poll) when nCS is high and it is not handling a command or holding a deferred NET
// POLL; respond() loads the answer with rx[0] as its command byte, RE-ARMS rx (whatever came in meanwhile is lost) and
// raises READY; any bytes clocked in while responding (the answer's read, or a request sent over it) count as the read:
// idle(), READY low.
//
// The review's case (2026-12-02, item 1): a NET POLL given up on after its deadline (the pump's 200 ms; the adapter defers
// a POLL up to ~1 s) or a slow command given up on, answered late, must never be taken as the next request's answer:
// the next request, whatever its kind, is executed exactly once and its own answer returned.
#include "adapter_link.h"
#include "romnet_proto.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "hardware/gpio.h"

uint64_t fk_us;
int fk_core;

// The other core's blocking call, run at one of adapter_link.c's cross-core moments (LINK_X_TEST_HOOK), once armed.
static int hook_armed, hook_ran;
static uint8_t hook_cmd;
static link_status_t hook_s;
static uint8_t hook_out[16];
static size_t hook_got;
static size_t make_req(uint8_t cmd, uint8_t *req);
void fk_link_hook(int port) {
    if (!hook_armed) return;
    hook_armed = 0;
    hook_ran++;
    int was = fk_core;
    fk_core = 1 - was;
    uint8_t req[8];
    size_t n = make_req(hook_cmd, req);
    memset(hook_out, 0xee, sizeof hook_out);
    hook_s = link_call_ms(port, req, n, hook_out, sizeof hook_out, &hook_got, 3000);
    fk_core = was;
}

// ---- the fake adapter (port A of LINK_BOARD_MAINBOARD: READY GP3, nCS GP5)
#define READY_PIN 3
#define NCS_PIN 5
static uint8_t rx[4096];
static size_t rx_n;
static uint8_t tx[1200];
static size_t tx_len, tx_pos;
static bool ready, ncs = true, responding;
static bool deferred, busy;
static uint64_t done_at;        // a deferred POLL's answer / a busy command's end
static size_t busy_n;
static int executed[256];       // commands handled, by command byte
static int handled_seq;         // every handled command's ordinal (the answer carries it)
static int held_seq;            // the deferred / busy command's ordinal
static int last_ord[256];       // the ordinal of the last command handled, by command byte
// The next command of this byte: deferred (RN_LINK_CMD) or slow, for this long.
static int slow_cmd = -1;
static uint64_t slow_us;
static uint8_t mislabel;        // a faulty adapter: every answer under this command byte (0: off)
static uint8_t corrupt_next;    // the next answer's command byte XORed with this (a bit error on the wire), once

static void respond_to(uint8_t cmd, int ord) {
    uint32_t len = 2 + 2;   // cmd, status, payload: [cmd again, ordinal]
    tx[0] = (uint8_t)len;
    tx[1] = 0;
    tx[2] = mislabel ? mislabel : cmd ^ corrupt_next;
    corrupt_next = 0;
    tx[3] = 0;
    tx[4] = cmd;
    tx[5] = (uint8_t)ord;
    tx_len = 2 + len;
    tx_pos = 0;
    rx_n = 0;                 // arm_rx: a request that came in meanwhile is lost
    responding = true;
    ready = true;
}

static void handle(void) {
    uint8_t cmd = rx[0];
    executed[cmd]++;
    handled_seq++;
    last_ord[cmd] = handled_seq;
    if (cmd == slow_cmd) {
        held_seq = handled_seq;
        slow_cmd = -1;
        if (cmd == RN_LINK_CMD) deferred = true;   // ST_DEFER: link_poll stops looking until link_net_answer
        else busy = true;                          // the main loop inside handle()
        done_at = fk_us + slow_us;
        busy_n = rx_n;
        return;
    }
    respond_to(cmd, handled_seq);
}

static void adapter_poll(void) {
    if (deferred || busy) {
        if (fk_us < done_at) return;
        deferred = busy = false;
        respond_to(rx[0], held_seq);   // (rx[0]: still the command that was handled; later bytes appended after it)
        return;
    }
    if (rx_n == 0 || !ncs) return;
    if (responding) { rx_n = 0; responding = false; ready = false; return; }   // idle()
    handle();
}

void fk_tick(uint64_t us) {
    while (us--) { fk_us++; adapter_poll(); }
}
bool fk_gpio_get(uint pin) { return pin == READY_PIN ? ready : false; }
void fk_gpio_put(uint pin, bool v) {
    if (pin != NCS_PIN) return;
    ncs = v;
    fk_tick(1);
}
void fk_spi_write(const uint8_t *b, size_t n) {
    for (size_t i = 0; i < n; i++) if (rx_n < sizeof rx) rx[rx_n++] = b[i];
    if (responding) tx_pos += n;   // (the TX DMA clocks the answer out meanwhile)
}
void fk_spi_read(uint8_t *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        b[i] = tx_pos < tx_len ? tx[tx_pos] : 0;
        tx_pos++;
        if (rx_n < sizeof rx) rx[rx_n++] = 0;
    }
}

static void reset_adapter(void) {
    memset(executed, 0, sizeof executed);
    rx_n = 0; ready = false; ncs = true; responding = deferred = busy = false; mislabel = corrupt_next = 0;
    slow_cmd = -1;
}

// ---- driving link_x_call as a step machine would: one call a pass, 1 ms between passes.
static uint64_t max_step_us;    // the longest single link_x_call (a step machine's pass must stay short)
static link_status_t run(link_x_t *x, const uint8_t *req, size_t n, uint8_t *out, size_t max, size_t *got,
                         uint32_t ready_ms) {
    for (int pass = 0; pass < 20000; pass++) {
        uint64_t t = fk_us;
        link_status_t s = link_x_call(x, 0, req, n, out, max, got, ready_ms);
        if (fk_us - t > max_step_us) max_step_us = fk_us - t;
        if (s != LINK_E_PENDING) return s;
        fk_tick(1000);
    }
    assert(!"link_x_call never finished");
    return LINK_E_PENDING;
}

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static const uint8_t KINDS[] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C,
                                0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, RN_LINK_CMD};

// A request of this kind (its command byte, then a few argument bytes).
static size_t make_req(uint8_t cmd, uint8_t *req) {
    memset(req, 0, 8);
    req[0] = cmd;
    if (cmd == RN_LINK_CMD) req[1] = RN_LINK_POLL;
    return 6;
}

static void test_plain(void) {
    for (size_t k = 0; k < sizeof KINDS; k++) {
        reset_adapter();
        link_x_t x = {0};
        uint8_t req[8], out[16];
        size_t n = make_req(KINDS[k], req), got = 0;
        link_status_t s = run(&x, req, n, out, sizeof out, &got, 200);
        CHECK(s == LINK_OK && got == 2 && out[0] == KINDS[k], "plain 0x%02x: %s, answer 0x%02x", KINDS[k],
              link_status_str(s), out[0]);
        CHECK(executed[KINDS[k]] == 1, "plain 0x%02x executed %d times", KINDS[k], executed[KINDS[k]]);
    }
}

// A stale answer (cause: a POLL deferred, or a slow command) after its exchange timed out, then a request of each kind,
// sent at once and at a sweep of moments around the stale answer's arrival.
static void test_late_answer(uint8_t stale_cmd, uint32_t stale_ready_ms, uint64_t late_us) {
    for (size_t k = 0; k < sizeof KINDS; k++) {
        uint8_t cmd = KINDS[k];
        int expect = 1 + (cmd == stale_cmd);   // (the abandoned one ran too, under the same byte)
        // The next request's moment after the timeout: a sweep up to past the late answer, and every microsecond
        // around its arrival.
        uint64_t window = late_us - (uint64_t)stale_ready_ms * 1000u, shifts[64];
        int ns = 0;
        for (uint64_t t = 0; t <= window + 2000; t += window / 12 + 1) shifts[ns++] = t;
        for (uint64_t t = window - 40; t <= window + 10; t++) shifts[ns++] = t;
        for (int si = 0; si < ns; si++) {
            uint64_t shift = shifts[si];
            reset_adapter();
            link_x_t xs = {0}, x = {0};
            uint8_t sreq[8], req[8], out[16];
            size_t sn = make_req(stale_cmd, sreq), n = make_req(cmd, req), got = 0;
            slow_cmd = stale_cmd;
            slow_us = late_us;
            link_status_t s = run(&xs, sreq, sn, out, sizeof out, &got, stale_ready_ms);
            CHECK(s == LINK_E_TIMEOUT, "stale 0x%02x: %s, wanted a timeout", stale_cmd, link_status_str(s));
            fk_tick(shift);
            memset(out, 0xee, sizeof out);
            s = run(&x, req, n, out, sizeof out, &got, 2000);
            // Never the stale answer taken as this one's; the request done once at most. A request sent in the very
            // microsecond the adapter raised the stale answer is taken by the adapter as that answer's read (lost, as on
            // the bench): a timeout, never a success.
            // Its own answer: the ordinal the adapter gave this request, not the abandoned one's (review round 2 item 2:
            // the same command byte too).
            if (s == LINK_OK && cmd == 0x01 && stale_cmd == 0x01)
                // HELLO after HELLO: no resync by design (a HELLO is idempotent and is itself the resync): a late HELLO
                // answer may stand for the new one.
                CHECK(got == 2 && out[0] == cmd, "HELLO after a late HELLO: answer 0x%02x", out[0]);
            else if (s == LINK_OK)
                CHECK(got == 2 && out[0] == cmd && executed[cmd] == expect && out[1] == (uint8_t)last_ord[cmd],
                      "after a late 0x%02x, 0x%02x at +%llu us: answer 0x%02x #%u (own #%d), executed %d", stale_cmd,
                      cmd, (unsigned long long)shift, out[0], out[1], last_ord[cmd], executed[cmd]);
            else
                CHECK(s == LINK_E_TIMEOUT && executed[cmd] == expect - 1,
                      "after a late 0x%02x, 0x%02x at +%llu us: %s, executed %d", stale_cmd, cmd,
                      (unsigned long long)shift, link_status_str(s), executed[cmd]);
            // And the port works after it.
            link_x_t y = {0};
            uint8_t h = 0x01;
            int before = executed[0x01];
            s = run(&y, &h, 1, out, sizeof out, &got, 200);
            CHECK(s == LINK_OK && out[0] == 0x01 && executed[0x01] == before + 1,
                  "HELLO after (stale 0x%02x, 0x%02x): %s", stale_cmd, cmd, link_status_str(s));
        }
    }
}

// The common case, counted: the next request sent right after the timeout, while the POLL is still deferred.
static void test_late_poll_counted(void) {
    int ok = 0;
    for (size_t k = 0; k < sizeof KINDS; k++) {
        if (KINDS[k] == RN_LINK_CMD) continue;
        reset_adapter();
        link_x_t xs = {0}, x = {0};
        uint8_t sreq[8], req[8], out[16];
        size_t sn = make_req(RN_LINK_CMD, sreq), n = make_req(KINDS[k], req), got = 0;
        slow_cmd = RN_LINK_CMD;
        slow_us = 600000;   // answered 600 ms later: past the pump's 200 ms
        assert(run(&xs, sreq, sn, out, sizeof out, &got, 200) == LINK_E_TIMEOUT);
        link_status_t s = run(&x, req, n, out, sizeof out, &got, 2000);
        CHECK(s == LINK_OK && out[0] == KINDS[k] && executed[KINDS[k]] == 1,
              "0x%02x after a late POLL: %s, answer 0x%02x, executed %d", KINDS[k], link_status_str(s), out[0],
              executed[KINDS[k]]);
        ok += s == LINK_OK && out[0] == KINDS[k];
    }
    printf("  %d of %zu kinds answered as themselves after a late NET POLL\n", ok, sizeof KINDS - 1);
}

// An adapter that keeps answering stale (a fault): the resends end, LINK_E_PROTOCOL, never LINK_OK.
static void test_resends_bounded(void) {
    reset_adapter();
    link_x_t x = {0};
    uint8_t req[8], out[16];
    size_t n = make_req(0x07, req), got = 0;
    mislabel = RN_LINK_CMD;   // every request handled gets an answer under NET's byte (one the adapter can owe)
    link_status_t s = run(&x, req, n, out, sizeof out, &got, 200);
    mislabel = 0;
    CHECK(s == LINK_E_PROTOCOL, "a stale answer every time: %s", link_status_str(s));
    CHECK(executed[0x07] == 1 + (int)LINK_X_RESENDS, "sent %d times, wanted %u", executed[0x07], 1 + LINK_X_RESENDS);
}

// Review 2026-12-02 round 2 item 1: an answer to a command that DID run, its command byte garbled on the wire (no
// checksum), is LINK_E_PROTOCOL at once: never sent again (DELETE i twice deletes another image, RESTART restarts
// twice, a WRITE_END reports failure after it succeeded).
static void test_garbled_not_resent(void) {
    static const uint8_t CMDS[] = {0x05 /* DELETE */, 0x07 /* RESTART */, 0x12 /* WRITE_END */, 0x10, 0x03};
    for (size_t k = 0; k < sizeof CMDS; k++) {
        reset_adapter();
        link_x_t x = {0};
        uint8_t req[8], out[16];
        size_t n = make_req(CMDS[k], req), got = 0;
        corrupt_next = 0x20;   // 0x05 -> 0x25 ...: neither NET's byte nor one given up on
        link_status_t s = run(&x, req, n, out, sizeof out, &got, 200);
        CHECK(s == LINK_E_PROTOCOL, "garbled 0x%02x: %s, wanted garbled", CMDS[k], link_status_str(s));
        CHECK(executed[CMDS[k]] == 1, "garbled 0x%02x: executed %d times, wanted once", CMDS[k], executed[CMDS[k]]);
        CHECK(x.resends == 0, "garbled 0x%02x: sent again %u times", CMDS[k], x.resends);
        // The port works after it.
        link_x_t y = {0};
        uint8_t h = 0x01;
        s = run(&y, &h, 1, out, sizeof out, &got, 200);
        CHECK(s == LINK_OK && out[0] == 0x01, "HELLO after garbled 0x%02x: %s", CMDS[k], link_status_str(s));
    }
    // Garbled into the byte of a command given up on earlier but whose answer was already drained: not stale either.
    reset_adapter();
    link_x_t xs = {0}, x = {0};
    uint8_t sreq[8], req[8], out[16];
    size_t sn = make_req(0x12, sreq), n = make_req(0x05, req), got = 0;
    slow_cmd = 0x12;
    slow_us = 300000;
    assert(run(&xs, sreq, sn, out, sizeof out, &got, 100) == LINK_E_TIMEOUT);
    fk_tick(400000);              // the late WRITE_END answer comes and waits on READY
    corrupt_next = 0x05 ^ 0x12;   // DELETE's answer comes back under WRITE_END's byte
    link_status_t s = run(&x, req, n, out, sizeof out, &got, 200);
    CHECK(s == LINK_E_PROTOCOL && executed[0x05] == 1,
          "DELETE garbled into a drained abandoned byte: %s, executed %d", link_status_str(s), executed[0x05]);
}

// A NET POLL the adapter defers with no record of it here (sent before the main board rebooted): its answer, under NET's
// byte, comes for the next request, which the adapter dropped: sent again, once, and done once.
static void test_stale_net_resent_once(void) {
    static const uint8_t CMDS[] = {0x05, 0x07, 0x12};
    for (size_t k = 0; k < sizeof CMDS; k++) {
        reset_adapter();
        rx[0] = RN_LINK_CMD;   // the POLL being held
        rx[1] = RN_LINK_POLL;
        rx_n = 6;
        deferred = true;
        done_at = fk_us + 50000;
        link_x_t x = {0};
        uint8_t req[8], out[16];
        size_t n = make_req(CMDS[k], req), got = 0;
        link_status_t s = run(&x, req, n, out, sizeof out, &got, 200);
        CHECK(s == LINK_OK && out[0] == CMDS[k] && executed[CMDS[k]] == 1 && x.resends == 1,
              "0x%02x after an unknown deferred POLL: %s, answer 0x%02x, executed %d, resends %u", CMDS[k],
              link_status_str(s), out[0], executed[CMDS[k]], x.resends);
    }
}

// Review round 2 item 2 on the blocking calls: a DELETE (and a WRITE_END, and a NET POLL) timed out, then the same
// command again while the adapter still holds the first: the second's answer is its own (its ordinal), never the
// first's late one.
static void test_same_byte_blocking(void) {
    static const uint8_t CMDS[] = {0x05, 0x12, RN_LINK_CMD, 0x07};
    for (size_t k = 0; k < sizeof CMDS; k++) {
        reset_adapter();
        uint8_t req[8], out[16];
        size_t n = make_req(CMDS[k], req), got = 0;
        slow_cmd = CMDS[k];
        slow_us = 500000;
        link_status_t s = link_call_ms(0, req, n, out, sizeof out, &got, 100);
        CHECK(s == LINK_E_TIMEOUT, "blocking 0x%02x: %s, wanted a timeout", CMDS[k], link_status_str(s));
        memset(out, 0xee, sizeof out);
        s = link_call_ms(0, req, n, out, sizeof out, &got, 2000);
        CHECK(s == LINK_OK && out[0] == CMDS[k] && executed[CMDS[k]] == 2 && out[1] == (uint8_t)last_ord[CMDS[k]],
              "blocking 0x%02x again: %s, answer #%u (own #%d), executed %d", CMDS[k], link_status_str(s), out[1],
              last_ord[CMDS[k]], executed[CMDS[k]]);
        // And with no abandoned exchange, no resync: one HELLO-free exchange.
        int hellos = executed[0x01];
        s = link_call_ms(0, req, n, out, sizeof out, &got, 200);
        CHECK(s == LINK_OK && executed[0x01] == hellos, "blocking 0x%02x clean: %s, %d HELLOs", CMDS[k],
              link_status_str(s), executed[0x01] - hellos);
    }
}

// The resync HELLO itself lost (sent in the very microsecond the late answer was raised: taken as its read, the late
// answer gone with it): another HELLO after LINK_X_RESYNC_MS, then the request, run once, its own answer.
static void test_resync_hello_lost(void) {
    reset_adapter();
    link_x_t xs = {0}, x = {0};
    uint8_t req[8], out[16];
    size_t n = make_req(0x05, req), got = 0;
    slow_cmd = 0x05;
    slow_us = 500000;
    assert(run(&xs, req, n, out, sizeof out, &got, 100) == LINK_E_TIMEOUT);
    // The adapter answers and that answer is lost to a HELLO clocked in over it, as on the bench: READY drops, nothing
    // owed, but the main board can't know.
    fk_tick(500000);
    adapter_poll();
    rx_n = 1; rx[0] = 0x01; adapter_poll();   // (any bytes while responding: the read; idle)
    CHECK(!ready && !responding, "fake: the late answer not taken as read");
    int hellos = executed[0x01];
    link_status_t s = run(&x, req, n, out, sizeof out, &got, 2000);
    CHECK(s == LINK_OK && out[0] == 0x05 && executed[0x05] == 2 && out[1] == (uint8_t)last_ord[0x05],
          "DELETE after a lost late answer: %s, answer #%u (own #%d), executed %d", link_status_str(s), out[1],
          last_ord[0x05], executed[0x05]);
    CHECK(executed[0x01] == hellos + 1, "resync HELLOs: %d, wanted 1", executed[0x01] - hellos);
    // A port never sure (the adapter dead after the abandoned request): the request times out within its own time,
    // never sent.
    reset_adapter();
    link_x_t xa = {0}, xb = {0};
    slow_cmd = 0x05;
    slow_us = 100000000;   // never answers in this test
    assert(run(&xa, req, n, out, sizeof out, &got, 100) == LINK_E_TIMEOUT);
    uint64_t t = fk_us;
    s = run(&xb, req, n, out, sizeof out, &got, 1000);
    CHECK(s == LINK_E_TIMEOUT && executed[0x05] == 1, "never sure: %s, executed %d", link_status_str(s), executed[0x05]);
    CHECK(fk_us - t <= (uint64_t)LINK_X_SEND_MS * 1000u + 400000u, "never sure: took %llu us",
          (unsigned long long)(fk_us - t));
}

// Review round 3 item 1: the other core's blocking call at the moment this core's exchange lets go of the port -- its
// timeout (x_await), its cancel (link_x_cancel) -- must find the port unsure (s_abandoned) and resync first: a late
// answer to the given-up request under the same command byte is never taken as its own.
static int other_core_ok(uint8_t cmd) {
    return hook_s == LINK_OK && hook_out[0] == cmd && hook_out[1] == (uint8_t)last_ord[cmd] && executed[cmd] == 2;
}
static void test_cross_core_release(void) {
    static const uint8_t CMDS[] = {0x05, RN_LINK_CMD, 0x12};
    for (size_t k = 0; k < sizeof CMDS; k++) {
        const uint8_t cmd = CMDS[k];
        uint8_t req[8], out[16];
        size_t n = make_req(cmd, req), got = 0;
        // x_await's timeout
        reset_adapter();
        link_x_t xs = {0};
        slow_cmd = cmd;
        slow_us = 500000;
        hook_cmd = cmd;
        hook_armed = 1;
        hook_ran = 0;
        link_status_t s = run(&xs, req, n, out, sizeof out, &got, 100);
        CHECK(s == LINK_E_TIMEOUT && hook_ran == 1, "timeout 0x%02x: %s, hook %d", cmd, link_status_str(s), hook_ran);
        CHECK(other_core_ok(cmd), "other core at 0x%02x's timeout: %s, answer 0x%02x #%u (own #%d), executed %d",
              cmd, link_status_str(hook_s), hook_out[0], hook_out[1], last_ord[cmd], executed[cmd]);
        // link_x_cancel, before the exchange's due
        reset_adapter();
        link_x_t xc = {0};
        slow_cmd = cmd;
        slow_us = 500000;
        for (int pass = 0; pass < 100; pass++) {   // (a resync HELLO first, if the port is unsure: the request after it)
            s = link_x_call(&xc, 0, req, n, out, sizeof out, &got, 100);
            if (s != LINK_E_PENDING || (xc.state == 2 && !xc.resync)) break;
            fk_tick(1000);
        }
        CHECK(s == LINK_E_PENDING && xc.state == 2, "cancel 0x%02x: in flight: %s state %u", cmd, link_status_str(s), xc.state);
        fk_tick(50000);
        hook_armed = 1;
        hook_ran = 0;
        link_x_cancel(&xc);
        CHECK(hook_ran == 1 && !link_x_busy(&xc), "cancel 0x%02x: hook %d", cmd, hook_ran);
        CHECK(other_core_ok(cmd), "other core at 0x%02x's cancel: %s, answer 0x%02x #%u (own #%d), executed %d",
              cmd, link_status_str(hook_s), hook_out[0], hook_out[1], last_ord[cmd], executed[cmd]);
        // port_free letting go of an owner that never came back (due + STALE_GRACE_US): its command given up on too
        reset_adapter();
        link_x_t xo = {0};
        slow_cmd = cmd;
        slow_us = 1500000;
        for (int pass = 0; pass < 100; pass++) {
            s = link_x_call(&xo, 0, req, n, out, sizeof out, &got, 100);
            if (s != LINK_E_PENDING || (xo.state == 2 && !xo.resync)) break;
            fk_tick(1000);
        }
        CHECK(s == LINK_E_PENDING && xo.state == 2, "stale owner 0x%02x: in flight: %s", cmd, link_status_str(s));
        fk_tick(1200000);
        memset(out, 0xee, sizeof out);
        fk_core = 1;
        s = link_call_ms(0, req, n, out, sizeof out, &got, 3000);
        fk_core = 0;
        CHECK(s == LINK_OK && out[0] == cmd && out[1] == (uint8_t)last_ord[cmd] && executed[cmd] == 2,
              "after a stale owner's 0x%02x: %s, answer 0x%02x #%u (own #%d), executed %d", cmd, link_status_str(s),
              out[0], out[1], last_ord[cmd], executed[cmd]);
        s = link_x_call(&xo, 0, req, n, out, sizeof out, &got, 100);
        CHECK(s == LINK_E_TIMEOUT && !link_x_busy(&xo), "the stale owner back: %s", link_status_str(s));
    }
}

// Review round 3 item 3: a blocking call's resync on an unsure port stays within the call's own ready_ms (romnet's
// pump POLL at 200 ms, not LINK_X_RESYNC_MS's 300): each HELLO's wait bounded by the time left.
static void test_resync_within_ready_ms(void) {
    static const uint32_t READY[] = {50, 200, 450, 1000};
    for (size_t k = 0; k < sizeof READY / sizeof READY[0]; k++) {
        reset_adapter();
        uint8_t req[8], out[16];
        size_t n = make_req(RN_LINK_CMD, req), got = 0;
        slow_cmd = 0x05;   // a DELETE given up on, the adapter busy with it for long
        slow_us = 100000000;
        uint8_t del[8];
        size_t dn = make_req(0x05, del);
        link_status_t s = link_call_ms(0, del, dn, out, sizeof out, &got, 100);
        CHECK(s == LINK_E_TIMEOUT, "resync bound: the DELETE: %s", link_status_str(s));
        uint64_t t = fk_us;
        s = link_call_ms(0, req, n, out, sizeof out, &got, READY[k]);
        uint64_t took = fk_us - t;
        CHECK(s == LINK_E_TIMEOUT && took <= (uint64_t)READY[k] * 1000u + 5000u,
              "a POLL at %u ms on an unsure port: %s after %llu us", READY[k], link_status_str(s),
              (unsigned long long)took);
    }
}

int main(void) {
    link_set_board(&LINK_BOARD_MAINBOARD);
    link_init();
    test_plain();
    test_late_poll_counted();
    test_late_answer(RN_LINK_CMD, 200, 800000);   // the pump's POLL (200 ms), deferred 800 ms
    test_late_answer(0x12, 300, 900000);          // a WRITE_END given up on after 300 ms, done after 900 ms
    test_late_answer(0x01, 100, 400000);          // a HELLO probe (LINK_PROBE_MS) answered late
    test_resends_bounded();
    test_garbled_not_resent();
    test_stale_net_resent_once();
    test_same_byte_blocking();
    test_resync_hello_lost();
    const uint64_t longest = max_step_us;   // (its other core's blocking calls run inside a step)
    test_cross_core_release();
    max_step_us = longest;
    test_resync_within_ready_ms();
    printf("  longest link_x_call step: %llu us\n", (unsigned long long)max_step_us);
    CHECK(max_step_us < 10000, "a link_x_call step took %llu us", (unsigned long long)max_step_us);
    if (fails) { printf("test_link_x: %d FAILED\n", fails); return 1; }
    printf("test_link_x: all %d checks passed\n", checks);
    return 0;
}
