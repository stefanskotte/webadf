// `rom net on|off` kept across restarts, and the web app's romnet switch: see net_setting.h.
#include "net_setting.h"

#include <string.h>

#define MAGIC_V1 0x524E4554u   // "RNET": on, port (before the web app's switch: read as seq 0)
#define MAGIC_V2 0x524E4532u   // "RNE2": on, port, and the web app's seq (romNet.seq) it carries

static void put32(uint8_t *o, uint32_t v) { o[0] = (uint8_t)(v >> 24); o[1] = (uint8_t)(v >> 16); o[2] = (uint8_t)(v >> 8); o[3] = (uint8_t)v; }
static uint32_t get32(const uint8_t *i) { return (uint32_t)i[0] << 24 | (uint32_t)i[1] << 16 | (uint32_t)i[2] << 8 | i[3]; }

void net_setting_encode(bool on, int port, uint32_t seq, uint8_t out[NET_SETTING_BYTES]) {
    put32(out, MAGIC_V2);
    out[4] = on ? 1 : 0; out[5] = (uint8_t)port; out[6] = (uint8_t)~out[4]; out[7] = (uint8_t)~out[5];
    put32(out + 8, seq);
    put32(out + 12, ~seq);
}

bool net_setting_decode(const uint8_t in[NET_SETTING_BYTES], bool *on, int *port, uint32_t *seq) {
    uint32_t m = get32(in);
    if ((m != MAGIC_V1 && m != MAGIC_V2) || in[6] != (uint8_t)~in[4] || in[7] != (uint8_t)~in[5] || in[4] > 1 || in[5] > 1)
        return false;
    uint32_t s = 0;
    if (m == MAGIC_V2) {
        s = get32(in + 8);
        if (get32(in + 12) != ~s) return false;
    }
    *on = in[4] == 1;
    *port = in[5];
    *seq = s;
    return true;
}

bool net_setting_web(uint32_t seq, bool on, int want_port) {
    int port;
    const bool cur = net_setting_on(&port);
    const uint32_t ack = net_setting_ack();
    if (seq == ack) return false;   // handled (or never chosen in the web app, and nothing to reset)
    // seq 0: the web app has never chosen (a re-paired board carrying the old row's ack): the ack is reset, the switch
    // stays as the board has it (its default, or the console's word).
    // A port named (0 A, 1 B) is taken with the switch; -1 (none named) keeps the record's.
    net_setting_want_seq(seq ? on : cur, seq && (want_port == 0 || want_port == 1) ? want_port : port, seq);
    return true;
}

#ifdef NET_SETTING_HOST   // (the host tests: kept in memory, written at once)
#ifndef NET_SETTING_HOST_DEFAULT_ON
#define NET_SETTING_HOST_DEFAULT_ON 0
#endif
static uint8_t s_rec[NET_SETTING_BYTES];
void net_setting_host_reset(void) { memset(s_rec, 0, sizeof s_rec); }
static bool host_read(bool *on, int *port, uint32_t *seq) {
    *on = false; *port = 0; *seq = 0;
    if (net_setting_decode(s_rec, on, port, seq)) return true;
    *on = NET_SETTING_HOST_DEFAULT_ON; *port = 0; *seq = 0;
    return false;
}
bool net_setting_on(int *port) { bool on; uint32_t s; host_read(&on, port, &s); return on; }
uint32_t net_setting_ack(void) { bool on; int p; uint32_t s; host_read(&on, &p, &s); return s; }
void net_setting_want_seq(bool on, int port, uint32_t seq) { net_setting_encode(on, port, seq, s_rec); }
void net_setting_want(bool on, int port) { net_setting_want_seq(on, port, net_setting_ack()); }
bool net_setting_service(void) { return false; }
#else
#include "hardware/flash.h"
#include "hardware/address_mapped.h"   // XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE
#include "pico/flash.h"
// The sector, counted from the top (net_setting.h): the seventh on the main board; the combined board (WF_ROM_HOST)
// names its own, clear of the floppy's stores (its CMakeLists.txt passes NET_SETTING_SECTOR_FROM_TOP).
#ifndef NET_SETTING_SECTOR_FROM_TOP
#define NET_SETTING_SECTOR_FROM_TOP 7
#endif
#define NS_FLASH_OFFSET (PICO_FLASH_SIZE_BYTES - NET_SETTING_SECTOR_FROM_TOP * FLASH_SECTOR_SIZE)
// With no record stored: off on the main board (`rom net on` or the web app turns it on); the combined board, which has
// no rom console, starts on port A instead (NET_SETTING_DEFAULT_ON) until the web app says otherwise.
#ifndef NET_SETTING_DEFAULT_ON
#define NET_SETTING_DEFAULT_ON 0
#endif

// The wanted setting behind a seqlock (review 2026-12-02 round 2 item 3): s_want_gen is even while the fields are
// whole; a writer makes it odd (taken by compare-and-swap, so two writers on two cores never interleave: the second
// waits for the first's even), writes the fields, then makes it even again, two past where it started. A reader takes
// the generation (retrying or deferring while odd), the fields, then the generation again: changed, the read may be
// torn: retried (net_setting_on, net_setting_ack) or left for the next pass (net_setting_service). __dmb() between the
// generation and the fields on both sides: core0 and core1 see each other's stores in program order only past a
// barrier. A want is owed while s_want_gen differs from s_done_gen; the service takes a want by its generation
// (s_done_gen = the one it read), so a want that lands while it reads or writes the flash keeps a newer generation and
// is written at the next service, never dropped (review 2026-12-02 item 13).
#include "hardware/sync.h"   // __dmb
#define NS_DMB() __dmb()
#ifndef NET_SETTING_TEST_TORN
#define NET_SETTING_TEST_TORN(where) ((void)0)
#endif
static volatile bool s_want_on;
static volatile int s_want_port;
static volatile uint32_t s_want_seq;
static volatile uint32_t s_want_gen, s_done_gen;
static bool owed(void) { return s_want_gen != s_done_gen; }

typedef struct { bool on; int port; uint32_t seq; } ns_view_t;

// A seqlock's writer side: the generation from even g to odd g + 1 (compare-and-swap: one writer at a time, any core;
// from_zero: only if nothing was ever written), then seq_end to g + 2.
static bool seq_begin(volatile uint32_t *gen, uint32_t *g, bool from_zero) {
    uint32_t v = 0;
    if (from_zero) {   // (anything there but 0: someone writes or wrote first)
        if (!__atomic_compare_exchange_n(gen, &v, 1, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return false;
    } else {
        v = __atomic_load_n(gen, __ATOMIC_RELAXED);
        for (;;) {
            if (v & 1) {   // another core's writer inside: wait for its even
                v = __atomic_load_n(gen, __ATOMIC_RELAXED);
                continue;
            }
            if (__atomic_compare_exchange_n(gen, &v, v + 1, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) break;
        }
    }
    *g = v;
    NS_DMB();   // odd seen before any field moves
    return true;
}
static void seq_end(volatile uint32_t *gen, uint32_t g) {
    NS_DMB();   // the fields whole before the generation is even again
    __atomic_store_n(gen, g + 2, __ATOMIC_RELEASE);
}

// One read of the want under its seqlock: false (nothing read) while a writer is inside or one came in meanwhile.
static bool want_read(ns_view_t *v, uint32_t *gen) {
    uint32_t g = __atomic_load_n(&s_want_gen, __ATOMIC_ACQUIRE);
    if (g & 1) return false;
    NS_DMB();
    v->on = s_want_on;
    NET_SETTING_TEST_TORN(2);   // (test_net_setting: another core's want lands mid-read)
    v->port = s_want_port;
    v->seq = s_want_seq;
    NS_DMB();
    if (__atomic_load_n(&s_want_gen, __ATOMIC_ACQUIRE) != g) return false;
    *gen = g;
    return true;
}

// Read once and kept (the console asks every pass; a flash read under core0's flash write would stall it). NOTRANSLATE:
// from a partitioned (A/B) boot XIP_BASE is the running partition, and the top of flash past it faults (bench 6af5bcd8
// and 939892eb: core1 hard-faulted at its first idle pass, the USB console dead; key_store.c's note).
// The kept view has a seqlock of its own (s_kept_gen), read by any core; written by the service, and once by the first
// stored_read (from_zero: a second core's late first read never puts the flash's record over a newer kept view).
static volatile bool s_read, s_on;
static volatile int s_port;
static volatile uint32_t s_seq;
static volatile uint32_t s_kept_gen;
static void kept_write_if(bool on, int port, uint32_t seq, bool from_zero) {
    uint32_t g;
    if (!seq_begin(&s_kept_gen, &g, from_zero)) return;
    s_on = on; s_port = port; s_seq = seq;
    seq_end(&s_kept_gen, g);
}
static void kept_write(bool on, int port, uint32_t seq) { kept_write_if(on, port, seq, false); }
static void kept_read(ns_view_t *v) {
    for (;;) {
        uint32_t g = __atomic_load_n(&s_kept_gen, __ATOMIC_ACQUIRE);
        NS_DMB();
        v->on = s_on; v->port = s_port; v->seq = s_seq;
        NS_DMB();
        if (!(g & 1) && __atomic_load_n(&s_kept_gen, __ATOMIC_ACQUIRE) == g) return;
    }
}
static void stored_read(void) {
    if (s_read) return;
    bool on = false;
    int p = 0;
    uint32_t q = 0;
    if (net_setting_decode((const uint8_t *)(XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE + NS_FLASH_OFFSET), &on, &p, &q))
        kept_write_if(on, p, q, true);
    else if (NET_SETTING_DEFAULT_ON)
        kept_write_if(true, 0, 0, true);
    s_read = true;
}

// The setting as it counts now: a wanted one at once (the router follows it now; the flash catches up at the next
// service, which on the combined board waits for an idle drive), else the kept one. A want being written meanwhile:
// read again (a writer is a handful of stores; the bound only guards a writer stopped mid-way: then the kept view).
static void current(ns_view_t *v) {
    stored_read();
    for (int tries = 0; tries < 1000; tries++) {
        uint32_t g;
        if (!want_read(v, &g)) continue;
        if (g != s_done_gen) return;   // owed: the want counts
        break;
    }
    kept_read(v);
}

bool net_setting_on(int *port) {
    ns_view_t v;
    current(&v);
    *port = v.port;
    return v.on;
}

uint32_t net_setting_ack(void) {
    ns_view_t v;
    current(&v);
    return v.seq;
}

void net_setting_want_seq(bool on, int port, uint32_t seq) {
    uint32_t g;
    (void)seq_begin(&s_want_gen, &g, false);
    s_want_on = on;
    NET_SETTING_TEST_TORN(1);   // (test_net_setting: another core reads mid-write)
    s_want_port = port;
    s_want_seq = seq;
    seq_end(&s_want_gen, g);
}
void net_setting_want(bool on, int port) { net_setting_want_seq(on, port, net_setting_ack()); }

static void program(void *page) {
    flash_range_erase(NS_FLASH_OFFSET, FLASH_SECTOR_SIZE);
    flash_range_program(NS_FLASH_OFFSET, (const uint8_t *)page, FLASH_PAGE_SIZE);
}

bool net_setting_service(void) {
    if (!owed()) return false;
    stored_read();
    // The latest want, read whole under its seqlock; a writer inside or one meanwhile: left for the next pass (owed
    // stays: its generation is not taken).
    ns_view_t w;
    uint32_t gen;
    if (!want_read(&w, &gen)) return false;
#ifdef NET_SETTING_TEST_WINDOW
    NET_SETTING_TEST_WINDOW();   // (test_net_setting: another core's want lands here, after the read)
#endif
    ns_view_t was;
    kept_read(&was);
    // The kept view moves first, then the generation taken: a reader on the other core sees the new setting throughout
    // (never the old one for the length of the write, which would switch the router off and on again).
    kept_write(w.on, w.port, w.seq);
    NS_DMB();
    s_done_gen = gen;   // (a want after gen stays owed: written at the next service)
    if (w.on == was.on && (!w.on || w.port == was.port) && w.seq == was.seq) return false;   // (already so: no write)
    static uint8_t page[FLASH_PAGE_SIZE];
    memset(page, 0xFF, sizeof page);
    net_setting_encode(w.on, w.port, w.seq, page);
    // A failed write: back to the stored record, the switch and the ack too, so the server's next body asks again.
    if (flash_safe_execute(program, page, 1000) != PICO_OK) kept_write(was.on, was.port, was.seq);
    return true;
}
#endif
