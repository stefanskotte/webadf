// romnet phase 3, the transport under a running OS (romnet.c, link.c's NET, rom_bus.pio's rom_knock): the knock watch
// as the state machine runs it (a small PIO emulator over its assembled words), against near misses and Kickstart-like
// read streams; the unlock; a session with a C model of the driver (UP and DOWN frames, the link's NET POLL from a C
// model of the main board, its answer deferred); the overlay put back byte for byte however a session ends (LOCK, a
// stray read, a reset's vector fetch, silence); the overlay's place in 512 KB and 256 KB images, and none.
// Run: make -C wifi-rom/firmware/sim/test
#include <stdlib.h>
#include <string.h>
#include "crc32.h"
#include "flash_host.h"
#include "harness.h"
#include "link.h"
#include "linkstub/link_stub.h"
#include "rom_bus.h"
#include "romnet.h"
#include "romswitch.h"
#include "net_echo.h"
#include "net_nat.h"
#include "rn_client.h"

static uint16_t table[ROM_TABLE_WORDS];
uint16_t *wifirom_sim_table = table;
int wifirom_sim_role_cache = -1;
static uint64_t now_us;
uint64_t time_us_64(void) { return now_us; }
uint32_t wifirom_sim_fine_us(void) { return (uint32_t)now_us; }
void wifirom_sim_menu_event(int ev) { (void)ev; }
uint32_t rom_bus_reads(void) { return 0; }
uint32_t rom_bus_last_word_index(void) { return 0; }
uint32_t rom_bus_late(void) { return 0; }
void fw_hw_watchdog_start(uint32_t ms) { (void)ms; }
void fw_hw_watchdog_feed(void) {}
void fw_hw_watchdog_stop(void) {}
int fw_hw_reboot_flash_update(uint32_t off, uint32_t ms) { (void)off; (void)ms; return 0; }
static link_buf_t lb;
link_stub_dma_t link_stub_dma;
bool link_stub_ncs = true, link_stub_ready;
static romswitch_t sw;

// ---- rom_knock, as PIO1 SM2 runs it: the words pioasm makes of it (adapter build/rom_bus.pio.h, checked by the
// Makefile when that header is there), on a small emulator of the instructions they use.

static const uint16_t KNOCK[] = {0x00c0, 0x4012, 0x406e, 0xa046, 0x00ac, 0x00c7, 0x0005, 0x00c7,
                                 0x4012, 0xa056, 0x00ac, 0x8000, 0x00c0, 0x000c};
#define KN (sizeof KNOCK / sizeof KNOCK[0])

typedef struct { uint32_t x, y, isr; unsigned pc, pushes; } pio_t;

static uint32_t rev32(uint32_t v) { uint32_t r = 0; for (int i = 0; i < 32; i++) r |= (v >> i & 1u) << (31 - i); return r; }

// One cycle: /OE (the jmp pin), the address (in base A0, 18 bits). Only the instructions rom_knock has.
static void pio_step(pio_t *p, bool oe_high, uint32_t addr) {
    uint16_t in = KNOCK[p->pc];
    unsigned op = in >> 13, a = in & 0x1f, next = (p->pc + 1) % KN;
    if (op == 0) {   // jmp cond, addr
        unsigned cond = in >> 5 & 7;
        bool take = cond == 0 || (cond == 5 && p->x != p->y) || (cond == 6 && oe_high);
        if (cond != 0 && cond != 5 && cond != 6) abort();
        p->pc = take ? a : next;
        return;
    }
    if (op == 2) {   // in src, n: shift right, the data into the top
        unsigned src = in >> 5 & 7, n = a ? a : 32;
        uint32_t d = src == 0 ? addr & ((1u << n) - 1) : src == 3 ? 0 : (abort(), 0);
        p->isr = (n == 32 ? 0 : p->isr >> n) | d << (32 - n);
    } else if (op == 5) {   // mov y, isr / ::isr
        unsigned dst = in >> 5 & 7, mop = in >> 3 & 3, src = in & 7;
        if (dst != 2 || src != 6) abort();
        p->y = mop == 2 ? rev32(p->isr) : p->isr;
    } else if (op == 4) {   // push noblock
        p->pushes++;
        p->isr = 0;
    } else {
        abort();
    }
    p->pc = next;
}

// A read at word idx: /OE low for 12 cycles, then high for 12 (the state machine runs at 200 MHz, a read lasts ~250 ns).
static void pio_read(pio_t *p, uint32_t idx) {
    for (int c = 0; c < 12; c++) pio_step(p, false, idx);
    for (int c = 0; c < 12; c++) pio_step(p, true, idx);
}

static pio_t knock_new(void) { pio_t p = {.x = RN_K0}; return p; }

// ---- the bus: the driver's reads, as the adapter sees them

static romnet_t *R;
static const rom_entry_t *E;
static pio_t knock;
static bool session_open_now(void) { return R->state != RS_NONE; }

// A read: the word the 68000 gets, and the adapter's side of it: the knock watch while no session runs (then the
// session from the knock on, as romserve.c starts it), the session's reads otherwise.
// The bench model (the stream's rate): what a read costs the 68000 at 7.09 MHz (141 ns a cycle) in romnettest's
// loops, in ns (else 1 us a read, as everywhere else). An UP word: its asm loop, moveq 4 + move.w (a1)+ 8 + two add.w 8
// + add.l 8 + tst.w d8(a0,d0.l) 14 + dbf 10 = 52 cycles; a DOWN word: move.w (a0)+ 8, move.w to (a1)+ 8, two add.w 8,
// dbf 10 = 34; a status poll's read and the rest ~30 (C).
static bool model;
static unsigned model_slow = 1;   // (the 68000 this many times slower: code and data in chip RAM, the display's DMA)
static unsigned model_class[3] = {10, 10, 10};   // (per kind of read, in tenths: UP words, DOWN words, the rest)
static uint64_t model_ns;
static uint32_t model_reads[3];
static bool in_pump;
static int lose_answer_every;   // (the model's main board loses every n-th answer to a POLL carrying an echo: it sends
                                //  that echo again, already delivered)
static void (*pump)(void);
static uint32_t OV;
static unsigned OVN;
static uint16_t rd(uint32_t idx) {
    if (!model) now_us += 1;
    else {
        unsigned c = idx - RN_WIN < 0x10000u ? 0 : idx - OV - RN_OV_DATA < 0x400u ? 1 : 2;
        static const unsigned cost[3] = {7330, 4790, 4230};
        model_reads[c]++;
        model_ns += cost[c] * model_slow * model_class[c] / 10;
        now_us += model_ns / 1000;
        model_ns %= 1000;
        if (pump && !in_pump) { in_pump = true; pump(); in_pump = false; }   // (the main board runs meanwhile)
    }
    uint16_t w = table[idx];
    if (session_open_now()) { romnet_read(R, E, idx, (uint32_t)now_us); return w; }
    unsigned before = knock.pushes;
    pio_read(&knock, idx);
    if (knock.pushes != before) romnet_knock(R, E, (uint32_t)now_us);
    return w;
}
static void wait_us(uint32_t us) { now_us += us; romnet_poll(R, E, (uint32_t)now_us); }

static uint8_t img512[K256 * 2], img512n[K256 * 2], img256[K256];

static void make512(uint8_t *p, unsigned seed, unsigned pad) {
    make_payload(p, 2 * K256, 40, 68, seed);
    for (unsigned i = 0; i < 8; i++) p[2 * RN_CHECKSUM_W - 2 * 8 + 2 * i] = 0x4e, p[2 * RN_CHECKSUM_W - 2 * 8 + 2 * i + 1] = 0x71;
    for (unsigned i = 0; i < pad; i++) p[2 * (RN_CHECKSUM_W - 1 - i)] = p[2 * (RN_CHECKSUM_W - 1 - i) + 1] = 0xff;
}

// Three images: 0 a 512 KB one with 100 words of padding before its checksum, 1 one with 10 (no overlay), 2 a 256 KB.
static void setup(int serve) {
    host_reset_flash();
    memset(table, 0x5a, sizeof table);
    now_us = 1000000;
    make512(img512, 1, 100);
    make512(img512n, 2, 10);
    make_payload(img256, K256, 34, 5, 3);
    CHECK(host_add_image(img512, 2 * K256) != HOST_ADD_FAIL);
    CHECK(host_add_image(img512n, 2 * K256) != HOST_ADD_FAIL);
    CHECK(host_add_image(img256, K256) != HOST_ADD_FAIL);
    CHECK(romswitch_init(&sw));
    CHECK(sw.count == 3);
    CHECK(romswitch_load(&sw, serve));
    link_init(&lb, &sw);
    R = link_net();
    E = &sw.entries[serve];
    knock = knock_new();
}

static bool image_whole(void) {
    for (uint32_t w = 0; w < ROM_TABLE_WORDS; w++)
        if (table[w] != rom_entry_word(E, w)) return false;
    return true;
}

// ---- the driver (romnettest's transport, in C)

static uint16_t status(void) {
    uint16_t s = rd(OV + RN_OV_STATUS), c = rd(OV + RN_OV_CHECK);
    return (uint16_t)~c == s ? s : 0;
}
// Polls STATUS until it is want (or want2), at most n times, calling tick between; returns what it read last.
// (pump: the main board meanwhile, in the end-to-end tests: the real net_echo.c)
static uint16_t poll_for(uint16_t want, uint16_t want2, int n, void (*tick)(void)) {
    uint16_t s = 0;
    for (int t = 0; t < n; t++) {
        s = status();
        if (s == want || s == want2 || (want2 == RN_ST_NODOWN && s == RN_ST_DOWNSOON)) return s;   // (soon: none yet)
        if (want == RN_ST_UPCLEAR && s == RN_ST_UPCLEAR_DOWN) return RN_ST_UPCLEAR;   // (and a DOWN coming)
        if (tick) tick();
        if (pump) pump();
        wait_us(2);
    }
    return s;
}

static const uint32_t KEYS[8] = {RN_K0, RN_K1, RN_K2, RN_K3, RN_K4, RN_K5, RN_K6, RN_K7};
static uint16_t ov_image0;

static bool open_session(void) {
    unsigned n;
    OV = romnet_overlay(E, &n);
    OVN = n;
    if (!OV) return false;
    ov_image0 = rd(OV + RN_OV_STATUS);
    rd(KEYS[0]);
    rd(KEYS[1]);
    wait_us(RN_KNOCK_WAIT_US);
    for (int i = 2; i < 8; i++) rd(KEYS[i]);
    uint16_t s = poll_for(RN_ST_OPEN, RN_ST_OPEN_KT, 100, NULL);
    return s == RN_ST_OPEN || s == RN_ST_OPEN_KT;
}

// UP: the frame as window reads. Returns the status it ended with (UPOK/UPBAD + seq, BUSY, or 0).
static int lose_word_at = -1;   // the adapter's log loses this data word (romnet_lost)
static uint32_t up_sum_sent;   // the last UP frame's rn_sum
static uint32_t up_data_sum;   // ... of its data alone, under seq 0 (its echo, whatever its dseq, must have the same)
static uint16_t up(uint8_t seq, const uint8_t *d, uint16_t len, bool bad_crc) {
    rd(RN_SAY + RN_SAY_UPREQ);
    uint16_t s = poll_for(RN_ST_UPGO, RN_ST_BUSY, 100, NULL);
    if (s != RN_ST_UPGO) return s;
    uint32_t sum = rn_sum_step(rn_sum_step(0, seq), len);
    rd(RN_WIN + seq);
    rd(RN_WIN + len);
    for (uint32_t i = 0; i < (len + 1u) / 2; i++) {
        uint16_t v = (uint16_t)(d[2 * i] << 8 | (2 * i + 1 < len ? d[2 * i + 1] : 0));
        sum = rn_sum_step(sum, v);
        if ((int)i == lose_word_at) { now_us++; romnet_lost(R, 1); continue; }
        rd(RN_WIN + v);
    }
    up_sum_sent = sum;
    up_data_sum = rn_sum_step(rn_sum_step(0, 0), len);
    for (uint32_t i = 0; i < (len + 1u) / 2; i++) up_data_sum = rn_sum_step(up_data_sum, (uint16_t)(d[2 * i] << 8 | (2 * i + 1 < len ? d[2 * i + 1] : 0)));
    if (bad_crc) sum ^= 1;
    rd(RN_WIN + (sum >> 16));
    rd(RN_WIN + (sum & 0xffff));
    rd(RN_SAY + RN_SAY_UPEND);
    return poll_for((uint16_t)(RN_ST_UPOK | seq), (uint16_t)(RN_ST_UPBAD | seq), 100, NULL);
}

// DOWN: asks (DOWNREQ, or DOWNPOLL when nowait), then the pieces. Returns the frame's length (-1: none came, -2: its
// sum failed), its data in out, *sum the rn_sum of its data words alone (as the sender's, for the stream's check).
static void (*down_tick)(void);
static uint32_t down_data_sum;
static int down_any(uint8_t *out, uint8_t *seq, bool spoil, bool nowait) {
    rd(RN_SAY + (nowait ? RN_SAY_DOWNPOLL : RN_SAY_DOWNREQ));
    uint16_t s = poll_for(RN_ST_DOWN, RN_ST_NODOWN, 40000, down_tick);
    if (s != RN_ST_DOWN) return -1;
    static uint16_t w[RN_MTU];
    uint32_t n = 0, total = 0xffffffffu;
    for (uint8_t p = 0;; p++) {
        if (p && poll_for((uint16_t)(RN_ST_DOWN | p), 0xffff, 100, NULL) != (RN_ST_DOWN | p)) return -1;
        uint16_t c = rd(OV + RN_OV_COUNT);
        for (uint16_t i = 0; i < c && n < RN_MTU; i++) w[n++] = rd(OV + RN_OV_DATA + i);
        if (n >= 2) total = 2 + (w[1] + 1u) / 2 + 2;
        if (n >= total) break;
        rd(RN_SAY + RN_SAY_NEXT0 + (p & 1));
    }
    uint32_t len = w[1], D = (len + 1) / 2, sum = 0, dsum = 0;
    *seq = (uint8_t)w[0];
    for (uint32_t j = 0; j < 2 + D; j++) sum = rn_sum_step(sum, w[j]);
    dsum = rn_sum_step(rn_sum_step(0, 0), len);   // (the data's own, under seq 0: compared with the UP's below)
    for (uint32_t j = 2; j < 2 + D; j++) dsum = rn_sum_step(dsum, w[j]);
    down_data_sum = dsum;
    for (uint32_t i = 0; i < len; i++) out[i] = (uint8_t)(i & 1 ? w[2 + i / 2] : w[2 + i / 2] >> 8);
    uint32_t got = (uint32_t)w[2 + D] << 16 | w[3 + D];
    bool ok = sum == got && !spoil;
    rd(RN_SAY + (ok ? RN_SAY_DOWNOK : RN_SAY_DOWNBAD));
    poll_for(RN_ST_OPEN, RN_ST_OPEN, 100, NULL);
    return ok ? (int)len : -2;
}
static int down(uint8_t *out, uint8_t *seq, bool spoil) { return down_any(out, seq, spoil, false); }

static bool lock(void) {
    rd(RN_SAY + RN_SAY_LOCK);
    return rd(OV + RN_OV_STATUS) == ov_image0 && !session_open_now();
}

// ---- the main board, on the link (NET POLL)

static int mb_deferred;
static uint8_t mb_ans[LINK_TX_MAX];
static uint32_t mb_alen;

// Sends a NET POLL (with a DOWN frame if len >= 0). Returns 0 answered (mb_ans), 1 deferred (no READY yet).
static int mb_poll(uint8_t uack, uint8_t dseq, const uint8_t *d, int len) {
    uint8_t req[1 + 4 + 1 + RN_MTU + 4];
    uint32_t n = 0;
    req[n++] = RN_LINK_CMD;
    req[n++] = RN_LINK_POLL;
    req[n++] = uack;
    uint16_t dl = len > 0 ? (uint16_t)len : 0;
    req[n++] = (uint8_t)dl;
    req[n++] = (uint8_t)(dl >> 8);
    if (dl) {
        req[n++] = dseq;
        memcpy(req + n, d, dl);
        n += dl;
        uint32_t c = crc32_update(0, req + 5, 1u + dl);
        for (int i = 0; i < 4; i++) req[n++] = (uint8_t)(c >> 8 * i);
    }
    memcpy(lb.rx, req, n);
    link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - n;
    link_poll();
    if (!link_stub_ready) { mb_deferred = 1; return 1; }
    mb_deferred = 0;
    return 0;
}
// Reads the answer once READY is up. True if there was one.
static bool mb_read(void) {
    if (!link_stub_ready) return false;
    uint32_t len = lb.tx[0] | lb.tx[1] << 8;
    CHECK(lb.tx[2] == RN_LINK_CMD);
    mb_alen = len - 2;
    memcpy(mb_ans, lb.tx + 4, mb_alen);
    int st = lb.tx[3];
    link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - (2 + len);
    link_poll();
    mb_deferred = 0;
    return st == 0;
}

static uint8_t pattern[RN_MTU];
static void fill(uint8_t *p, unsigned n, unsigned seed) { for (unsigned i = 0; i < n; i++) p[i] = (uint8_t)(seed * 7 + i * 13 + (i >> 3)); }

// ---- tests: the knock watch

static unsigned knock_stream(const uint32_t *a, unsigned n) {
    pio_t p = knock_new();
    for (unsigned i = 0; i < n; i++) pio_read(&p, a[i]);
    return p.pushes;
}

static void t_knock_words(void) {
    uint32_t k1 = 0;
    for (int i = 0; i < 18; i++) k1 |= (RN_K0 >> i & 1u) << (17 - i);
    CHECK(k1 == RN_K1 && RN_K0 != RN_K1 && RN_K0 < 0x40000 && RN_K1 < 0x40000);
    CHECK(knock_stream((const uint32_t[]){RN_K0, RN_K1}, 2) == 1);
    CHECK(knock_stream((const uint32_t[]){0x1234, RN_K0, RN_K1, 0x4321}, 4) == 1);
    CHECK(knock_stream((const uint32_t[]){RN_K0, RN_K0, RN_K1}, 3) == 0);       // (the second K0 ends the first try,
                                                                                //  it doesn't start one: send it once)
    CHECK(knock_stream((const uint32_t[]){RN_K0, RN_K1, RN_K0, RN_K1}, 4) == 2);
}

static void t_knock_near_misses(void) {
    // K1 first; K0 with a read between; one bit off either way; K0 twice; K1 twice; the reverse of each
    CHECK(knock_stream((const uint32_t[]){RN_K1, RN_K0}, 2) == 0);
    CHECK(knock_stream((const uint32_t[]){RN_K0, 0x00400, RN_K1}, 3) == 0);
    for (int b = 0; b < 18; b++) {
        CHECK(knock_stream((const uint32_t[]){RN_K0 ^ (1u << b), RN_K1}, 2) == 0);
        CHECK(knock_stream((const uint32_t[]){RN_K0, RN_K1 ^ (1u << b)}, 2) == 0);
    }
    CHECK(knock_stream((const uint32_t[]){RN_K0, RN_K0}, 2) == 0);
    CHECK(knock_stream((const uint32_t[]){RN_K1, RN_K1}, 2) == 0);
    CHECK(knock_stream((const uint32_t[]){RN_K0, RN_K0 + 1}, 2) == 0);   // a fetch on from K0
}

static void t_knock_kickstart_streams(void) {
    // What the OS makes of the ROM: fetches running on from anywhere (K0's neighbourhood too), jumps, data reads in
    // tables, a loop polling K0 itself: never the pair.
    pio_t p = knock_new();
    srand(11);
    uint32_t pc = RN_K0 - 40;
    for (int i = 0; i < 400000; i++) {
        int r = rand() % 100;
        if (r < 70) pc = (pc + 1) & 0x3ffff;                       // the next fetch
        else if (r < 85) pc = (uint32_t)rand() & 0x3ffff;          // a branch, a jsr
        else { pio_read(&p, (uint32_t)rand() & 0x3ffff); continue; }   // a data read
        pio_read(&p, pc);
    }
    for (int i = 0; i < 1000; i++) { pio_read(&p, RN_K0); pio_read(&p, RN_K0 + 1); }   // code at K0, looping
    for (int i = 0; i < 1000; i++) { pio_read(&p, RN_K1 - 1); pio_read(&p, RN_K1); }   // and at K1
    for (uint32_t a = 0; a < 0x40000; a++) pio_read(&p, a);                            // a ROM checksum, all of it
    CHECK(p.pushes == 0);
}

// ---- the unlock

static void t_unlock(void) {
    setup(0);
    CHECK(open_session() && R->state == RS_OPEN && R->sessions == 1 && R->knocks == 1);
    CHECK(OV == RN_CHECKSUM_W - 100 && OVN == 100);
    CHECK(lock() && image_whole());
    // a knock, then not the unlock (a read between, the wrong order, too few then silence): never open, nothing changed
    static const uint32_t bad[][7] = {{RN_K2, RN_K3, 0x1000, RN_K4, RN_K5, RN_K6, RN_K7},
                                      {RN_K3, RN_K2, RN_K4, RN_K5, RN_K6, RN_K7, 0},
                                      {RN_K2, RN_K3, RN_K4, RN_K5, RN_K6, RN_K6, RN_K7}};
    for (int k = 0; k < 3; k++) {
        rd(RN_K0); rd(RN_K1);
        CHECK(R->state == RS_UNLOCK);
        for (int i = 0; i < 7; i++) rd(bad[k][i]);
        CHECK(R->state == RS_NONE && R->end == RN_END_UNLOCK && R->sessions == 1 && image_whole());
    }
    rd(RN_K0); rd(RN_K1);
    for (int i = 2; i < 7; i++) rd(KEYS[i]);
    wait_us(RN_UNLOCK_US + 1);
    CHECK(R->state == RS_NONE && R->end == RN_END_UNLOCK && image_whole());
}

static void t_no_window(void) {
    setup(1);   // 10 words of padding: no session
    rd(RN_K0); rd(RN_K1);
    for (int i = 2; i < 8; i++) rd(KEYS[i]);
    CHECK(R->state == RS_NONE && R->end == RN_END_NOWINDOW && image_whole());
    unsigned n;
    CHECK(romnet_overlay(E, &n) == 0 && n == 0);
}

static unsigned arr_word(void *ctx, unsigned long i) { return ((const uint16_t *)ctx)[i]; }

static void t_overlay_places(void) {
    setup(2);   // 256 KB: the mirror half
    unsigned n;
    CHECK(romnet_overlay(E, &n) == RN_OV_MIRROR && n == RN_OV_MAX);
    CHECK(open_session() && lock() && image_whole());
    // 512 KB: two words that aren't padding right before the checksum (2.0's) are passed over, three are not; the run
    // is capped at RN_OV_MAX; shorter than RN_OV_MIN is none
    static uint16_t w[0x40000];
    for (int k = 0; k < 6; k++) {
        static const unsigned gap[6] = {0, 2, 3, 0, 0, 1}, pad[6] = {42, 1138, 500, 7098, 15, 16};
        memset(w, 0x12, sizeof w);
        uint32_t end = RN_CHECKSUM_W - gap[k];
        for (unsigned i = 0; i < pad[k]; i++) w[end - 1 - i] = 0xffff;
        unsigned m;
        unsigned long at = rn_overlay(arr_word, w, 0, &m);
        if (k == 2 || k == 4) { CHECK(at == 0 && m == 0); continue; }
        unsigned want = pad[k] < RN_OV_MAX ? pad[k] : RN_OV_MAX;
        CHECK(m == want && at == end - want);
    }
}

// ---- a session

static void mb_down_now(void) {   // the main board's frame comes while the driver waits (DOWNWAIT)
    if (R->state == RS_DOWNWAIT && !mb_deferred) mb_poll(0, 7, pattern, 300);
}

static void t_session_up_and_down(void) {
    setup(0);
    fill(pattern, RN_MTU, 1);
    CHECK(open_session());
    // UP: taken, held in the link's send buffer; the main board's POLL gets it, CRC and all
    CHECK(up(3, pattern, 577 - 1, false) == (RN_ST_UPOK | 3) && R->up_held && R->ups == 1);
    CHECK(mb_poll(0, 0, NULL, 0) == 0 && mb_read());
    CHECK((mb_ans[0] & (RN_NF_OPEN | RN_NF_UP)) == (RN_NF_OPEN | RN_NF_UP) && mb_ans[1] == 3);
    uint32_t ulen = mb_ans[2] | mb_ans[3] << 8;
    CHECK(ulen == 576 && mb_alen == 4 + 576 + 4 && !memcmp(mb_ans + 4, pattern, 576));
    uint8_t s3 = 3;
    uint32_t c = crc32_update(crc32_update(0, &s3, 1), pattern, 576);
    CHECK((uint32_t)(mb_ans[580] | mb_ans[581] << 8 | mb_ans[582] << 16 | (uint32_t)mb_ans[583] << 24) == c);
    // a second UP before the main board has acked the first: BUSY; then acked, taken
    CHECK(up(4, pattern, 10, false) == RN_ST_BUSY);
    CHECK(mb_poll(4, 0, NULL, 0) == 0 && mb_read() && !(mb_ans[0] & RN_NF_UP) && !R->up_held);
    CHECK(up(4, pattern, 11, false) == (RN_ST_UPOK | 4));
    CHECK(mb_poll(4, 0, NULL, 0) == 0 && mb_read() && (mb_ans[0] & RN_NF_UP) && mb_ans[1] == 4);   // (acked by the next)
    CHECK(mb_poll(5, 0, NULL, 0) == 0 && mb_read() && !(mb_ans[0] & RN_NF_UP) && !R->up_held);
    // DOWN, the frame first: the POLL waits; the driver asks, gets it in pieces of OVN - 3 words, checks it
    fill(pattern, RN_MTU, 2);
    CHECK(mb_poll(5, 9, pattern, 500) == 1 && R->down_in);
    uint8_t got[RN_MTU], seq;
    CHECK(down(got, &seq, false) == 500 && seq == 9 && !memcmp(got, pattern, 500));
    CHECK(mb_read() && (mb_ans[0] & RN_NF_DELIVERED) && !R->down_in && R->downs == 1);
    // DOWN, the driver first: it waits, the frame comes meanwhile
    fill(pattern, RN_MTU, 3);
    down_tick = mb_down_now;
    CHECK(down(got, &seq, false) == 300 && seq == 7 && !memcmp(got, pattern, 300));
    down_tick = NULL;
    CHECK(mb_read() && (mb_ans[0] & RN_NF_DELIVERED));
    // DOWN that fails the driver's check: refused, the main board sends it again
    CHECK(mb_poll(5, 10, pattern, 40) == 1);
    CHECK(down(got, &seq, true) == -2);
    CHECK(mb_read() && (mb_ans[0] & RN_NF_REFUSED) && R->downbad == 1);
    // none comes: NODOWN after RN_DOWN_WAIT_US
    CHECK(down(got, &seq, false) == -1);
    CHECK(lock() && image_whole());
    // a DOWN frame with no session: refused at once
    CHECK(mb_poll(5, 11, pattern, 40) == 0 && mb_read() && (mb_ans[0] & RN_NF_REFUSED) && !(mb_ans[0] & RN_NF_OPEN));
}

static void t_session_up_errors(void) {
    setup(0);
    fill(pattern, RN_MTU, 4);
    CHECK(open_session());
    CHECK(up(1, pattern, 100, true) == (RN_ST_UPBAD | 1) && !R->up_held && R->upbad == 1);   // its CRC
    lose_word_at = 20;
    CHECK(up(1, pattern, 100, false) == (RN_ST_UPBAD | 1) && !R->up_held);                   // a word lost
    lose_word_at = -1;
    CHECK(up(1, pattern, 100, false) == (RN_ST_UPOK | 1) && R->up_held);                     // again: taken
    // while it waits for the main board, the link's other commands are BUSY, their answers only the head
    uint8_t keep[16];
    memcpy(keep, lb.tx + 8, 16);
    memcpy(lb.rx, (const uint8_t[]){0x01}, 1);   // HELLO
    link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - 1;
    link_poll();
    CHECK(link_stub_ready && lb.tx[3] == 7 && !memcmp(keep, lb.tx + 8, 16));
    link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - 4;
    link_poll();
    CHECK(mb_poll(1, 0, NULL, 0) == 0 && mb_read() && (mb_ans[0] & RN_NF_UP) && mb_ans[1] == 1 && !memcmp(mb_ans + 4, pattern, 100));
    CHECK(mb_poll(2, 0, NULL, 0) == 0 && mb_read() && !R->up_held);
    CHECK(lock() && image_whole() && R->updrop == 0);
}

static void t_session_ends(void) {
    // A stray read (an interrupt's code, outside the session's words), a reset's vector fetch, silence, a session
    // that runs on: the overlay goes back at once, a DOWN waiting is answered (not delivered)
    for (int how = 0; how < 4; how++) {
        setup(0);
        fill(pattern, RN_MTU, 5);
        CHECK(open_session());
        CHECK(table[OV] == RN_ST_OPEN_KT);   // (the overlay is the adapter's now; OPEN, and the knock may wait with interrupts on)
        CHECK(mb_poll(0, 1, pattern, 100) == 1);
        if (how == 0) rd(0x2a000);                       // an interrupt's code
        if (how == 1) rd(0);                             // a reset: the vector fetch
        if (how == 2) wait_us(RN_IDLE_US + 1);           // the driver gone
        if (how == 3) for (int i = 0; i < 50; i++) { wait_us(RN_IDLE_US / 2); status(); }   // on past a second
        CHECK(R->state == RS_NONE && image_whole());
        CHECK(R->end == (how == 0 || how == 1 ? RN_END_STRAY : how == 2 ? RN_END_IDLE : RN_END_MAX));
        CHECK(mb_read() && (mb_ans[0] & RN_NF_REFUSED));
    }
}

static void t_result_logged(void) {
    setup(0);
    CHECK(open_session());
    rd(RN_SAY + RN_SAY_RESULT);
    rd(RN_WIN + 100); rd(RN_WIN + 99); rd(RN_WIN + 1);
    CHECK(R->state == RS_OPEN && R->res[0] == 100 && R->res[1] == 99 && R->res[2] == 1);
    CHECK(lock() && image_whole());
}

static void t_link_stats(void) {
    setup(0);
    CHECK(open_session() && lock());
    memcpy(lb.rx, (const uint8_t[]){RN_LINK_CMD, RN_LINK_STATS}, 2);
    link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - 2;
    link_poll();
    CHECK(link_stub_ready && lb.tx[3] == 0 && lb.tx[4] == 1 && lb.tx[8] == 1);   // knocks 1, sessions 1
    link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - 34;
    link_poll();
}

// ---- end to end: the driver, the adapter, and the main board's real echo (mainboard/src/net_echo.c)

static net_echo_t echo;
static bool pump_wait;   // a POLL out, its answer deferred
static uint8_t preq[NET_ECHO_REQ_MAX];
static void pump_read(void) {
    uint32_t len = lb.tx[0] | lb.tx[1] << 8;
    link_status_t st = (link_status_t)lb.tx[3];
    static uint8_t a[LINK_TX_MAX];
    memcpy(a, lb.tx + 4, len - 2);
    link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - (2 + len);
    link_poll();
    pump_wait = false;
    net_echo_answer(&echo, st, a, len - 2);
}
static void pump_step(void) {
    if (pump_wait) { if (link_stub_ready) pump_read(); return; }
    size_t n = net_echo_request(&echo, preq);
    memcpy(lb.rx, preq, n);
    link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - (uint32_t)n;
    link_poll();
    pump_wait = true;
    if (link_stub_ready) pump_read();
}

// romnettest's loop: each frame in a session of its own, UP then its echo DOWN. Returns frames echoed right.
static uint8_t t_useq, t_last_dseq = 0xff;
static int frames(int count, unsigned seed) {
    int ok = 0;
    for (int k = 0; k < count; k++) {
        uint16_t len = (uint16_t)(1 + (k * 97 + seed) % RN_MTU);
        fill(pattern, len, (unsigned)k + seed);
        if (!open_session()) continue;
        int u = RN_ST_BUSY;
        for (int t = 0; t < 40 && (u == RN_ST_BUSY || u == (RN_ST_UPBAD | t_useq)); t++) u = up(t_useq, pattern, len, false);
        if (u == (RN_ST_UPOK | t_useq)) {
            t_useq++;
            uint8_t got[RN_MTU], dseq = 0;
            int d = -1;
            for (int t = 0; t < 4 && d < 0; t++) {
                d = down(got, &dseq, false);
                if (d >= 0 && dseq == t_last_dseq) d = -1;
            }
            if (d == len && !memcmp(got, pattern, len)) { ok++; t_last_dseq = dseq; }
        }
        CHECK(lock());
        for (int i = 0; i < 20 && pump; i++) { pump(); wait_us(5); }   // (time between frames)
    }
    return ok;
}

// The main board in the model: a POLL takes 2 us a byte each way on the link (4 MHz) plus 60 us of turnaround, and
// its loop 120 us between POLLs (rom_console_idle, then a 100 us wait for a character).
static uint64_t pump_free_at, pump_arrive_at, pump_done_at;
static int pump_phase;   // 0 idle, 1 request on the wire, 2 waiting (deferred), 3 answer on the wire
static size_t pump_n;
static uint8_t pump_a[LINK_TX_MAX];
static uint32_t pump_alen;
static link_status_t pump_st;
static uint32_t pump_gap_us = 120;
static uint32_t pump_call_us;   // a link call's fixed cost on the main board beyond the bytes (calibration)   // the main board's loop between POLLs (its console loop, the log drain)
static void pump_timed(void) {
    if (pump_phase == 0) {
        if (now_us < pump_free_at) return;
        pump_n = net_echo_request(&echo, preq);
        pump_arrive_at = now_us + 2 * pump_n;
        pump_phase = 1;
    }
    if (pump_phase == 1) {
        if (now_us < pump_arrive_at) return;
        if (romnet_streaming(R)) return;   // (the adapter serves the link only between an UP frame's words: romnet.c)
        memcpy(lb.rx, preq, pump_n);
        link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - (uint32_t)pump_n;
        link_poll();
        pump_phase = 2;
    }
    if (pump_phase == 2) {
        if (!link_stub_ready) return;
        uint32_t len = lb.tx[0] | lb.tx[1] << 8;
        pump_st = (link_status_t)lb.tx[3];
        pump_alen = len - 2;
        memcpy(pump_a, lb.tx + 4, pump_alen);
        link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - (2 + len);
        link_poll();
        pump_done_at = now_us + 2 * (2 + len) + 60 + pump_call_us;
        pump_phase = 3;
    }
    if (pump_phase == 3) {
        if (now_us < pump_done_at) return;
        static int deferred_answers;
        bool lose = lose_answer_every && echo.sent && ++deferred_answers % lose_answer_every == 0;
        net_echo_answer(&echo, lose ? LINK_E_TIMEOUT : pump_st, pump_a, pump_alen);
        pump_free_at = now_us + pump_gap_us;
        pump_phase = 0;
    }
}

// romnettest's stream (romnettest.c's, in C): sessions of up to 500 ms (re-knocked), UP frames of RN_MTU bytes, up to
// `win` in flight, DOWN frames taken whenever one is in (DOWNPOLL). Each echo is matched by the frame number in its
// first word and checked by its data's sum: a duplicate (an echo sent again, its "delivered" answer lost) is ignored,
// one whose session ended before it came is sent again in the next. Before its LOCK the driver waits (UPWAIT) for
// its last UP to be taken. Returns the frames echoed right; *bytes, *wrong, *again.
static int pause_pump_after;   // (a test: the main board stops this many us into each session)
static uint32_t st_wrong, st_again;
static int stream(int nframes, int win, uint32_t *bytes) {
    static uint8_t done[4096];
    static struct { int k; uint32_t sum; } fl[16];
    static int resend[16];
    int nfl = 0, nres = 0, next = 0, got = 0;
    uint8_t seq = 0, dseq;
    *bytes = 0;
    st_wrong = st_again = 0;
    memset(done, 0, sizeof done);
    void (*saved)(void) = pump;
    for (int sessions = 0; got < nframes && sessions < 200; sessions++) {
        pump = saved;
        if (!open_session()) continue;
        uint64_t t0 = now_us;
        for (;;) {
            if (pause_pump_after && now_us - t0 > (uint64_t)pause_pump_after) pump = NULL;
            bool sending = now_us - t0 < 500000 && (nres || next < nframes);
            if (!sending && nfl == 0) break;
            bool did = false;
            if (sending && nfl < win && (nres || next < nframes)) {
                int k = nres ? resend[0] : next;
                fill(pattern, RN_MTU, 7);
                pattern[0] = (uint8_t)(k >> 8); pattern[1] = (uint8_t)k;
                if (up(seq, pattern, RN_MTU, false) == (RN_ST_UPOK | seq)) {
                    fl[nfl].k = k; fl[nfl].sum = up_data_sum; nfl++;
                    if (nres) memmove(resend, resend + 1, sizeof resend[0] * (size_t)--nres); else next++;
                    seq++;
                    did = true;
                }
            }
            uint8_t g[RN_MTU];
            int d = down_any(g, &dseq, false, true);
            if (d >= 0) {
                int k = g[0] << 8 | g[1], i = 0;
                while (i < nfl && fl[i].k != k) i++;
                if (i < nfl) {
                    if (d == RN_MTU && down_data_sum == fl[i].sum) { got++; done[k] = 1; *bytes += RN_MTU; } else st_wrong++;
                    fl[i] = fl[--nfl];
                } else st_again++;   // (a duplicate, or one whose frame went again: the frame number says)
                did = true;
            }
            if (!did) { if (pump) pump(); wait_us(5); }
            if (now_us - t0 > 700000) break;
        }
        for (int i = 0; i < 19; i++) {   // the last UP taken before the LOCK (said again: its answer isn't updated)
            rd(RN_SAY + RN_SAY_UPWAIT);
            if (poll_for(RN_ST_UPCLEAR, RN_ST_UPCLEAR, 100, NULL) == RN_ST_UPCLEAR) break;
        }
        CHECK(lock());
        for (int i = 0; i < nfl; i++) if (!done[fl[i].k] && nres < 16) resend[nres++] = fl[i].k;   // again, next session
        nfl = 0;
    }
    pump = saved;
    return got;
}

static void t_stream_rate(void) {
    // The bench model: 200 frames of 576 bytes each way, UP and DOWN interleaved in sessions of many frames, the main
    // board's real net_echo.c on a timed link; the KS 3.1 A1200's 42-word overlay (39-word pieces) and the A500+ bench
    // ROM's 226 words both.
    for (int ov = 0; ov < 2; ov++) {
        setup(0);
        if (ov == 0) {   // 42 words of padding, as 3.1 A1200: shorten the run
            for (uint32_t i = RN_CHECKSUM_W - 100; i < RN_CHECKSUM_W - 42; i++) img512[2 * i] = 0x12;
            host_reset_flash();
            CHECK(host_add_image(img512, 2 * K256) != HOST_ADD_FAIL);
            CHECK(romswitch_init(&sw) && romswitch_load(&sw, 0));
            link_init(&lb, &sw);
            R = link_net();
            E = &sw.entries[0];
        }
        net_echo_reset(&echo, 0);
        pump_phase = 0;
        pump_free_at = 0;
        pump = pump_timed;
        model = true;
        uint64_t t0 = now_us;
        uint32_t bytes;
        int ok = stream(200, 4, &bytes);
        uint64_t us = now_us - t0;
        model = false;
        pump = NULL;
        CHECK(ok == 200 && st_wrong == 0 && image_whole());
        unsigned kbs = (unsigned)((uint64_t)bytes * 1000000u / 1024u / us);
        printf("    model: overlay %u words: 200 x 576 bytes each way in %llu ms: %u KB/s each way (%lu sessions, %lu up, %lu down)\n",
               OVN, (unsigned long long)(us / 1000), kbs, (unsigned long)R->sessions, (unsigned long)R->ups,
               (unsigned long)R->downs);
        printf("    model: reads: %lu up words, %lu down words, %lu others (polls); %lu busy, %lu nodown\n",
               (unsigned long)model_reads[0], (unsigned long)model_reads[1], (unsigned long)model_reads[2],
               (unsigned long)R->s_busy, (unsigned long)R->s_nodown);
        memset(model_reads, 0, sizeof model_reads);
        CHECK(kbs >= 100);
    }
}

static void stream_setup(void) {
    setup(0);
    net_echo_reset(&echo, 0);
    pump_phase = 0;
    pump_free_at = 0;
    pump = pump_timed;
    model = true;
}

static void t_stream_lock_with_up_held(void) {
    // The main board stops polling 400 ms into each session (as if busy): the last UP isn't taken, UPWAIT runs out,
    // the LOCK drops it and its echo never comes: the frame goes again in the next session, matched by its number
    stream_setup();
    pause_pump_after = 400000;
    uint32_t bytes;
    int ok = stream(150, 4, &bytes);
    pause_pump_after = 0;
    model = false;
    pump = NULL;
    CHECK(ok == 150 && st_wrong == 0 && R->ups > 150 && image_whole());   // (UPs let go at the LOCK, sent again)
    printf("    lock with an UP held: %lu sent again (%lu never out: dropped), %lu duplicates ignored\n",
           (unsigned long)(R->ups - 150), (unsigned long)R->updrop, (unsigned long)st_again);
}

static void t_stream_duplicate_echoes(void) {
    stream_setup();
    lose_answer_every = 7;
    uint32_t bytes;
    int ok = stream(150, 4, &bytes);
    lose_answer_every = 0;
    model = false;
    pump = NULL;
    CHECK(ok == 150 && st_wrong == 0 && st_again > 0 && image_whole());
    printf("    echoes sent again (an answer lost): %lu duplicates ignored, none counted wrong\n", (unsigned long)st_again);
}

static void t_hsync_time(void) {
    // romnettest's clocks: the CIAs' 24-bit time-of-day counts, across their wrap
    int ok;
    CHECK(rn_hsync_ms(0, 15625) == 1000);
    CHECK(rn_hsync_ms(0xFFFF00, 0x000100) == 32);              // 512 HSYNC ticks across the wrap
    CHECK(rn_tod_ms(0xFFFFF0, 0x000010, 20000, &ok) == 640 && ok);  // 32 VSYNC ticks (CIA-A) across it
    CHECK(rn_tod_ms(1000, 1000 + 150, 20000, &ok) == 3000 && ok);  // a 3 s run on CIA-A
    // The bench's 1073732 ms (e2cd31f9): CIA-B 140 ticks BEHIND its start reading (the OS sets it back while it runs).
    // The old arithmetic made that 2^24 ticks less 140; now it is no time at all.
    uint32_t t0 = 300, t1 = 160, d = (t1 - t0) & 0xFFFFFFu;
    CHECK((uint64_t)d * 64 / 1000 == 1073732);
    CHECK(rn_tod_ms(t0, t1, 64, &ok) == 0 && !ok);
    CHECK(rn_tod_ms(t0, t1, 20000, &ok) == 0 && !ok);
    CHECK(rn_tod_ms(0, 0x7FFFFF, 20000, &ok) == 167772140ul && ok);   // the longest: no 32-bit overflow
}

// ---- phase 4: rn_client.c (the driver's session code) through the adapter, the pump in router mode and net_nat.c,
// with the Internet modelled: every echo request answered, every DNS query answered with 1.2.3.4

static nat_t rnat;
static uint8_t rring[16][RN_MTU];
static uint16_t rlen[16];
static uint64_t rready[16];
static int rhead, rn_;
static uint32_t r_delay_us;   // (how long the router takes to have an answer: lwIP and the main board's loop)
static uint32_t r_drops;   // (romnet_router.c's ring full: the datagram dropped, s_ring_drops)
static void rput(const uint8_t *d, size_t n) {
    if (rn_ == 16) { r_drops++; return; }
    int t = (rhead + rn_) % 16;
    memcpy(rring[t], d, n);
    rlen[t] = (uint16_t)n;
    rready[t] = now_us + r_delay_us;
    rn_++;
}
static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static void wbe16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }

// The Internet: an echo reply for an echo request, a DNS answer (one A record, 1.2.3.4) for a query; every checksum
// computed afresh. In place.
static bool internet(uint8_t *p, size_t *len) {
    size_t hl = (size_t)(p[0] & 15) * 4, tl = be16(p + 2) - hl;
    uint8_t s[4];
    memcpy(s, p + 12, 4); memcpy(p + 12, p + 16, 4); memcpy(p + 16, s, 4);
    wbe16(p + 10, 0); wbe16(p + 10, nat_cksum(p, hl, 0));
    uint8_t *t = p + hl;
    if (p[9] == 1) { t[0] = 0; wbe16(t + 2, 0); wbe16(t + 2, nat_cksum(t, tl, 0)); return true; }
    if (p[9] == 17 && be16(t + 2) == 53) {
        uint16_t sp = be16(t), dp = be16(t + 2);
        wbe16(t, dp); wbe16(t + 2, sp);
        static const uint8_t ans[16] = {0xc0, 0x0c, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 1, 2, 3, 4};
        memcpy(t + tl, ans, 16);
        tl += 16;
        t[8 + 2] = 0x81; t[8 + 3] = 0x80; wbe16(t + 8 + 6, 1);   // a response, one answer
        wbe16(t + 4, (uint16_t)tl);
        wbe16(p + 2, (uint16_t)(hl + tl));
        wbe16(p + 10, 0); wbe16(p + 10, nat_cksum(p, hl, 0));
        uint32_t src = (uint32_t)be16(p + 12) << 16 | be16(p + 14), dst = (uint32_t)be16(p + 16) << 16 | be16(p + 18);
        uint32_t ps = (src >> 16) + (src & 0xffff) + (dst >> 16) + (dst & 0xffff) + 17 + (uint32_t)tl;
        wbe16(t + 6, 0); wbe16(t + 6, nat_cksum(t, tl, ps));
        *len = hl + tl;
        return true;
    }
    return false;
}
static bool r_up(void *ctx, const uint8_t *d, size_t n) {
    (void)ctx;
    static uint8_t b[RN_MTU + 32];
    memcpy(b, d, n);
    int r = nat_out(&rnat, b, n, (uint32_t)(now_us / 1000));
    if (r == NAT_REPLY) rput(b, n);
    if (r == NAT_SEND && internet(b, &n) && nat_in(&rnat, b, n, (uint32_t)(now_us / 1000)) == NAT_SEND) rput(b, n);
    return true;
}
static size_t r_down(void *ctx, uint8_t *d) {
    (void)ctx;
    if (!rn_ || rready[rhead] > now_us) return 0;
    size_t n = rlen[rhead];
    memcpy(d, rring[rhead], n);
    rhead = (rhead + 1) % 16;
    rn_--;
    return n;
}

static uint16_t c_rd(rn_client_t *c, uint32_t idx) { (void)c; return rd(idx); }
// The beam's line as the Amiga's is: 0-311, back to 0 each PAL frame (bench 2026-11-30: the driver's clock jumped at
// the frame's end on the A500+; a counter that never turned over hid it).
static unsigned c_line(rn_client_t *c) { (void)c; if (pump) pump(); now_us += 3; return (unsigned)((now_us / 64) % 312); }

static size_t icmp_echo(uint8_t *p, uint32_t dst, uint16_t id, uint16_t seq) {
    memset(p, 0, 40);
    p[0] = 0x45; wbe16(p + 2, 40); p[8] = 64; p[9] = 1;
    wbe16(p + 12, (uint16_t)(RN_NAT_AMIGA >> 16)); wbe16(p + 14, (uint16_t)RN_NAT_AMIGA);
    wbe16(p + 16, (uint16_t)(dst >> 16)); wbe16(p + 18, (uint16_t)dst);
    wbe16(p + 10, nat_cksum(p, 20, 0));
    p[20] = 8; wbe16(p + 24, id); wbe16(p + 26, seq); memcpy(p + 28, "romnet ping!", 12);
    wbe16(p + 22, nat_cksum(p + 20, 20, 0));
    return 40;
}

static void t_client_through_router(void) {
    setup(0);
    nat_init(&rnat);
    rnat.wan_ip = 0xC0A8012Au;
    rnat.dns_ip = 0xC0A80101u;
    rhead = rn_ = 0;
    net_echo_reset(&echo, 0);
    echo.up_fn = r_up;
    echo.down_fn = r_down;
    pump = pump_step;
    static rn_client_t c;
    memset(&c, 0, sizeof c);
    c.rd = c_rd;
    c.line = c_line;
    CHECK(rnc_init(&c, false) && c.ov == RN_CHECKSUM_W - 100);
    CHECK(rnc_open(&c));
    // ping the gateway (answered by the router itself) and a site on the Internet, then a DNS query to the gateway
    uint8_t p[RN_MTU], in[RN_MTU];
    unsigned len;
    static const uint32_t dst[2] = {RN_NAT_GW, 0x08080808u};
    for (int k = 0; k < 2; k++) {
        size_t n = icmp_echo(p, dst[k], 0x4242, (uint16_t)k);
        int u = RNC_BUSY;
        for (int t = 0; t < 50 && u == RNC_BUSY; t++) u = rnc_up(&c, p, (unsigned)n);
        CHECK(u == RNC_OK);
        int d = RNC_NONE;
        for (int t = 0; t < 4 && d != RNC_OK; t++) d = rnc_down(&c, in, &len, false);
        CHECK(d == RNC_OK && len == 40 && in[20] == 0 && be16(in + 24) == 0x4242 && be16(in + 26) == k);
        CHECK(be16(in + 12) == (uint16_t)(dst[k] >> 16) && be16(in + 16) == 0x0A2A && nat_cksum(in + 20, 20, 0) == 0 && nat_cksum(in, 20, 0) == 0);
    }
    uint8_t q[29] = {0x04, 0x01, 0, 53, 0, 29, 0, 0, 0x77, 0x77, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 3, 'w', 'w', 'w', 0, 0, 1, 0, 1};
    memset(p, 0, 20);
    p[0] = 0x45; wbe16(p + 2, 49); p[8] = 64; p[9] = 17;
    wbe16(p + 12, 0x0A2A); wbe16(p + 14, 2); wbe16(p + 16, 0x0A2A); wbe16(p + 18, 1);
    wbe16(p + 10, nat_cksum(p, 20, 0));
    memcpy(p + 20, q, 29);
    int u = RNC_BUSY;
    for (int t = 0; t < 50 && u == RNC_BUSY; t++) u = rnc_up(&c, p, 49);
    CHECK(u == RNC_OK);
    int d = RNC_NONE;
    for (int t = 0; t < 4 && d != RNC_OK; t++) d = rnc_down(&c, in, &len, false);
    CHECK(d == RNC_OK && len == 49 + 16 && be16(in + 12) == 0x0A2A && be16(in + 14) == 1 && be16(in + 20) == 53 &&
          be16(in + 22) == 0x0401 && !memcmp(in + len - 4, "\x01\x02\x03\x04", 4));
    rnc_close(&c);
    CHECK(image_whole() && R->state == RS_NONE && rnat.replies == 1 && rnat.out == 2 && rnat.in == 2);
    pump = NULL;
    // A Kickstart with no overlay: rnc_init says so
    setup(1);
    memset(&c, 0, sizeof c);
    c.rd = c_rd;
    c.line = c_line;
    CHECK(!rnc_init(&c, false));
}

// romnettest's ping (phase 4 bench, 2026-11-30): a session a ping, the echo request UP, its reply waited for up to 900 ms.
// rom_in_wait: as romnettest was, its wait computing ms with a 32-bit division inside the session, a libnix helper that
// jumps into utility.library: a read of ROM code (a stray), at once after the UP. The 68000 takes most of a ms from
// its session open to its UP sent (the bench's sessions lasted 1 ms): time for the main board to POLL meanwhile, learn
// the session is open and bring the DOWN waiting for it. Returns 1 answered, 0 not, -1 no session; *us its time.
#define UTILITY_ROM 0x2a000u   // (a word of Kickstart's code: utility.library's UDivMod32, say)
static uint32_t open_to_up_us = 600;
static int ping_once(rn_client_t *c, uint16_t k, bool rom_in_wait, uint32_t *us) {
    uint8_t p[RN_MTU], in[RN_MTU];
    unsigned len;
    size_t n = icmp_echo(p, RN_NAT_GW, 0x524E, k);
    if (!rnc_open(c)) return -1;
    uint64_t t0 = now_us;
    while (now_us - t0 < open_to_up_us) c_line(c);
    int got = 0, u = RNC_BUSY;
    for (int t = 0; t < 50 && (u == RNC_BUSY || u == RNC_BAD); t++) u = rnc_up(c, p, (unsigned)n);
    while (u == RNC_OK && !got && now_us - t0 < 900000) {
        if (rom_in_wait) rd(UTILITY_ROM);
        int d = rnc_down(c, in, &len, false);
        if (d == RNC_OK && len == 40 && in[20] == 0 && be16(in + 24) == 0x524E && be16(in + 26) == k) got = 1;
        if (d == RNC_LOST) break;
    }
    *us = (uint32_t)(now_us - t0);
    rnc_close(c);
    return got;
}

static void ping_setup(rn_client_t *c) {
    setup(0);
    nat_init(&rnat);
    rnat.wan_ip = 0xC0A8012Au;
    rnat.dns_ip = 0xC0A80101u;
    rhead = rn_ = 0;
    net_echo_reset(&echo, 0);
    echo.up_fn = r_up;
    echo.down_fn = r_down;
    pump_phase = 0;
    pump_free_at = 0;
    pump = pump_timed;   // (the main board's loop and the link's 4 MHz, in time)
    memset(c, 0, sizeof *c);
    c->rd = c_rd;
    c->line = c_line;
    CHECK(rnc_init(c, false));
}

static void t_ping_gateway_bench(void) {
    static rn_client_t c;
    // As benched: the gateway's reply ready 1-3 ms after the UP, every session closed by the stray read in the wait.
    // No reply, then; each refused (its session gone) and offered again in the next, whose POLL holds it deferred so
    // the UP can't be acked; the close answers that POLL, the UP in it: routed, so not dropped (the bench logged
    // "up 1 DROP, down 0 bad 1"). Where the main board's POLLs fall varies with the 68000's pace: across it, an UP
    // counts dropped exactly when the main board never had it.
    uint32_t strays, us, routed = 0, dropped = 0, refused = 0;
    for (open_to_up_us = 300; open_to_up_us <= 900; open_to_up_us += 100) {
        ping_setup(&c);
        strays = R->strays;
        int answered = 0;
        for (uint16_t k = 0; k < 6; k++) {
            r_delay_us = 1000 + k * 400u;
            answered += ping_once(&c, k, true, &us) == 1;
            for (int i = 0; i < 200; i++) { pump(); wait_us(50); }   // (the second between pings, in part)
        }
        CHECK(answered == 0 && R->strays - strays == 6 && image_whole());
        CHECK(R->updrop + echo.ups == 6 && rnat.replies == echo.ups);   // dropped: exactly the UPs the main board never had
        routed += echo.ups;
        dropped += R->updrop;
        refused += echo.refused;
    }
    CHECK(routed > 0 && refused > 0);   // (the bench's case among them)
    open_to_up_us = 600;
    printf("    with the stray (romnettest before the fix): 0 of 42 answered, %lu UPs routed, %lu dropped, %lu replies refused\n",
           (unsigned long)routed, (unsigned long)dropped, (unsigned long)refused);
    // Fixed (the wait compares ticks; no ROM code in the session): each reply 1-3 ms after its UP, all answered
    ping_setup(&c);
    strays = R->strays;
    int answered = 0;
    uint32_t worst = 0;
    for (uint16_t k = 0; k < 8; k++) {
        r_delay_us = 1000 + k * 285u;
        int g = ping_once(&c, k, false, &us);
        answered += g == 1;
        if (g == 1) CHECK(us >= r_delay_us && us < r_delay_us + 3000);
        if (us > worst) worst = us;
        for (int i = 0; i < 200; i++) { pump(); wait_us(50); }
    }
    CHECK(answered == 8 && R->strays == strays && R->updrop == 0 && R->downbad == 0 && image_whole());
    CHECK(rnat.replies == 8 && echo.ups == 8 && echo.refused == 0);
    printf("    fixed: 8 of 8 answered, the slowest session %lu us (its reply ready at 3 ms)\n", (unsigned long)worst);
    pump = NULL;
    r_delay_us = 0;
}

// romnet.device on Roadshow (phase 4 bench, 2026-11-30): its task runs a turn (rnc_turn, the driver's own session) on
// every write and on its VBL cadence (every frame, 20 ms, for 10 turns after one that moved anything, else every
// fifth); the
// stack keeps reads posted, so every frame down is delivered. `ping` sends an echo request a second and waits up to
// a second for its reply. Returns the replies; rtt[] each one's time (ms; 0 lost).
static int dev_pings(rn_client_t *c, int count, uint32_t delay_us, uint32_t step_us, uint32_t *rtt) {
    static uint8_t tx[1][RN_MTU], rx[8][RN_MTU];
    uint16_t txlen[1], rxlen[8];
    bool sent[1];
    uint64_t start = now_us, next_vbl = now_us + 20000, sent_at = 0;
    int vbl = 0, busy = 0, k = -1, got = 0, ntx = 0;
    uint64_t follow = 0;
    for (int i = 0; i < count; i++) rtt[i] = 0;
    while (now_us - start < (uint64_t)count * 1000000u) {
        int want = 0;
        if (k + 1 < count && now_us - start >= (uint64_t)(k + 1) * 1000000u) {   // ping: the next request, a write
            k++;
            r_delay_us = delay_us + (uint32_t)k * step_us;
            txlen[0] = (uint16_t)icmp_echo(tx[0], RN_NAT_GW, 0x524E, (uint16_t)k);
            ntx = 1;
            sent_at = now_us;
            want = 1;
        }
        if (now_us >= next_vbl) { next_vbl += 20000; if (++vbl >= (busy ? 1 : 5)) { vbl = 0; want = 1; } }
        if (follow && now_us >= follow) { follow = 0; want = 1; }   // (MORE_US after a turn that sent: as the device)
        if (!want) { pump(); wait_us(20); continue; }
        int wrote = ntx;
        follow = 0;
        int nt;
        int n = rnc_turn(c, tx, txlen, ntx, sent, rx, rxlen, 8, 70, &nt);
        if (ntx && n >= 0 && sent[0]) ntx = 0;
        for (int i = 0; i < n; i++)
            if (rxlen[i] == 40 && rx[i][20] == 0 && be16(rx[i] + 24) == 0x524E && be16(rx[i] + 26) == k && !rtt[k]) {
                rtt[k] = (uint32_t)((now_us - sent_at + 999) / 1000);
                got++;
            }
        if (wrote || n > 0) busy = 10; else if (busy) busy--;   // (as the device: BUSY_TURNS)
        if (wrote || c->more_down) follow = now_us + 1000 + RN_KNOCK_WAIT_US;   // (the follow-on, after its knock wait)
    }
    return got;
}

static void t_device_ping_bench(void) {
    static rn_client_t c;
    uint32_t rtt[10];
    // The gateway: the main board answers it itself, at once (NAT_REPLY). The reply in the ping's own session: a few
    // ms, none refused, no session logged (bench b7262f5d: refused at the LOCK each time, then the next VBL's turn)
    ping_setup(&c);
    int got = dev_pings(&c, 10, 0, 0, rtt);
    printf("    romnet.device, ping -c 10 the gateway: %d replies:", got);
    for (int i = 0; i < 10; i++) printf(" %lu", (unsigned long)rtt[i]);
    printf(" ms\n");
    CHECK(got == 10 && R->downbad == 0 && R->updrop == 0);
    for (int i = 0; i < 10; i++) CHECK(rtt[i] <= 8);   // (its own session, or the follow-on 1 ms + the knock wait after)
    // The Internet: each reply 20-60 ms later: on a later turn (the VBL's: every frame after a write), none refused
    ping_setup(&c);
    got = dev_pings(&c, 10, 20000, 4000, rtt);
    printf("    romnet.device, ping -c 10 a host 20-56 ms away: %d replies:", got);
    for (int i = 0; i < 10; i++) printf(" %lu", (unsigned long)rtt[i]);
    printf(" ms\n");
    CHECK(got == 10 && R->downbad == 0 && R->updrop == 0);
    for (int i = 0; i < 10; i++) CHECK(rtt[i] >= 20 + 4 * (uint32_t)i && rtt[i] <= 20 + 4 * (uint32_t)i + 25);
    pump = NULL;
    r_delay_us = 0;
}

// The bench 2026-11-30 (Transfer at 13-14 KB/s): a bulk transfer down to a stack that posts only a few reads (Roadshow
// keeps two or three CMD_READs out). romnet.device took up to 8 datagrams a session and dropped those with no read,
// after the main board had been told they arrived: each a loss TCP waits out. keep: the driver as fixed (those
// without a read wait in its buffer, and a session takes only what fits). Returns the datagrams lost; *ms the time
// for all to reach the stack.
static int bulk_down(rn_client_t *c, int n, int reads_per_turn, bool keep, uint32_t *ms) {
    static uint8_t rx[8][RN_MTU], tx[1][RN_MTU], d[RN_MTU];
    uint16_t rxlen[8], txlen[1] = {0};
    bool sent[1];
    int waiting = 0, got = 0, lost = 0, reads = 0, queued = 0;
    uint64_t t0 = now_us;
    while (got + lost < n && now_us - t0 < 10000000) {
        for (; queued < n && rn_ < 16; queued++) {   // (the main board's router: as lwIP hands it datagrams)
            memset(d, 0, 40); d[0] = 0x45; wbe16(d + 2, RN_MTU); d[9] = 17; d[30] = (uint8_t)queued; rput(d, RN_MTU);
        }
        reads += reads_per_turn;   // the stack's reads, posted again between turns (at most a few out at once)
        if (reads > 3) reads = 3;
        int take = keep ? 8 - waiting : 8;
        int nt;
        int k = take > 0 ? rnc_turn(c, tx, txlen, 0, sent, rx, rxlen, take, 0, &nt) : 0;
        if (k < 0) k = 0;
        if (keep) waiting += k;
        else { int to = k < reads ? k : reads; got += to; reads -= to; lost += k - to; }
        if (keep) { int to = waiting < reads ? waiting : reads; got += to; reads -= to; waiting -= to; }
        for (int i = 0; i < 400; i++) { pump(); wait_us(50); }   // the next VBL (20 ms)
    }
    *ms = (uint32_t)((now_us - t0) / 1000);
    return lost;
}

static void t_device_bulk_down_with_few_reads(void) {
    static rn_client_t c;
    uint32_t ms_old, ms_new;
    ping_setup(&c);
    int lost_old = bulk_down(&c, 64, 2, false, &ms_old);
    ping_setup(&c);
    int lost_new = bulk_down(&c, 64, 2, true, &ms_new);
    printf("    64 x 576 down, 2 reads a turn: dropping (before) lost %d of 64; keeping: lost %d, all in %lu ms (%lu KB/s at the VBL)\n",
           lost_old, lost_new, (unsigned long)ms_new, (unsigned long)(64u * 576u / (ms_new ? ms_new : 1)));
    CHECK(lost_old > 0);    // the bench's losses, on the model
    CHECK(lost_new == 0);   // none now: each one waits for a read
    pump = NULL;
}

// Bench 2026-11-30 (473c14ac): a copy at 14 KB/s, its sessions 62-91 ms under Disable() (8 DOWNs waited for one by
// one), ~3 a second. The device's loop on the model with the 68000's costs per read (model): a turn on the timer
// (MORE_US, 4 ms) while one left work, else at the next VBL; the stack posts reads as fast as they are used. budget:
// SESSION_TICKS (0: none, as before). Returns KB/s; *max_us the longest session (all of it under Disable()).
static uint32_t trickle_us;   // the main board's data comes one datagram this often (0: all at once), as TCP paces it
static uint64_t dev_ses_us, dev_bytes;   // dev_bulk's sessions in all, and the bytes they moved (CPU per KB)
static uint32_t dev_bulk(rn_client_t *c, bool down, int n, unsigned budget, uint32_t *max_us) {
    static uint8_t rx[8][RN_MTU], tx[8][RN_MTU], d[RN_MTU];
    uint16_t rxlen[8], txlen[8];
    bool sent[8];
    for (int i = 0; i < 8; i++) {   // UP: UDP to 8.8.8.8 (routed out; the model's Internet drops it)
        memset(tx[i], 0, 28); tx[i][0] = 0x45; wbe16(tx[i] + 2, RN_MTU); tx[i][8] = 64; tx[i][9] = 17;
        wbe16(tx[i] + 12, 0x0A2A); wbe16(tx[i] + 14, 2); wbe16(tx[i] + 16, 0x0808); wbe16(tx[i] + 18, 0x0808);
        wbe16(tx[i] + 10, nat_cksum(tx[i], 20, 0)); wbe16(tx[i] + 20, 4000); wbe16(tx[i] + 22, 9); wbe16(tx[i] + 24, RN_MTU - 20);
        txlen[i] = RN_MTU;
    }
    int done = 0, queued = 0;
    *max_us = 0;
    uint64_t t0 = now_us, next = now_us;
    #define SUPPLY() for (; down && queued < n && rn_ < 16 && (!trickle_us || now_us - t0 >= (uint64_t)queued * trickle_us); queued++) \
        { memset(d, 0, 40); d[0] = 0x45; wbe16(d + 2, RN_MTU); d[9] = 17; rput(d, RN_MTU); }
    while (done < n && now_us - t0 < 20000000) {
        SUPPLY();
        while (now_us < next) { SUPPLY(); pump(); now_us += 20; }
        int ntx = down ? 0 : (n - done < 8 ? n - done : 8), nt = 0;
        // as romnet.device: the knock, its wait with interrupts on (the main board's pump runs), then the session
        rnc_knock(c);
        for (uint64_t w = now_us + RN_KNOCK_WAIT_US; now_us < w;) { SUPPLY(); pump(); now_us += 20; }
        c->knocked = true;
        uint64_t s0 = now_us;   // (Disable() from here: the unlock on)
        int k = rnc_turn(c, tx, txlen, ntx, sent, rx, rxlen, 8, budget, &nt);
        uint32_t us = (uint32_t)(now_us - s0);
        if (us > *max_us) *max_us = us;
        dev_ses_us += us;
        if (k < 0) k = 0;
        bool more;
        int before = done;
        if (down) { done += k; more = k == 8 || c->more_down; } else { for (int i = 0; i < nt; i++) done += sent[i]; more = nt < ntx || ntx == 8; }   // (as the device)
        dev_bytes += (uint64_t)(done - before) * RN_MTU;
        next = now_us + (more ? 1000 : 20000 - (now_us - s0) % 20000);   // (MORE_US, as the device)
    }
    uint32_t ms = (uint32_t)((now_us - t0) / 1000);
    return ms ? (uint32_t)((uint64_t)n * (RN_MTU - 28) / ms) : 0;
}

static void t_device_session_budget(void) {
    static rn_client_t c;
    uint32_t md0, md1, mu0, mu1;
    ping_setup(&c); model = true;
    uint32_t down0 = dev_bulk(&c, true, 96, 0, &md0);
    ping_setup(&c); model = true;
    uint32_t down1 = dev_bulk(&c, true, 96, 86, &md1);
    // the figures `rom xfer stats` shows, on the model (NET STATS: romnet.h)
    printf("    down, the adapter's figures: %lu sessions, %lu us average (longest %lu), %lu frames (most %lu); gaps %lu/%lu/%lu/%lu; "
           "refused %lu none, %lu busy, %lu late, %lu check\n", (unsigned long)R->sessions,
           (unsigned long)(R->sessions ? R->st_us / R->sessions : 0), (unsigned long)R->st_us_max, (unsigned long)R->st_frames,
           (unsigned long)R->st_frames_max, (unsigned long)R->st_gap[0], (unsigned long)R->st_gap[1], (unsigned long)R->st_gap[2],
           (unsigned long)R->st_gap[3], (unsigned long)R->ref_none, (unsigned long)R->ref_busy, (unsigned long)R->ref_late,
           (unsigned long)R->ref_check);
    CHECK(R->st_frames >= 96 && R->st_us_max > 0 && R->st_gap[0] > 0);   // (follow-on turns: gaps under 6 ms)
    // Bench 2026-11-30 (7ba59c6d): the main board's data comes as TCP lets it, a datagram at a time. Supplied one every
    // 8 ms (~68 KB/s), sessions keep up: a DOWN that comes after a session's last ask makes the close's UPWAIT say so
    // (UPCLEAR_DOWN), and the next turn comes 4 ms later, not at the VBL or the idle pace.
    uint32_t mt;
    ping_setup(&c); model = true; trickle_us = 8000;
    uint32_t tr = dev_bulk(&c, true, 96, 86, &mt);
    trickle_us = 0;
    printf("    down, a datagram every 8 ms (~68 KB/s offered): %lu KB/s, longest session %lu us; gaps %lu/%lu/%lu/%lu; refused %lu late, %lu none\n",
           (unsigned long)tr, (unsigned long)mt, (unsigned long)R->st_gap[0], (unsigned long)R->st_gap[1],
           (unsigned long)R->st_gap[2], (unsigned long)R->st_gap[3], (unsigned long)R->ref_late, (unsigned long)R->ref_none);
    CHECK(tr >= 55 && mt <= 10000);   // keeps up with what is offered, Disable() bounded
    // Bench 2026-11-30 (c99353f8): sessions of 17-32 ms on the A500+. Its 68000 copies a frame several times slower than
    // the cycle counts say (chip RAM, the display's DMA): a frame begun near the budget's end overran it. The driver now
    // measures a frame's cost and starts one only if it fits. The model with the 68000 three times slower:
    uint32_t sd, su;
    model_slow = 3;
    ping_setup(&c); model = true;
    uint32_t sdown = dev_bulk(&c, true, 48, 86, &sd);
    ping_setup(&c); model = true;
    uint32_t sup = dev_bulk(&c, false, 48, 86, &su);
    model_slow = 1; model = false;
    printf("    the 68000 3x slower: down %lu KB/s (longest session %lu us), up %lu KB/s (%lu us); a frame measured at %u / %u ticks\n",
           (unsigned long)sdown, (unsigned long)sd, (unsigned long)sup, (unsigned long)su, c.up_cost, c.down_cost);
    CHECK(sd <= 9500);   // down: the hard end holds
    CHECK(su <= 9500);   // up too: the opening's wait is out of it (one frame's copy is never cut in two)
    // Bench 2026-11-30 (da7d6a18): a full DOWN read took 7.3 ms on the A500+ under load (about 4 x the cycle counts).
    // Read piece by piece, each started only if it fits, a DOWN goes over sessions (the adapter holds it between them,
    // RN_HOLD_US), so no session runs long and none is refused late. The model at that pace:
    uint32_t hd, hdmax;
    model_slow = 4;
    ping_setup(&c); model = true;
    hd = dev_bulk(&c, true, 48, 86, &hdmax);
    model_slow = 1; model = false;
    printf("    the A500+'s pace (4x): down %lu KB/s, longest session %lu us; a piece costs %u ticks; refused %lu late, %lu none; "
           "DOWNs held across a session %s\n", (unsigned long)hd, (unsigned long)hdmax, c.down_cost, (unsigned long)R->ref_late,
           (unsigned long)R->ref_none, R->st_frames_max <= 1 ? "(one a session or parts)" : "");
    CHECK(hdmax <= 9000 && R->ref_late == 0 && hd > 0);
    // The timings measured on the A500+ (bench 2026-11-30, 5fcdd0a5): an UP frame 2560 us (1.2 x the cycle counts), a
    // DOWN piece 1024 us (2.2 x), the rest 2 x; the knock's wait out of Disable(). The rate to expect:
    uint32_t bd, bdm, bu, bum;
    model_class[0] = 12; model_class[1] = 22; model_class[2] = 20;
    ping_setup(&c); model = true;
    dev_ses_us = dev_bytes = 0;
    bd = dev_bulk(&c, true, 64, 86, &bdm);
    uint32_t down_us_kb = dev_bytes ? (uint32_t)(dev_ses_us * 1024 / dev_bytes) : 0;
    unsigned dcost = c.down_cost;
    ping_setup(&c); model = true;
    bu = dev_bulk(&c, false, 64, 86, &bum);
    model_class[0] = model_class[1] = model_class[2] = 10; model = false;
    printf("    the A500+'s measured timings: down %lu KB/s (longest session %lu us; a piece %lu us), up %lu KB/s (%lu us; a frame %lu us)\n",
           (unsigned long)bd, (unsigned long)bdm, 64ul * dcost, (unsigned long)bu, (unsigned long)bum, 64ul * c.up_cost);
    printf("    CPU per KB down, interrupts off: %lu us (at 47 KB/s: %lu%% of the 68000 in sessions alone)\n",
           (unsigned long)down_us_kb, (unsigned long)(down_us_kb * 47 / 10000));
    CHECK(bdm <= 9500 && bum <= 9500 && bd > 0 && bu > 0);
    // The knock's wait with interrupts on (the driver: rnc_knock, its wait, then the session): the OS's reads between
    // (here a few of Kickstart's) are let by, and the session opens.
    ping_setup(&c);
    rnc_knock(&c);
    for (int i = 0; i < 40; i++) { rd(0x2a000u + (unsigned)i); wait_us(50); }
    c.knocked = true;
    static uint8_t tx1[1][RN_MTU], rx1[8][RN_MTU];
    uint16_t tl1[1] = {40}, rl1[8];
    bool s1[1];
    int nt1;
    icmp_echo(tx1[0], RN_NAT_GW, 0x4242, 7);
    CHECK(rnc_turn(&c, tx1, tl1, 1, s1, rx1, rl1, 8, 86, &nt1) >= 0 && s1[0] && R->strays == 0);
    ping_setup(&c); model = true;
    uint32_t up0 = dev_bulk(&c, false, 96, 0, &mu0);
    ping_setup(&c); model = true;
    uint32_t up1 = dev_bulk(&c, false, 96, 86, &mu1);
    model = false;
    printf("    no budget: down %lu KB/s (longest session %lu us), up %lu KB/s (%lu us)\n", (unsigned long)down0,
           (unsigned long)md0, (unsigned long)up0, (unsigned long)mu0);
    printf("    5.5 ms budget: down %lu KB/s (longest session %lu us), up %lu KB/s (%lu us)\n", (unsigned long)down1,
           (unsigned long)md1, (unsigned long)up1, (unsigned long)mu1);
    CHECK(md1 <= 10000 && mu1 <= 10000);   // Disable() at most ~10 ms a session
    CHECK(md0 > md1 && mu0 > mu1);
    CHECK(down1 > 0 && up1 > 0);
    pump = NULL;
}

// INFO (bench 2026-11-30: which romnet.device runs?): the driver says its build id and counters in a session; the
// adapter keeps them for NET STATS, and the session goes on.
static void t_driver_info(void) {
    static rn_client_t c;
    ping_setup(&c);
    static const uint16_t info[RN_INFO_WORDS] = {0x64e8, 0xd3bc, 100, 50, 7, 3, 12, 2, 60, 50, 130, 40, 30, 50, 10, 999, 40, 12, 300, 900, 64};
    c.info = info;
    static uint8_t tx[1][RN_MTU], rx[8][RN_MTU];
    uint16_t txlen[1] = {40}, rxlen[8];
    bool sent[1];
    int nt;
    icmp_echo(tx[0], RN_NAT_GW, 0x4242, 1);
    rnc_turn(&c, tx, txlen, 1, sent, rx, rxlen, 8, 86, &nt);
    CHECK(sent[0] && c.info == NULL && R->drv_infos == 1 && R->strays == 0 && R->drv_n == RN_INFO_WORDS);
    now_us += RN_HOLD_US + 1;   // (no main board here: the UP kept past the LOCK goes after RN_HOLD_US, the link free)
    romnet_idle(R, (uint32_t)now_us);
    for (int i = 0; i < RN_INFO_WORDS; i++) CHECK(R->drv[i] == info[i]);
    // NET STATS carries it after the session figures
    memcpy(lb.rx, (const uint8_t[]){RN_LINK_CMD, RN_LINK_STATS}, 2);
    link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - 2;
    link_poll();
    CHECK(link_stub_ready && lb.tx[3] == 0);
    uint32_t len = lb.tx[0] | lb.tx[1] << 8;
    CHECK(len - 2 == 82 + 2 + 2 * RN_INFO_MAX + 4 + 8);
    CHECK(lb.tx[4 + 82] == RN_INFO_WORDS && lb.tx[4 + 84] == 0xe8 && lb.tx[4 + 85] == 0x64 && lb.tx[4 + 86] == 0xbc && lb.tx[4 + 87] == 0xd3);
    link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - (2 + len);
    link_poll();
    // An older driver's INFO (16 words, no count: d8a87c91 against a newer adapter, bench 2026-11-30), and one cut short
    // by a SAY: taken, and the session goes on (the UP after it is taken)
    CHECK(open_session());
    rd(RN_SAY + RN_SAY_INFO);
    static const uint16_t old16[16] = {0xd8a8, 0x7c91, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14};
    for (int i = 0; i < 16; i++) rd(RN_WIN + old16[i]);
    CHECK(R->drv_n == 16 && R->drv[0] == 0xd8a8 && R->drv[15] == 14 && R->drv_infos == 2 && R->state == RS_OPEN);
    rd(RN_SAY + RN_SAY_INFO);
    rd(RN_WIN + RN_INFO_WORDS);
    rd(RN_WIN + 0x1234); rd(RN_WIN + 0x5678);   // (3 of 21, then the driver says something else)
    fill(pattern, 30, 4);
    CHECK(up(0, pattern, 30, false) == RN_ST_UPOK && R->drv_infos == 2 && R->strays == 0);
    CHECK(lock());
    pump = NULL;
}

// Is a wifirom there? (romnet_device.c ses_probe: an empty session.) With one it opens and leaves a waiting DOWN for the
// next; on an Amiga without one the reads are Kickstart's words, and it gives up within the hard end.
static uint16_t c_rd_bare(rn_client_t *c, uint32_t idx) { (void)c; now_us += 1; return table[idx]; }
static void t_probe(void) {
    static rn_client_t c;
    ping_setup(&c);
    static uint8_t tx[1][RN_MTU], rx[8][RN_MTU];
    uint16_t txlen[1], rxlen[8];
    bool sent[1];
    int nt;
    CHECK(rnc_turn(&c, tx, txlen, 0, sent, rx, rxlen, 0, 86, &nt) == 0 && c.sessions == 1);
    CHECK(image_whole());
    txlen[0] = (uint16_t)icmp_echo(tx[0], RN_NAT_GW, 0x524E, 1);
    int got = rnc_turn(&c, tx, txlen, 1, sent, rx, rxlen, 8, 86, &nt);   // ... and traffic goes on as ever
    CHECK(got >= 0 && sent[0] && c.sessions == 2);
    c.sessions = 0;
    c.rd = c_rd_bare;
    uint64_t t0 = now_us;
    CHECK(rnc_turn(&c, tx, txlen, 0, sent, rx, rxlen, 0, 86, &nt) == -1 && c.sessions == 0);
    CHECK(now_us - t0 <= 64u * RN_SESSION_HARD + 1500);
    pump = NULL;
}

// The hard end (bench 2026-11-30: a session of 19.9 ms on the A500+): with the main board answering nothing, eight UPs
// queued (the first held, the rest BUSY) still end within RN_SESSION_HARD of the session's start, and the longest
// session's phases are kept for INFO.
static void t_session_hard_end(void) {
    static rn_client_t c;
    ping_setup(&c);
    pump = NULL;   // the main board answers no POLL
    model = true;
    static uint8_t tx[8][RN_MTU], rx[8][RN_MTU];
    uint16_t txlen[8], rxlen[8];
    bool sent[8];
    for (int i = 0; i < 8; i++) { txlen[i] = RN_MTU; memset(tx[i], 0, RN_MTU); tx[i][0] = 0x45; wbe16(tx[i] + 2, RN_MTU); }
    int nt;
    uint64_t t0 = now_us;
    rnc_turn(&c, tx, txlen, 8, sent, rx, rxlen, 8, 86, &nt);
    uint32_t us = (uint32_t)(now_us - t0);
    model = false;
    printf("    no main board: the session %lu us (hard end %u us), %d UPs tried, %d taken; longest: %u ticks = open %u + up %u + down %u + close %u\n",
           (unsigned long)us, 64 * RN_SESSION_HARD, nt, (int)sent[0], c.worst[0], c.worst[1], c.worst[2], c.worst[3], c.worst[4]);
    CHECK(us <= 64u * RN_SESSION_HARD + 1500);   // (the last wait's tick and the LOCK read)
    CHECK(sent[0] && nt < 8);                    // the rest untried: the next turn sends them
    CHECK(c.worst[0] > 0 && c.worst[1] + c.worst[2] + c.worst[3] + c.worst[4] == c.worst[0]);
}

// ===== A file to the Amiga with TCP in the loop (root-cause model, bench 634a5cda: 12 KB/s) =====================
// The model above moved datagrams that were simply there; the bench's copy is TCP, and its rate is what TCP makes of
// the path. Here the path is the same (the adapter's romnet.c and link.c, net_echo.c, pump_timed's link, the driver's
// rnc_turn with the A500+'s measured costs) and both ends are TCP:
// - The board: lwIP 2.2's sender as tcp_out.c, tcp_in.c and tcp.c do it: MSS 536 (the link's MTU), the first cwnd
//   LWIP_TCP_CALC_INITIAL_CWND (2144), ssthresh TCP_SND_BUF; slow start with RFC 3465's cap (2 MSS an ACK, 1 after an
//   RTO), congestion avoidance by bytes acked; lwIP's five-clause dup ACK and fast retransmit at 3 (ssthresh half the
//   flight, cwnd + 3 MSS, inflated by 1 MSS a dup ACK after); the RTO on the 500 ms slow timer (rtime in ticks, RTT
//   measured in ticks, sa/sv from 0/6, rto then 3 ticks = the bench's 1500 ms; backoff; all unacked back to unsent,
//   snd_nxt kept); Nagle on the last partial segment. amiga_tcp.c's 4 x 1460 bytes queued at most. Transfer's engine
//   (amiga_send.c): a 16 KB chunk over HTTPS (blocking, ~300 ms: the bench's 13 requests in 3.9 s), the next fetched
//   while one goes out (its wait hook pumps the socket every ms), and net_main.c's loop: the socket topped up, then
//   sleep_ms(20) when nothing moved. romnet_router.c's 16-deep ring (tail drop).
// - The Amiga: romnet.device's turns (the VBL server's busy/hot pace, a write's wake, the follow-on timer, the knock's
//   wait with interrupts on, rnc_turn with the 5.5 ms budget, writes left untried kept), the wake latency, and a
//   BSD-style receiver as Roadshow's (cumulative ACKs; one at once for a segment out of order or one already had;
//   else delayed: every ack_every-th segment, or on the 200 ms fast timer), its time per segment, window 63784 (bench).
#define TM_MSS 536u
#include "tcp_watch.h"
static tcp_watch_t TW;   // the board's watch (tcp_watch.c), fed as romnet_router.c feeds it: checked against the model
#define TM_CAP (4u * 1460u)
#define TM_CHUNK 16384u
typedef struct {
    uint32_t file, https_us, rs_us, wake_us, wnd;
    int ack_every;      // the receiver ACKs at once every n-th in-order segment; 0: only on its 200 ms fast timer; -1: BSD
                        // (delayed, sent when Transfer's read opens the window by 2 MSS, or on the fast timer)
    int drop_every;     // a data segment lost on the way every n-th (0: none): an unknown loss, to see what it costs
    uint32_t loss_at;   // ... or one loss only, of the segment at this byte (0: none)
    int tail_every;     // the last segment a flight can send (the cap or the data reached) lost every n-th time
    int ack_drop_every; // the Amiga's ACK lost on the way up every n-th
    uint32_t tf_ns;     // Transfer's 68000 time a byte read (recv, CRC-32, Write), ns (0: none)
    uint32_t ss0;       // ssthresh at the start (0: lwIP's, TCP_SND_BUF)
    uint32_t poll_gap_us;   // the main board between POLLs (0: the model's 120 us)
    uint32_t call_us;   // the main board's fixed cost a link call (calibration, bench b76a82c7)
    bool coalesce;      // the driver keeps only the newest pure ACK of those waiting to go up (option a)
    uint32_t cap;       // amiga_tcp's queued bytes at most (0: 4 x 1460)
    uint32_t app_sleep_us;   // net_main's sleep when nothing moved (0: 20 ms)
} tm_param_t;
typedef struct {
    uint32_t ms, kbs, rto, fast, dupacks, rexmit, segs, ring_drops, lost, sessions, frames;
    uint32_t idle_app_ms, idle_rto_ms, wnd_ms, cwnd, ssthresh, rto_ms, acks;
    uint32_t cpu_us, idle_us, ses_us;   // the 68000 during the copy: Roadshow and Transfer, nothing, the driver's sessions
} tm_result_t;
static tm_param_t TP;
static tm_result_t TR;
static struct {
    // lwIP
    uint32_t una, sp, max, app_end, cwnd, ssthresh, bytes_acked, rto_end, rttest, rtseq, ticks, wnd;
    int dupacks, rtime, rto, sa, sv, nrtx;
    bool infr, rto_flag;
    uint64_t next_slow, last_new_ack;
    // the engine
    uint32_t chunks, pushed_chunks, out_rem;
    bool fetching, pre_ready;
    uint64_t fetch_end, next_app, next_hook;
    // the receiver
    uint32_t rcv_nxt, ooo_s[32], ooo_e[32];
    int nooo, pend;
    uint64_t rs_free, next_fast;
    // the driver
    uint8_t txq[8][RN_MTU];
    uint16_t txl[8];
    int ntxq;
    uint64_t want_turn, next_vbl;
    int busy, vblc;
    bool hot;
    // segments delivered, waiting for Roadshow
    uint32_t rq_s[64], rq_l[64];
    uint64_t rq_t[64];
    int rq_h, rq_n;
    uint64_t t0, t_last;
    uint32_t nseg, ntail, nackup, rb, adv;
    uint64_t t_app, tf_ns_done;
    bool done;
} TM;

static void tm_emit(uint32_t seq, uint32_t len, bool tail) {
    TM.nseg++;
    if (tail) TM.ntail++;
    TR.segs++;
    if (seq < TM.max) TR.rexmit++;
    bool lose = (TP.drop_every && TM.nseg % (uint32_t)TP.drop_every == 0) || (TP.loss_at && seq == TP.loss_at && seq >= TM.max) ||
                (tail && TP.tail_every && TM.ntail % (uint32_t)TP.tail_every == 0);
    static uint8_t d[RN_MTU];
    memset(d, 0, 40);
    d[0] = 0x45; wbe16(d + 2, (uint16_t)(40 + len)); d[9] = 6;
    wbe16(d + 20, 49152); wbe16(d + 22, 6800); d[32] = 0x50; d[33] = 0x18;
    wbe16(d + 24, (uint16_t)(seq >> 16)); wbe16(d + 26, (uint16_t)seq);
    if (lose) { TR.lost++; tw_down(&TW, d, 40 + len, (uint32_t)(now_us / 1000), true); return; }   // (lost past the ring)
    uint32_t before = r_drops;
    rput(d, 40 + len);
    tw_down(&TW, d, 40 + len, (uint32_t)(now_us / 1000), r_drops == before);
}
// tcp_output: what the window lets out, from the send pointer (snd_nxt, or the first unacked after an RTO)
static void tm_output(void) {
    uint32_t wnd = TM.cwnd < TM.wnd ? TM.cwnd : TM.wnd;
    while (TM.sp < TM.app_end) {
        uint32_t len = TM.app_end - TM.sp < TM_MSS ? TM.app_end - TM.sp : TM_MSS;
        // Nagle: the last segment, partial, waits while anything is unacked (lwIP's tcp_do_output_nagle); a
        // retransmission is never partial-held
        if (len < TM_MSS && TM.sp >= TM.max && TM.max != TM.una && !TM.infr && TM.sp + len < TP.file) break;
        if (TM.sp - TM.una + len > wnd) break;
        uint32_t nx = TM.sp + len, nl = TM.app_end - nx < TM_MSS ? TM.app_end - nx : TM_MSS;
        tm_emit(TM.sp, len, nx >= TM.app_end || nx - TM.una + nl > wnd);   // (tail: the flight's last for now)
        if (TM.rtime < 0) TM.rtime = 0;
        if (!TM.rttest) { TM.rttest = TM.ticks ? TM.ticks : 1; TM.rtseq = TM.sp; }
        TM.sp += len;
        if (TM.sp > TM.max) TM.max = TM.sp;
    }
}
// amiga_tcp's t_send: what fits under 4 x 1460 bytes queued (unacked + unsent)
static void tm_flush(void) {
    uint32_t cap = TP.cap ? TP.cap : TM_CAP;
    uint32_t q = TM.app_end - TM.una, room = q < cap ? cap - q : 0, k = TM.out_rem < room ? TM.out_rem : room;
    TM.app_end += k;
    TM.out_rem -= k;
    if (k) tm_output();
}
static void tm_slowtmr(void) {
    TM.ticks++;
    if (TM.una == TM.max || TM.rtime < 0) return;
    if (TM.rtime < 0x7fff) TM.rtime++;
    if (TM.rtime < TM.rto) return;
    static const uint8_t backoff[13] = {1, 2, 3, 4, 5, 6, 7, 7, 7, 7, 7, 7, 7};
    int idx = TM.nrtx < 12 ? TM.nrtx : 12;
    TM.rto = ((TM.sa >> 3) + TM.sv) << backoff[idx];
    TM.rtime = 0;
    uint32_t eff = TM.cwnd < TM.wnd ? TM.cwnd : TM.wnd;
    TM.ssthresh = eff / 2 < 2 * TM_MSS ? 2 * TM_MSS : eff / 2;
    TM.cwnd = TM_MSS;
    TM.bytes_acked = 0;
    TM.rto_flag = true;
    TM.rto_end = TM.max;
    TM.rttest = 0;
    TM.sp = TM.una;   // all unacked back to unsent (snd_nxt kept: an ACK beyond the send pointer still counts)
    TM.nrtx++;
    TR.rto++;
    tm_output();
}
static void tm_ack(uint32_t ack, uint32_t wnd) {
    TR.acks++;
    bool same_wnd = wnd == TM.wnd;
    if (ack <= TM.una) {
        if (same_wnd && TM.rtime >= 0 && TM.una != TM.max && ack == TM.una) {
            TR.dupacks++;
            TM.dupacks++;
            if (TM.dupacks > 3) TM.cwnd += TM_MSS;
            if (TM.dupacks >= 3 && !TM.infr) {   // tcp_rexmit_fast: the first unacked again
                TR.fast++;
                uint32_t eff = TM.cwnd < TM.wnd ? TM.cwnd : TM.wnd;
                TM.ssthresh = eff / 2 < 2 * TM_MSS ? 2 * TM_MSS : eff / 2;
                TM.cwnd = TM.ssthresh + 3 * TM_MSS;
                TM.infr = true;
                TM.rttest = 0;
                uint32_t len = TM.max - TM.una < TM_MSS ? TM.max - TM.una : TM_MSS;
                tm_emit(TM.una, len, false);
            }
        } else TM.dupacks = 0;
        TM.wnd = wnd;
        tm_output();
        return;
    }
    if (ack > TM.max) ack = TM.max;
    uint32_t acked = ack - TM.una;
    if (TM.infr) { TM.infr = false; TM.cwnd = TM.ssthresh; TM.bytes_acked = 0; }
    TM.nrtx = 0;
    TM.dupacks = 0;
    if (TM.rttest && TM.rtseq < ack) {   // the RTT in slow-timer ticks (tcp_in.c)
        int m = (int)(TM.ticks - TM.rttest);
        m -= TM.sa >> 3; TM.sa += m; if (m < 0) m = -m; m -= TM.sv >> 2; TM.sv += m;
        TM.rttest = 0;
    }
    TM.rto = (TM.sa >> 3) + TM.sv;
    if (TM.cwnd < TM.ssthresh) TM.cwnd += acked < (TM.rto_flag ? 1u : 2u) * TM_MSS ? acked : (TM.rto_flag ? 1u : 2u) * TM_MSS;
    else { TM.bytes_acked += acked; if (TM.bytes_acked >= TM.cwnd) { TM.bytes_acked -= TM.cwnd; TM.cwnd += TM_MSS; } }
    TM.una = ack;
    if (TM.sp < ack) TM.sp = ack;
    if (TM.rto_flag && ack >= TM.rto_end) TM.rto_flag = false;
    TM.rtime = TM.una == TM.max ? -1 : 0;
    TM.wnd = wnd;
    TM.last_new_ack = now_us;
    tm_flush();
    tm_output();
}
// The board's side in time: the slow timer, the engine, and what the time with nothing in flight was waiting for.
static void tm_board(void) {
    uint64_t dt = now_us - TM.t_last;
    TM.t_last = now_us;
    if (!TM.done) {
        if (TM.una == TM.max) TR.idle_app_ms += (uint32_t)dt;   // (us here; ms at the end) nothing in flight
        else if (now_us - TM.last_new_ack > 200000) TR.idle_rto_ms += (uint32_t)dt;   // in flight, no ACK for 200 ms+
        else if (TM.sp < TM.app_end) TR.wnd_ms += (uint32_t)dt;   // data waiting for the window
    }
    while (now_us >= TM.next_slow) { TM.next_slow += 500000; tm_slowtmr(); }
    if (TM.fetching) {
        if (now_us >= TM.fetch_end) { TM.fetching = false; TM.pre_ready = true; TM.next_app = now_us; }
        else if (now_us >= TM.next_hook) { TM.next_hook = now_us + 1000; tm_flush(); }   // as_pump in the wait hook
        if (TM.fetching) return;
    }
    if (now_us < TM.next_app) return;
    tm_flush();
    bool moved = false;
    if (!TM.out_rem && TM.pre_ready) {   // the next chunk out
        TM.pre_ready = false;
        TM.pushed_chunks++;
        uint32_t off = (TM.pushed_chunks - 1) * TM_CHUNK;
        TM.out_rem = TP.file - off < TM_CHUNK ? TP.file - off : TM_CHUNK;
        tm_flush();
        moved = true;
    }
    if (TM.out_rem && !TM.pre_ready && !TM.fetching && TM.chunks * TM_CHUNK < TP.file) {   // prefetch the one after
        TM.chunks++;
        TM.fetching = true;
        TM.fetch_end = now_us + TP.https_us;
        TM.next_hook = now_us + 1000;
        moved = true;
    }
    TM.next_app = now_us + (moved ? 0 : TP.app_sleep_us ? TP.app_sleep_us : 20000);   // net_main.c: sleep_ms(20) when nothing moved
}
static void tm_pump(void) { pump_timed(); tm_board(); }
static bool tm_up(void *ctx, const uint8_t *d, size_t n) {   // the Amiga's ACK, through lwIP (romnet_router_up)
    (void)ctx;
    if (TP.ack_drop_every && ++TM.nackup % (uint32_t)TP.ack_drop_every == 0) return true;   // (lost on the way up)
    tw_up(&TW, d, n, (uint32_t)(now_us / 1000));
    if (n >= 40 && d[9] == 6) tm_ack((uint32_t)be16(d + 28) << 16 | be16(d + 30), be16(d + 34));
    return true;
}

// The receiver (Roadshow)
static void tm_send_ack(void) {
    TM.pend = 0;
    if (TP.coalesce && TM.ntxq) TM.ntxq--;   // (option a: the waiting pure ACK replaced by this, cumulative, newer one)
    if (TM.ntxq == 8) return;   // (the driver's queue: never this deep here)
    uint8_t *a = TM.txq[TM.ntxq];
    memset(a, 0, 40);
    a[0] = 0x45; wbe16(a + 2, 40); a[9] = 6;
    wbe16(a + 20, 6800); wbe16(a + 22, 49152); a[32] = 0x50; a[33] = 0x10;
    TM.adv = TM.rcv_nxt + TP.wnd - TM.rb;   // (the right edge said: the window is what Transfer hasn't read yet)
    wbe16(a + 28, (uint16_t)(TM.rcv_nxt >> 16)); wbe16(a + 30, (uint16_t)TM.rcv_nxt); wbe16(a + 34, (uint16_t)(TP.wnd - TM.rb));
    TM.txl[TM.ntxq++] = 40;
    uint64_t t = now_us + TP.wake_us;   // CMD_WRITE: the task woken
    if (t < TM.want_turn) TM.want_turn = t;
}
static void tm_segment(uint32_t s, uint32_t l) {
    uint32_t e = s + l;
    if (s == TM.rcv_nxt) {
        TM.rb += l;
        TM.rcv_nxt = e;
        bool filled = false;
        for (bool again = true; again;) {
            again = false;
            for (int i = 0; i < TM.nooo; i++)
                if (TM.ooo_s[i] <= TM.rcv_nxt) {
                    if (TM.ooo_e[i] > TM.rcv_nxt) { TM.rb += TM.ooo_e[i] - TM.rcv_nxt; TM.rcv_nxt = TM.ooo_e[i]; }
                    TM.ooo_s[i] = TM.ooo_s[--TM.nooo]; TM.ooo_e[i] = TM.ooo_e[TM.nooo];
                    again = filled = true;
                    break;
                }
        }
        if (filled || (TP.ack_every > 0 && ++TM.pend >= TP.ack_every)) tm_send_ack();
        else if (TP.ack_every <= 0) TM.pend++;   // (delayed: the fast timer, or Transfer's read opening the window)
        return;
    }
    if (s > TM.rcv_nxt && TM.nooo < 32) { TM.ooo_s[TM.nooo] = s; TM.ooo_e[TM.nooo++] = e; }
    tm_send_ack();   // out of order, or one already had: a (dup) ACK at once
}
// The 68000 beside the driver: Roadshow's work a segment (rs_us: its input, checksum, the ACK), then Transfer's a byte
// it reads (tf_ns: recv's copy, the CRC-32, the Write), in that order (Roadshow's task above Transfer's), in whatever
// the driver's sessions leave: nothing moves while one runs (Disable()); the knock's wait is free (the driver sleeps).
// The window is what Transfer hasn't read yet; a read that opens it by 2 MSS sends an update (BSD).
static void tm_cpu(void) {
    uint64_t dt = now_us - TM.t_app;
    TM.t_app = now_us;
    while (dt) {
        if (TM.rq_n) {
            uint64_t take = dt < TM.rq_t[TM.rq_h] ? dt : TM.rq_t[TM.rq_h];
            TM.rq_t[TM.rq_h] -= take;
            dt -= take;
            if (!TM.done) TR.cpu_us += (uint32_t)take;
            if (!TM.rq_t[TM.rq_h]) {
                tm_segment(TM.rq_s[TM.rq_h], TM.rq_l[TM.rq_h]);
                TM.rq_h = (TM.rq_h + 1) % 64;
                TM.rq_n--;
            }
            continue;
        }
        if (TM.rb) {
            uint64_t all = ((uint64_t)TM.rb * TP.tf_ns > TM.tf_ns_done ? (uint64_t)TM.rb * TP.tf_ns - TM.tf_ns_done : 0) / 1000u;
            if (all <= dt) {
                TM.rb = 0; TM.tf_ns_done = 0; dt -= all;
                if (!TM.done) TR.cpu_us += (uint32_t)all;
                // the file's end: Transfer has read it all (its OK goes up next: the board's file time ends there)
                if (TM.rcv_nxt >= TP.file && !TM.done) { TM.done = true; TR.ms = (uint32_t)((now_us - dt - TM.t0) / 1000); }
            }
            else {   // (part of it: whole bytes read, the rest of a byte's time carried)
                TM.tf_ns_done += dt * 1000u;
                uint32_t k = (uint32_t)(TM.tf_ns_done / TP.tf_ns);
                TM.rb -= k;
                TM.tf_ns_done -= (uint64_t)k * TP.tf_ns;
                if (!TM.done) TR.cpu_us += (uint32_t)dt;
                dt = 0;
            }
            // BSD's window update: the right edge would move by 2 MSS or more (tcp_output's adv test)
            if (TP.ack_every != 0 && TM.rcv_nxt + TP.wnd - TM.rb >= TM.adv + 2 * TM_MSS) tm_send_ack();
            continue;
        }
        if (!TM.done) TR.idle_us += (uint32_t)dt;
        dt = 0;
    }
}
static void tm_roadshow(void) {
    tm_cpu();
    if (now_us >= TM.next_fast) { TM.next_fast += 200000; if (TM.pend) tm_send_ack(); }
}
static void tm_deliver(const uint8_t *d, uint16_t n) {
    if (n < 40 || d[9] != 6 || TM.rq_n == 64) return;
    int k = (TM.rq_h + TM.rq_n++) % 64;
    TM.rq_s[k] = (uint32_t)be16(d + 24) << 16 | be16(d + 26);
    TM.rq_l[k] = (uint32_t)be16(d + 2) - 40u;
    TM.rq_t[k] = TP.rs_us ? TP.rs_us : 1;   // (the work left, us)
}

// The driver's turn (romnet_device.c turn(): the knock, its wait with interrupts on, the session; then the VBL pace)
static void tm_turn(rn_client_t *c) {
    static uint8_t rx[8][RN_MTU];
    uint16_t rxlen[8];
    bool sent[8];
    int ntx = TM.ntxq, nt = 0;
    rnc_knock(c);
    for (uint64_t w = now_us + RN_KNOCK_WAIT_US; now_us < w;) { tm_pump(); tm_roadshow(); now_us += 20; }
    c->knocked = true;
    tm_cpu();
    uint64_t s0 = now_us;
    int nrx = rnc_turn(c, TM.txq, TM.txl, ntx, sent, rx, rxlen, 8, 86, &nt);
    if (!TM.done) TR.ses_us += (uint32_t)(now_us - s0);
    TM.t_app = now_us;   // (Disable(): Roadshow and Transfer stood still)
    TR.sessions++;
    if (nrx < 0) nrx = 0;
    TR.frames += (uint32_t)nrx;
    int k = 0;   // what was sent leaves the queue; the untried (and any not taken) stay, in order
    for (int i = 0; i < TM.ntxq; i++) {
        if (i < nt && sent[i]) continue;
        if (k != i) { memcpy(TM.txq[k], TM.txq[i], TM.txl[i]); TM.txl[k] = TM.txl[i]; }
        k++;
    }
    for (int i = 0; i < nt; i++) TR.frames += sent[i];
    TM.ntxq = k;
    for (int i = 0; i < nrx; i++) tm_deliver(rx[i], rxlen[i]);
    bool more = nt < ntx || nrx == 8 || c->more_down || nt > 0;
    if (ntx || nrx || more) TM.busy = 25;
    TM.hot = nt > 0 || nrx > 0 || more;
    if (more) { uint64_t t = now_us + 1000 + TP.wake_us; if (t < TM.want_turn) TM.want_turn = t; }
    if (TM.ntxq) { uint64_t t = now_us + TP.wake_us; if (t < TM.want_turn) TM.want_turn = t; }   // (a write's signal, pending)
}

static void tm_run(const tm_param_t *p) {
    static rn_client_t c;
    ping_setup(&c);
    echo.up_fn = tm_up;
    pump = tm_pump;
    model = true;
    model_class[0] = 12; model_class[1] = 22; model_class[2] = 20;   // the A500+'s measured timings
    r_drops = 0;
    TP = *p;
    pump_gap_us = TP.poll_gap_us ? TP.poll_gap_us : 120;
    pump_call_us = TP.call_us;
    memset(&TR, 0, sizeof TR);
    memset(&TM, 0, sizeof TM);
    tw_reset(&TW);
    TM.t0 = TM.t_last = TM.t_app = now_us;
    TM.cwnd = 2 * TM_MSS * 2;   // LWIP_TCP_CALC_INITIAL_CWND(536) = 2144
    TM.ssthresh = TP.ss0 ? TP.ss0 : 8 * 1460;     // TCP_SND_BUF
    TM.wnd = TP.wnd;
    TM.adv = TP.wnd;   // (the right edge said: rcv_nxt 0 + the window)
    TM.rtime = -1;
    TM.sv = 6; TM.rto = 6;      // LWIP_TCP_RTO_TIME 3000 / 500
    TM.next_slow = now_us + 500000;
    TM.last_new_ack = now_us;
    TM.fetching = true; TM.chunks = 1; TM.fetch_end = now_us + TP.https_us; TM.next_hook = now_us + 1000;   // the first chunk
    TM.next_fast = now_us + 200000;
    TM.next_vbl = now_us + 20000;
    TM.want_turn = UINT64_MAX;
    while (!TM.done && now_us - TM.t0 < 120000000u) {
        tm_roadshow();
        if (now_us >= TM.next_vbl) {   // the VBL server: busy/hot pace
            TM.next_vbl += 20000;
            if (TM.busy) TM.busy--;
            int every = TM.busy ? (TM.hot ? 1 : 4) : 5;
            if (++TM.vblc >= every) { TM.vblc = 0; uint64_t t = now_us + TP.wake_us; if (t < TM.want_turn) TM.want_turn = t; }
        }
        if (now_us >= TM.want_turn) { TM.want_turn = UINT64_MAX; tm_turn(&c); continue; }
        tm_pump();
        now_us += 20;
    }
    if (!TM.done) TR.ms = (uint32_t)((now_us - TM.t0) / 1000);
    TR.kbs = TR.ms ? TP.file / TR.ms : 0;   // (bytes per ms = KB/s, as the board's log says it)
    TR.ring_drops = r_drops;
    TR.idle_app_ms /= 1000; TR.idle_rto_ms /= 1000; TR.wnd_ms /= 1000;
    TR.cwnd = TM.cwnd; TR.ssthresh = TM.ssthresh; TR.rto_ms = (uint32_t)TM.rto * 500u;
    model = false;
    model_class[0] = model_class[1] = model_class[2] = 10;
    pump = NULL;
    pump_gap_us = 120;
    pump_call_us = 0;
    echo.up_fn = r_up;
}
static void tm_print(const char *what) {
    const tw_counts_t *w = &TW.n;
    uint32_t all = TR.cpu_us + TR.idle_us + TR.ses_us;
    printf("    %s: the 68000 during it: %lu%% Roadshow and Transfer, %lu%% the driver's sessions, %lu%% idle\n", what,
           (unsigned long)(all ? 100ull * TR.cpu_us / all : 0), (unsigned long)(all ? 100ull * TR.ses_us / all : 0),
           (unsigned long)(all ? 100ull * TR.idle_us / all : 0));
    printf("    %s, the board's watch: %lu segs, %lu again, %lu RTO (%lu spurious, %lu tail; %lu ms waited), %lu fast, %lu dup ACKs "
           "of %lu, ring %lu; idle %lu ms; longest wait for an ACK %lu ms; RTT avg %lu max %lu ms; the Amiga's window down to %lu, "
           "holding the board back %lu ms\n", what, (unsigned long)w->segs,
           (unsigned long)w->again, (unsigned long)w->rto, (unsigned long)w->rto_spurious, (unsigned long)w->rto_tail,
           (unsigned long)w->rto_wait_ms, (unsigned long)w->fast, (unsigned long)w->dupacks, (unsigned long)w->acks,
           (unsigned long)w->ring_lost, (unsigned long)w->idle_ms, (unsigned long)w->gap_max_ms,
           (unsigned long)(w->rtt_n ? w->rtt_sum_ms / w->rtt_n : 0), (unsigned long)w->rtt_max_ms, (unsigned long)w->wnd_min,
           (unsigned long)w->rwnd_ms);
    printf("    %s, the adapter: refused %lu no session, %lu another in, %lu late, %lu check; %lu link errors on the board\n", what,
           (unsigned long)R->ref_none, (unsigned long)R->ref_busy, (unsigned long)R->ref_late, (unsigned long)R->ref_check,
           (unsigned long)echo.errors);
    printf("    %s: %lu KB/s (%lu ms); %lu sessions, %lu frames; TCP: %lu segments, %lu again, %lu RTO, %lu fast retransmits, "
           "%lu dup ACKs of %lu; lost %lu, ring full %lu; nothing in flight %lu ms, no ACK 200 ms+ %lu ms, window-bound %lu ms; "
           "cwnd %lu ssthresh %lu rto %lu ms\n", what, (unsigned long)TR.kbs, (unsigned long)TR.ms, (unsigned long)TR.sessions,
           (unsigned long)TR.frames, (unsigned long)TR.segs, (unsigned long)TR.rexmit, (unsigned long)TR.rto, (unsigned long)TR.fast,
           (unsigned long)TR.dupacks, (unsigned long)TR.acks, (unsigned long)TR.lost, (unsigned long)TR.ring_drops,
           (unsigned long)TR.idle_app_ms, (unsigned long)TR.idle_rto_ms, (unsigned long)TR.wnd_ms, (unsigned long)TR.cwnd,
           (unsigned long)TR.ssthresh, (unsigned long)TR.rto_ms);
}

static void t_tcp_transfer_model(void) {
    // Today's numbers (bench 634a5cda and before): a 200 KB file, HTTPS 300 ms a 16 KB chunk (13 requests in 3.9 s),
    // the A500+'s session costs (tm_run), wake latency 1.3 ms, the Amiga's window 63784, ssthresh 1072 from the start
    // (see below), Roadshow 2 ms a segment.
    tm_param_t base = {.file = 200u * 1024u, .https_us = 300000, .rs_us = 2000, .wake_us = 1300, .wnd = 63784, .ack_every = -1,
                       .ss0 = 1072};
    tm_param_t p = base;
    p.ss0 = 0;
    tm_run(&p);
    tm_print("A. the link and TCP, a fresh connection, Transfer free");
    CHECK(TM.done && TR.rto == 0 && TW.n.rto == 0 && TW.n.again == 0);
    uint32_t kb_a = TR.kbs;
    // ssthresh 1072 with cwnd 15008 after the file (bench): lwIP sets ssthresh = max(min(cwnd, wnd) / 2, 2 MSS) at a
    // loss, and grows cwnd by an MSS per cwnd acked above it: 1072 -> 15008 takes ~200 KB acked with no loss between.
    // So the one loss was before the file (the connection's SYN: cwnd is 1 MSS then), none during it.
    p = base;
    tm_run(&p);
    tm_print("B. as A, ssthresh 1072 from the start (the bench's)");
    CHECK(TM.done && TR.rto == 0 && TR.cwnd >= 12000 && TR.cwnd <= 18000);   // the bench's cwnd after a file: ~15008
    uint32_t kb_b = TR.kbs;
    // What the bench's 12 KB/s needs, if not TCP: the 68000's time in Transfer (recv's copy, the CRC-32 a byte, the
    // Write) beside Roadshow's and the driver's.
    static const uint32_t tf_ms_kb[] = {10, 20, 30, 40, 50, 60};
    uint32_t kb_tf[6];
    for (int i = 0; i < 6; i++) {
        p = base;
        p.tf_ns = tf_ms_kb[i] * 1000000u / 1024u;
        tm_run(&p);
        char w[80];
        snprintf(w, sizeof w, "C%d. as B, Transfer %lu ms a KB", i + 1, (unsigned long)tf_ms_kb[i]);
        tm_print(w);
        kb_tf[i] = TR.kbs;
        CHECK(TM.done && TR.rto == 0);
    }
    // And what losses would look like instead: RTOs (lwIP's 1-1.5 s, then backoff), cwnd low after the file.
    p = base;
    p.drop_every = 12;
    tm_run(&p);
    tm_print("D. as B, a segment lost every 12th");
    CHECK(TR.rto + TR.fast > 0 && TW.n.rto + TW.n.fast > 0 && TR.cwnd < 8000);   // (cwnd low after: not the bench's)
    printf("    KB/s: A %lu, B %lu; Transfer at 10/20/30/40/50/60 ms a KB: %lu/%lu/%lu/%lu/%lu/%lu\n", (unsigned long)kb_a,
           (unsigned long)kb_b, (unsigned long)kb_tf[0], (unsigned long)kb_tf[1], (unsigned long)kb_tf[2], (unsigned long)kb_tf[3],
           (unsigned long)kb_tf[4], (unsigned long)kb_tf[5]);
}

// Bench of b76a82c7 (driver 7e41fa0c): 200 KB in 16385 ms; 1491 sessions of 3759 us average, 0.5 frames each; the
// sessions 22 ms of interrupts off a KB; the 68000 0% idle; TCP clean (no retransmission), RTT 368 ms average, the
// Amiga's window never below 65535; 267 ACKs. The model calibrated to it, then the offload options on it.
static void tm_line(const char *what) {
    uint32_t all = TR.cpu_us + TR.idle_us + TR.ses_us;
    printf("    %-44s %3lu KB/s %6lu ms  %4lu sessions %4lu us avg %4lu frames  %5lu us/KB in sessions  idle %2lu%%  RTT %3lu ms  "
           "ACKs %3lu  win>=%lu\n", what, (unsigned long)TR.kbs, (unsigned long)TR.ms, (unsigned long)TR.sessions,
           (unsigned long)(TR.sessions ? TR.ses_us / TR.sessions : 0), (unsigned long)TR.frames,
           (unsigned long)(TR.ses_us / 200u), (unsigned long)(all ? 100ull * TR.idle_us / all : 0),
           (unsigned long)(TW.n.rtt_n ? TW.n.rtt_sum_ms / TW.n.rtt_n : 0), (unsigned long)TW.n.acks, (unsigned long)TW.n.wnd_min);
}
static void t_tcp_calibrate(void) {
    static const uint32_t call[] = {0, 500, 1000, 2000, 3000};
    for (int g = 0; g < 5; g++) {
        tm_param_t p = {.file = 200u * 1024u, .https_us = 300000, .rs_us = 30000, .wake_us = 1300, .wnd = 65535,
                        .ack_every = -1, .ss0 = 1072, .call_us = call[g]};
        tm_run(&p);
        char w[64];
        snprintf(w, sizeof w, "link call +%lu us", (unsigned long)call[g]);
        tm_line(w);
    }
}

// ===== romnet's file channel (rn_stream.c, option c): the endpoint alone, both sides, a pipe between ===============
#include "rn_stream.h"
static rns_t SA, SB;   // the Amiga (listens), the board (connects)
static uint8_t sa_t[4096], sa_r[16384], sb_t[16384], sb_r[8192];
static uint32_t s_now, s_up_frames, s_down_frames;
static int s_drop_up_every;   // lose every n-th Amiga -> board frame (an UP lost after its UPOK)
// Frames each way until neither has any, ticking the clock; events of each side ORed in *ea, *eb.
static void s_pump(int rounds, int *ea, int *eb) {
    static uint8_t f[RN_MTU];
    for (int r = 0; r < rounds; r++) {
        bool any = false;
        for (size_t n; (n = rns_frame(&SB, f, s_now)) != 0;) { any = true; s_down_frames++; *ea |= rns_input(&SA, f, n, s_now); }
        for (size_t n; (n = rns_frame(&SA, f, s_now)) != 0;) {
            any = true;
            if (s_drop_up_every && ++s_up_frames % (uint32_t)s_drop_up_every == 0) continue;
            if (!s_drop_up_every) s_up_frames++;
            *eb |= rns_input(&SB, f, n, s_now);
        }
        s_now++;
        if (!any && !rns_pending(&SA) && !rns_pending(&SB) && SA.t_nxt == SA.t_una && SB.t_nxt == SB.t_una) break;
    }
}
static void s_setup(void) {
    rns_init(&SA, sa_t, sizeof sa_t, sa_r, sizeof sa_r, 25);
    SA.lazy_ack = true;
    rns_init(&SB, sb_t, sizeof sb_t, sb_r, sizeof sb_r, 250);
    s_now = 1; s_up_frames = s_down_frames = 0; s_drop_up_every = 0;
}
static void t_stream_endpoint(void) {
    int ea = 0, eb = 0;
    s_setup();
    rns_connect(&SB, 7);   // nobody listens: refused
    s_pump(10, &ea, &eb);
    CHECK((eb & RNS_EV_RESET) && SB.state == RNS_CLOSED);
    s_setup();
    rns_listen(&SA);
    ea = eb = 0; s_pump(4, &ea, &eb);
    CHECK(eb & RNS_EV_LISTEN);   // the board hears there is a listener
    rns_connect(&SB, 8);
    ea = eb = 0; s_pump(10, &ea, &eb);
    CHECK((ea & RNS_EV_CONNECTED) && (eb & RNS_EV_CONNECTED) && SA.state == RNS_OPEN && SB.state == RNS_OPEN);
    // 100 KB down while lines go up, every 7th UP lost: all of it, in order, both ways
    static uint8_t src[102400], dst[102400], up_src[3000], up_dst[3000];
    for (unsigned i = 0; i < sizeof src; i++) src[i] = (uint8_t)(i * 7 + (i >> 9));
    for (unsigned i = 0; i < sizeof up_src; i++) up_src[i] = (uint8_t)(i * 3 + 1);
    uint32_t w = 0, r = 0, uw = 0, ur = 0;
    s_drop_up_every = 7;
    for (int k = 0; k < 20000 && (r < sizeof src || ur < sizeof up_src); k++) {
        w += rns_write(&SB, src + w, sizeof src - w);
        if (k % 3 == 0) uw += rns_write(&SA, up_src + uw, (sizeof up_src - uw) < 100 ? sizeof up_src - uw : 100);
        ea = eb = 0; s_pump(1, &ea, &eb);
        r += rns_read(&SA, dst + r, 1500);   // (Transfer reads 1.5 KB at a time)
        ur += rns_read(&SB, up_dst + ur, sizeof up_dst - ur);
    }
    CHECK(r == sizeof src && !memcmp(src, dst, sizeof src));
    CHECK(ur == sizeof up_src && !memcmp(up_src, up_dst, sizeof up_src));
    CHECK(SA.again > 0);   // the lost UPs were sent again
    printf("    100 KB down, 3 KB up, every 7th UP lost: %lu frames down, %lu up (%lu sent again on the Amiga's side)\n",
           (unsigned long)s_down_frames, (unsigned long)s_up_frames, (unsigned long)SA.again);
    // The UPs a download costs: the Amiga acknowledges with its window's updates only (a quarter of 16 KB)
    s_drop_up_every = 0; s_up_frames = 0;
    w = r = 0;
    for (int k = 0; k < 20000 && r < sizeof src; k++) {
        w += rns_write(&SB, src + w, sizeof src - w);
        ea = eb = 0; s_pump(1, &ea, &eb);
        r += rns_read(&SA, dst + r, 4096);
    }
    CHECK(r == sizeof src && !memcmp(src, dst, sizeof src));
    printf("    100 KB down: %lu UPs (TCP over romnet: ~1.3 a KB, ~130)\n", (unsigned long)s_up_frames);
    CHECK(s_up_frames <= 30);
    // Bench (option c, 63 KB then a stall): the Amiga's window updates lost (UPs dropped after their UPOK), the board's
    // window closed: its probe gets the edge said again, and the file goes on
    s_drop_up_every = 0;
    {
        uint32_t w2 = 0, r2 = 0, lost_acks = 0;
        for (int k = 0; k < 40000 && r2 < sizeof src; k++) {
            w2 += rns_write(&SB, src + w2, sizeof src - w2);
            static uint8_t ff[RN_MTU];
            for (size_t n; (n = rns_frame(&SB, ff, s_now)) != 0;) rns_input(&SA, ff, n, s_now);
            for (size_t n; (n = rns_frame(&SA, ff, s_now)) != 0;) {
                if (ff[1] == RN_STR_ACK && k < 20000) { lost_acks++; continue; }   // every window update lost for a while
                rns_input(&SB, ff, n, s_now);
            }
            s_now++;
            r2 += rns_read(&SA, dst + r2, 4096);
        }
        CHECK(r2 == sizeof src && !memcmp(src, dst, sizeof src) && lost_acks > 0);
        printf("    window updates lost (%lu): 100 KB through by the board's probes\n", (unsigned long)lost_acks);
    }
    // A frame built but not sent (the session's budget): owed again, nothing lost
    static uint8_t f[RN_MTU];
    rns_write(&SB, src, 1000);
    size_t n = rns_frame(&SB, f, s_now);
    CHECK(n > RN_STR_HDR && f[1] == RN_STR_DATA);
    rns_unsent(&SB, f);
    r = 0; ea = eb = 0; s_pump(10, &ea, &eb);
    r = rns_read(&SA, dst, 2000);
    CHECK(r == 1000 && !memcmp(src, dst, 1000));
    // FIN: the board ends its stream; the Amiga reads everything, then sees the end
    rns_write(&SB, src, 500);
    rns_close(&SB);
    ea = eb = 0; s_pump(10, &ea, &eb);
    CHECK((ea & RNS_EV_FIN) && SA.fin_rcvd && rns_read(&SA, dst, 2000) == 500 && SB.fin_acked);
    // A new CONNECT (the board started over) replaces the connection: the old one is reset for the Amiga's reader
    rns_connect(&SB, 9);
    ea = eb = 0; s_pump(10, &ea, &eb);
    CHECK((ea & RNS_EV_RESET) && (ea & RNS_EV_CONNECTED) && SA.conn == 9 && SB.state == RNS_OPEN);
    // A frame of the old connection is answered RESET
    rns_init(&SB, sb_t, sizeof sb_t, sb_r, sizeof sb_r, 250);
    rns_connect(&SB, 8);
    SB.state = RNS_OPEN; SB.peer_edge = 1000; SB.ctl = 0;   // (a board that thinks connection 8 is still on)
    rns_write(&SB, src, 10);
    ea = eb = 0; s_pump(10, &ea, &eb);
    CHECK((eb & RNS_EV_RESET) && SB.state == RNS_CLOSED && SA.state == RNS_OPEN && SA.conn == 9);
}

// ===== The file channel's rate on the model (option c): the same link, sessions and A500+ costs as the TCP model ======
// The board: rn_stream.c fed as the HTTPS half delivers (a 16 KB chunk every https_us, the next prefetched), its frames
// in the DOWNs no datagram takes (romnet_router.c). The Amiga: romnet.device's turn with the channel's frames in the
// slots (st_input, rns_unsent: as romnet_device.c), Transfer reading at app_ns a byte on the 68000 the sessions leave
// (recv's copy and the Write; no CRC: the board checks it), the window's updates acknowledging.
static rns_t SMB, SMA;
static uint8_t smb_t[16384], smb_r[8192], sma_t[4096], sma_r[16384];
static struct { uint32_t file, https_us, app_ns, fed, read; uint64_t t0, next_chunk, cpu_free, cpu_busy, idle; bool done;
                uint32_t ms, sessions, frames_up, frames_down; } SM;
static size_t sm_down(void *ctx, uint8_t *d) {
    size_t n = r_down(ctx, d);
    return n ? n : rns_frame(&SMB, d, (uint32_t)(now_us / 1000));
}
static bool sm_up(void *ctx, const uint8_t *d, size_t n) {
    if (n && d[0] == RN_STR_TAG) { SM.frames_up++; rns_input(&SMB, d, n, (uint32_t)(now_us / 1000)); return true; }
    return r_up(ctx, d, n);
}
static void sm_board(void) {   // HTTPS: a chunk every https_us (prefetched), written as the channel's buffer takes it
    while (SM.fed < SM.file && now_us >= SM.next_chunk) {
        static uint8_t z[1024];
        uint32_t k = SM.file - SM.fed < sizeof z ? SM.file - SM.fed : sizeof z;
        uint32_t chunk_end = ((SM.fed / 16384u) + 1u) * 16384u;
        if (k > chunk_end - SM.fed) k = chunk_end - SM.fed;
        uint32_t w = rns_write(&SMB, z, k);
        SM.fed += w;
        if (SM.fed % 16384u == 0 && w) SM.next_chunk += SM.https_us;
        if (w < k) break;
    }
}
static void sm_pump(void) { pump_timed(); sm_board(); }
static void sm_cpu(uint64_t until) {   // Transfer on the 68000 between sessions
    uint64_t t = SM.cpu_free > now_us ? SM.cpu_free : now_us;
    (void)until;
    static uint8_t b[4096];
    uint32_t k = rns_read(&SMA, b, sizeof b);
    if (k) { SM.read += k; SM.cpu_free = t + (uint64_t)k * SM.app_ns / 1000u; SM.cpu_busy += (uint64_t)k * SM.app_ns / 1000u; }
    if (!SM.done && SM.read >= SM.file && now_us >= SM.cpu_free) { SM.done = true; SM.ms = (uint32_t)((SM.cpu_free - SM.t0) / 1000); }
}
static void sm_turn(rn_client_t *c) {
    static uint8_t tx[8][RN_MTU], rx[8][RN_MTU];
    uint16_t txl[8], rxl[8];
    bool sent[8];
    int ntx = 0, nt = 0;
    for (size_t n; ntx < 8 && (n = rns_frame(&SMA, tx[ntx], SM.frames_down)) != 0; ntx++) txl[ntx] = (uint16_t)n;
    rnc_knock(c);
    for (uint64_t w = now_us + RN_KNOCK_WAIT_US; now_us < w;) { sm_pump(); now_us += 20; }
    c->knocked = true;
    uint64_t s0 = now_us;
    int nrx = rnc_turn(c, tx, txl, ntx, sent, rx, rxl, 8, 86, &nt);
    SM.cpu_free += now_us - s0;   // (Disable(): Transfer stood still)
    SM.sessions++;
    for (int i = 0; i < ntx; i++) if (i >= nt || !sent[i]) rns_unsent(&SMA, tx[i]);
    for (int i = 0; i < (nrx > 0 ? nrx : 0); i++) { SM.frames_down++; rns_input(&SMA, rx[i], rxl[i], SM.frames_down); }
}
static uint32_t sm_run(uint32_t file, uint32_t https_us, uint32_t app_ns_byte, unsigned *sessions, unsigned *ups) {
    static rn_client_t c;
    ping_setup(&c);
    echo.up_fn = sm_up; echo.down_fn = sm_down;
    pump = sm_pump;
    model = true;
    model_class[0] = 12; model_class[1] = 22; model_class[2] = 20;
    memset(&SM, 0, sizeof SM);
    SM.file = file; SM.https_us = https_us; SM.app_ns = app_ns_byte;
    rns_init(&SMB, smb_t, sizeof smb_t, smb_r, sizeof smb_r, 5000);
    rns_init(&SMA, sma_t, sizeof sma_t, sma_r, sizeof sma_r, 25);
    SMA.lazy_ack = true;
    rns_listen(&SMA);
    SM.t0 = now_us; SM.next_chunk = now_us + https_us; SM.cpu_free = now_us;
    rns_connect(&SMB, 1);
    uint64_t next_vbl = now_us + 20000, want = now_us;
    while (!SM.done && now_us - SM.t0 < 60000000u) {
        if (now_us >= next_vbl) { next_vbl += 20000; if (now_us > want) want = now_us; }
        if (now_us >= want) {
            sm_turn(&c);
            sm_cpu(0);
            // as the device: work left (frames still coming, frames to send) -> the next turn MORE_US later, else the VBL
            want = (c.more_down || rns_pending(&SMA) || rns_pending(&SMB) || SMB.t_nxt != SMB.t_end) ? now_us + 1000 + 1300 : next_vbl;
            continue;
        }
        sm_pump();
        sm_cpu(0);
        now_us += 20;
    }
    model = false;
    model_class[0] = model_class[1] = model_class[2] = 10;
    pump = NULL;
    echo.up_fn = r_up; echo.down_fn = r_down;
    *sessions = SM.sessions; *ups = SM.frames_up;
    return SM.ms ? file / SM.ms : 0;
}
static void t_stream_rate_model(void) {
    // Transfer's 68000 time a KB without the CRC: recv's copy and the Write to RAM: (~4 ms a KB on chip RAM), and with
    // it (the bench's ~60 ms a KB less Roadshow's share: ~30); HTTPS as the bench's (300 ms a 16 KB chunk) and with
    // none (the link and the Amiga alone).
    static const struct { const char *what; uint32_t https, app_ms_kb; } R[] = {
        {"HTTPS 300 ms a chunk, Transfer 4 ms a KB (no CRC)", 300000, 4}, {"no HTTPS limit, Transfer 4 ms a KB (no CRC)", 1, 4},
        {"HTTPS 300 ms a chunk, Transfer 30 ms a KB (its CRC kept)", 300000, 30},
    };
    for (unsigned i = 0; i < sizeof R / sizeof R[0]; i++) {
        unsigned ses, ups;
        uint32_t kbs = sm_run(200u * 1024u, R[i].https, R[i].app_ms_kb * 1000000u / 1024u, &ses, &ups);
        printf("    file channel, %s: %lu KB/s (%lu ms), %u sessions, %u UPs; the 68000 in Transfer %lu ms\n", R[i].what,
               (unsigned long)kbs, (unsigned long)SM.ms, ses, ups, (unsigned long)(SM.cpu_busy / 1000));
        CHECK(SM.done && kbs > 0);
        if (i == 0) CHECK(kbs >= 30 && ups < 150);   // well above TCP's 12-13 on the same model, and few UPs
    }
}

static void t_e2e_echo(void) {
    setup(0);
    net_echo_reset(&echo, 0);
    pump = pump_step;
    CHECK(frames(30, 0) == 30);
    CHECK(echo.ups == 30 && echo.downs == 30 && echo.dropped == 0 && R->updrop == 0 && image_whole());
    pump = NULL;
}

static void t_e2e_restart_and_late_poller(void) {
    // The main board started late (its uack from a run long ago), then romnettest run again (its seq back to 0): in
    // step from the first frame either way
    setup(0);
    net_echo_reset(&echo, 0);
    echo.uack = 77;
    echo.next_dseq = 200;
    pump = pump_step;
    t_useq = 0;
    CHECK(frames(10, 1) == 10);
    t_useq = 0;   // romnettest again
    CHECK(frames(10, 2) == 10);
    pump = NULL;
    // No main board at all: the UP taken, no echo, the session ends, the UP dropped; the link's commands answered
    setup(0);
    CHECK(frames(3, 3) == 0 && image_whole());
    now_us += RN_HOLD_US + 1;   // (the UP kept past the LOCK: no POLL takes it, so it goes after RN_HOLD_US)
    romnet_idle(R, (uint32_t)now_us);
    CHECK(R->updrop >= 1 && !R->up_held);
    memcpy(lb.rx, (const uint8_t[]){0x06}, 1);   // LOG
    link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - 1;
    link_poll();
    CHECK(link_stub_ready && lb.tx[3] == 0);
    link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - 4;
    link_poll();
    // ... then the main board starts: the next frames echo
    net_echo_reset(&echo, 0);
    pump = pump_step;
    CHECK(frames(5, 4) == 5);
    pump = NULL;
}

static void t_link_free_after_any_end(void) {
    // A session ends (a stray, silence) with an UP held and a DOWN waiting: both let go, the link answers again. After a
    // LOCK both are held for the next session, and let go when none comes within RN_HOLD_US.
    for (int how = 0; how < 3; how++) {
        setup(0);
        fill(pattern, RN_MTU, 9);
        CHECK(open_session());
        CHECK(up(0, pattern, 50, false) == RN_ST_UPOK && R->up_held);
        CHECK(mb_poll(0, 0, NULL, 0) == 0 && mb_read() && (mb_ans[0] & RN_NF_UP));
        CHECK(mb_poll(0, 1, pattern, 20) == 1 && R->down_in);   // (uack 0: the UP still held)
        if (how == 0) {   // LOCK: both held for the next session (RN_HOLD_US); none comes: then both let go
            CHECK(lock());
            CHECK(R->down_in && R->up_held && !link_stub_ready);
            now_us += RN_HOLD_US + 1;
            romnet_idle(R, (uint32_t)now_us);
        }
        if (how == 1) rd(0x2a000);
        if (how == 2) wait_us(RN_IDLE_US + 1);
        CHECK(R->state == RS_NONE && !R->up_held && !R->down_in && image_whole());
        CHECK(mb_read() && (mb_ans[0] & RN_NF_REFUSED));
        for (int c = 0; c < 2; c++) {   // HELLO, LOG: answered, not BUSY
            uint8_t cmd = c ? 0x06 : 0x01;
            memcpy(lb.rx, &cmd, 1);
            link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - 1;
            link_poll();
            CHECK(link_stub_ready && lb.tx[3] == 0);
            uint32_t len = lb.tx[0] | lb.tx[1] << 8;
            link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - (2 + len);
            link_poll();
        }
    }
}

// Bench c71534f7: the main board rebooted (the router off: nothing POLLs) while the Amiga's driver kept sending UPs. Each
// UP kept past its LOCK answered every other command BUSY, a new one every ~100 ms, so `rom net on` never got through.
// Now a command lets the held UP go and is answered; NET STATS too; and the router then comes on and moves frames.
static void t_link_answers_with_up_held_and_no_poller(void) {
    setup(0);
    fill(pattern, RN_MTU, 5);
    for (int k = 0; k < 5; k++) {   // the driver's turns: an UP each, its LOCK, no POLL from the main board
        CHECK(open_session());
        CHECK(up((uint8_t)k, pattern, 40, false) == (RN_ST_UPOK | k) && R->up_held);
        CHECK(lock() && R->up_held);
        uint8_t hello = 0x01;   // HELLO (what `rom net on` asks first), with the UP still held
        memcpy(lb.rx, &hello, 1);
        link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - 1;
        link_poll();
        CHECK(link_stub_ready && lb.tx[3] == 0);   // answered, not BUSY
        uint32_t len = lb.tx[0] | lb.tx[1] << 8;
        link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - (2 + len);
        link_poll();
        CHECK(!R->up_held);   // (let go: counted dropped)
    }
    CHECK(R->updrop >= 5);
    // NET STATS with an UP held: answered too
    CHECK(open_session() && up(9, pattern, 40, false) == (RN_ST_UPOK | 9) && lock() && R->up_held);
    uint8_t q[2] = {RN_LINK_CMD, RN_LINK_STATS};
    memcpy(lb.rx, q, 2);
    link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - 2;
    link_poll();
    CHECK(link_stub_ready && lb.tx[3] == 0);
    { uint32_t len = lb.tx[0] | lb.tx[1] << 8; link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - (2 + len); link_poll(); }
    // The main board's drain (adapter_link.c one_drain, for an adapter before this fix): its two POLLs, byte for byte,
    // take a held UP and let it go
    CHECK(open_session() && up(11, pattern, 40, false) == (RN_ST_UPOK | 11) && lock() && R->up_held);
    {
        uint8_t dq[6] = {RN_LINK_CMD, RN_LINK_POLL, 0, 0, 0, 0};
        memcpy(lb.rx, dq, 6); link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - 6; link_poll();
        CHECK(link_stub_ready && lb.tx[3] == 0 && (lb.tx[4] & RN_NF_UP) && lb.tx[5] == 11);
        uint32_t len = lb.tx[0] | lb.tx[1] << 8; link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - (2 + len); link_poll();
        dq[2] = 12;
        memcpy(lb.rx, dq, 6); link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - 6; link_poll();
        CHECK(link_stub_ready && lb.tx[3] == 0 && !R->up_held);
        len = lb.tx[0] | lb.tx[1] << 8; link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - (2 + len); link_poll();
    }
    // The router on (the main board POLLs): the next UP goes through as ever
    CHECK(open_session() && up(10, pattern, 40, false) == (RN_ST_UPOK | 10));
    CHECK(mb_poll(0, 0, NULL, 0) == 0 && mb_read() && (mb_ans[0] & RN_NF_UP));
    CHECK(lock());
}

// Optimisation 1 (option c): a DOWN's data goes straight into the caller's buffer as words, a partial read's part kept in
// w between sessions. With the 68000 four times slower, DOWNs go over sessions in pieces: every byte must arrive right.
static void t_down_words_in_place(void) {
    static rn_client_t c;
    ping_setup(&c); model = true; model_slow = 4;
    static uint8_t d[RN_MTU], rx[8][RN_MTU], tx[1][RN_MTU];
    uint16_t rxlen[8], txlen[1] = {0};
    bool sent[1];
    int queued = 0, got = 0, bad = 0, partial_seen = 0;
    for (int k = 0; k < 400 && got < 24; k++) {
        for (; queued < 24 && rn_ < 16; queued++) {
            unsigned len = 40 + (unsigned)queued * 23 % (RN_MTU - 40);   // odd and even lengths
            for (unsigned i = 0; i < len; i++) d[i] = (uint8_t)(queued * 31 + i * 7 + (i >> 5));
            d[0] = 0x45; wbe16(d + 2, (uint16_t)len); rput(d, len);
        }
        int nt;
        rnc_knock(&c);
        for (uint64_t w = now_us + RN_KNOCK_WAIT_US; now_us < w;) { pump(); now_us += 20; }
        c.knocked = true;
        int n = rnc_turn(&c, tx, txlen, 0, sent, rx, rxlen, 8, 86, &nt);
        if (c.dn_part) partial_seen++;
        for (int i = 0; i < n; i++, got++) {
            unsigned len = 40 + (unsigned)got * 23 % (RN_MTU - 40);
            int ok = rxlen[i] == len;
            for (unsigned j = 4; ok && j < len; j++) ok = rx[i][j] == (uint8_t)(got * 31 + j * 7 + (j >> 5));
            if (!ok) bad++;
        }
        for (int i = 0; i < 100; i++) { pump(); wait_us(50); }
    }
    model = false; model_slow = 1; pump = NULL;
    printf("    24 DOWNs, the 68000 4x slower: %d whole, %d wrong, %d sessions ended mid-frame; %lu pieces, %lu ticks reading, %lu placing\n",
           got, bad, partial_seen, (unsigned long)c.pieces, (unsigned long)c.t_rom, (unsigned long)c.t_place);
    CHECK(got == 24 && bad == 0 && partial_seen > 0);
}

int main(void) {
    static const harness_test_t tests[] = {
        {"knock: K1 is K0 reversed; the pair, anywhere in a stream", t_knock_words},
        {"knock: near misses never knock (order, a read between, one bit off, doubles)", t_knock_near_misses},
        {"knock: Kickstart-like streams (fetches, branches, data, loops at K0 and K1, a checksum) never knock", t_knock_kickstart_streams},
        {"unlock: K2-K7 in a row opens; a read between, the wrong order, a double, too slow: never, nothing changed", t_unlock},
        {"overlay: none on an image without padding: no session", t_no_window},
        {"overlay: a 256 KB image's mirror half; 512 KB: the padding before the checksum, its gaps, caps, minimum", t_overlay_places},
        {"session: UP into the link's buffer, BUSY until acked; DOWN in pieces, either order; refused; none", t_session_up_and_down},
        {"session: UP with a bad CRC or a lost word refused; the link BUSY meanwhile, the frame untouched", t_session_up_errors},
        {"session: a stray read, a reset, silence, too long: the overlay back at once, a waiting DOWN refused", t_session_ends},
        {"session: romnettest's result to the log", t_result_logged},
        {"link: NET STATS", t_link_stats},
        {"end to end: 30 frames echoed by the main board's net_echo.c, none dropped", t_e2e_echo},
        {"phase 4: rn_client.c through the adapter, the router pump and net_nat.c: pings (gateway, Internet), DNS", t_client_through_router},
        {"phase 4 bench: ping the gateway (reply in 1-3 ms): a ROM read in the wait ends every session; without, all answered", t_ping_gateway_bench},
        {"phase 4 bench: romnet.device (its own session code) on a Roadshow-like flow: ping -c 10 the gateway, all answered", t_device_ping_bench},
        {"phase 5 bench: a bulk transfer down to a stack with few reads: none lost (romnet.device kept them; it dropped them)", t_device_bulk_down_with_few_reads},
        {"phase 5 bench: a session's Disable() bounded (5.5 ms of frame work), the rest on the next turn 4 ms later", t_device_session_budget},
        {"a session ends by its hard end (9 ms) even with the main board answering nothing; its phases kept for INFO", t_session_hard_end},
        {"an empty session finds a wifirom, and finds none on a bare Kickstart", t_probe},
        {"INFO: the driver's build id and counters reach the adapter's NET STATS", t_driver_info},
        {"root cause (bench 634a5cda, 12 KB/s): a 200 KB file to the Amiga with TCP in the loop", t_tcp_transfer_model},
        {"the model calibrated to bench b76a82c7, and the offload options on it", t_tcp_calibrate},
        {"DOWN: the data in place as words, a partial read's part kept between sessions: every byte right", t_down_words_in_place},
        {"file channel: a 200 KB file's rate on the model (the same link and A500+ costs as TCP's 12-13 KB/s)", t_stream_rate_model},
        {"file channel: the stream endpoint both ways, UPs lost, a frame not sent, FIN, a new connection, an old one's frame", t_stream_endpoint},
        {"stream: 200 x 576 bytes, many frames a session, UP and DOWN interleaved: the rate on the bench model", t_stream_rate},
        {"stream: an UP not taken by the LOCK: dropped, sent again, matched by its frame number", t_stream_lock_with_up_held},
        {"stream: an echo sent again (its answer lost): the duplicate ignored, nothing counted wrong", t_stream_duplicate_echoes},
        {"stream: the clocks (CIA-A VSYNC, CIA-B HSYNC) across their wrap; a counter set back is no time (bench)", t_hsync_time},
        {"end to end: a main board started late, romnettest run again, no main board then one: in step", t_e2e_restart_and_late_poller},
        {"link: after LOCK, a stray, silence with an UP held and a DOWN waiting: both let go, HELLO and LOG answered", t_link_free_after_any_end},
        {"link: the router off, the driver sending UPs: every command still answered (bench c71534f7 deadlock)", t_link_answers_with_up_held_and_no_poller},
    };
    return run_tests(tests, sizeof tests / sizeof tests[0]);
}
