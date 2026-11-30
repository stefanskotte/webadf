// Transfer over romnet: see rom_xfer.h. Device-only: every decision is amiga_send.c's (host-tested in wifi-floppy) or
// rom_xfer_ops.c's (test/test_xfer.c); this file holds the buffers, the key and the inputs.
#include "rom_xfer.h"

#include <stdio.h>
#include <string.h>
#include "amiga_send.h"
#include "amiga_tcp.h"
#include "hardware/psram.h"
#include "key_store.h"
#include "pico/rand.h"
#include "pico/time.h"
#include "rom_xfer_ops.h"
#include "net_nat.h"   // RN_NAT_AMIGA
#include "romnet_router.h"
#include "wf_log.h"

#define AMIGA_LIVE_MS 10000u   // the Amiga sent a datagram this lately: its driver runs (the floppy's 10 s)

// In PSRAM, as on the floppy (wifi-floppy main.c): SRAM would come out of the heap TLS allocates from.
static __uninitialized_psram("xq") char s_queue[AS_QUEUE_BYTES + 1];
static __uninitialized_psram("xc") uint8_t s_chunk[AS_UP_RING_BYTES];
static __uninitialized_psram("xu") as_up_t s_up;
static __uninitialized_psram("xr") as_req_t s_req;
static __uninitialized_psram("xt") uint8_t s_ring[AMIGA_TCP_RING_BYTES];

static amiga_send_t s_send;
static as_ops_t s_ops;
static bool s_on;
static uint32_t s_xfer_v, s_req_v;
static bool s_xfer_seen, s_req_seen, s_standby;
static rom_poll_xfer_t s_poll;
static char s_key_hex[2 * KEY_STORE_BYTES + 1];

static bool backed(void *p, size_t n) { return psram_check_address((uint8_t *)p + n - 1); }

bool rom_xfer_init(rom_client_t *c, const char *const *token) {
    if (s_on) return true;
    if (!psram_is_available() || !backed(s_queue, sizeof s_queue) || !backed(s_chunk, sizeof s_chunk) ||
        !backed(&s_up, sizeof s_up) || !backed(&s_req, sizeof s_req) || !backed(s_ring, sizeof s_ring)) {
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
    amiga_tcp_sock_ops(&s_ops, s_ring);
    rom_xfer_http_ops(&s_ops, c, token);
    as_init(&s_send, &s_ops, s_queue, s_chunk, &s_up);
    as_set_key(&s_send, s_key_hex);
    as_set_req(&s_send, &s_req);
    s_on = true;
    return true;
}

void rom_xfer_body_take(char *body) {
    if (s_on) rom_xfer_body(body, &s_xfer_v, &s_xfer_seen, &s_req_v, &s_req_seen, &s_standby);
}

// Each file's start and end with its rate, in the log (bench 2026-11-30: Transfer said 13-14 KB/s; this says what the
// board saw): a file down (AS_FILE_SENT .. AS_AWAIT_OK) and up (AS_UP_OPEN .. AS_UP_CLOSE), by the engine's phase.
static struct { int dir; uint32_t t0, size; char name[AS_ID_MAX + 1]; } s_f;   // dir: 0 none, 1 down, 2 up
static uint32_t ms_now(void) { return to_ms_since_boot(get_absolute_time()); }
static void observe(void) {
    as_phase_t ph = s_send.phase;
    int dir = ph >= AS_FILE_SENT && ph <= AS_AWAIT_OK ? 1 : ph >= AS_UP_OPEN && ph <= AS_UP_CLOSE ? 2 : 0;
    if (dir == s_f.dir) return;
    if (s_f.dir) {
        uint32_t ms = ms_now() - s_f.t0;
        wf_logf(WF_INFO, "transfer: %s %.12s %lu bytes in %lu ms: %lu KB/s", s_f.dir == 1 ? "to the Amiga" : "from the Amiga",
                s_f.name, (unsigned long)s_f.size, (unsigned long)ms, (unsigned long)(ms ? s_f.size / ms : 0));
    }
    s_f.dir = dir;
    if (dir) {
        s_f.t0 = ms_now();
        s_f.size = dir == 1 ? s_send.size : s_up.size;
        snprintf(s_f.name, sizeof s_f.name, "%s", dir == 1 ? s_send.id : s_up.tag);
        wf_logf(WF_INFO, "transfer: %s %.12s, %lu bytes", dir == 1 ? "to the Amiga" : "from the Amiga", s_f.name,
                (unsigned long)s_f.size);
    }
}

void rom_xfer_tick(void) {
    if (!s_on) return;
    bool net_on = romnet_router_on();
    // The Amiga is always 10.42.0.2 on romnet (romnet_proto.h); Network "on" is the router's `rom net on`.
    as_set_inputs(&s_send, net_on, net_on ? RN_NAT_AMIGA : 0, s_xfer_v);
    as_set_req_version(&s_send, s_req_v);
    uint32_t up = romnet_router_last_up_ms(), now = to_ms_since_boot(get_absolute_time());
    as_set_amiga_live(&s_send, net_on && up && now - up < AMIGA_LIVE_MS);
    as_set_standby(&s_send, s_standby);   // one Amiga, two boards: the other board serves it (romnet spec phase 5, rule 2)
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
