// romnet's transport spike (netspike.c, wired into romswitch.c and link.c), with a C model of banner/netspike.S as the
// 68000: the trap's catch into the program, the send (its pattern as the addresses it reads, its own fetches between),
// the receive window a chunk at a time, the result, the hand-back with the image whole again; resets and a lost
// program; the link's RESTART 0xfb. And the send's check alone, against read streams with faults put in: words
// dropped, duplicated, reordered, damaged, a run of them lost.
// Run: make -C wifi-rom/firmware/sim/test
#include <stdlib.h>
#include <string.h>
#include "banner_layout.h"
#include "flash_host.h"
#include "harness.h"
#include "link.h"
#include "linkstub/link_stub.h"
#include "menu_rom.h"
#include "netspike.h"
#include "netspike_rom.h"
#include "rom_bus.h"
#include "romswitch.h"

static uint16_t table[ROM_TABLE_WORDS];
uint16_t *wifirom_sim_table = table;
int wifirom_sim_role_cache = -1;   // rom_store.c built with WIFIROM_SIM

// The bus and the clock romswitch.c sees (the model's stand-ins: wifirom_sim.c).
static uint64_t now_us;
static uint32_t reads, last_idx;
uint64_t time_us_64(void) { return now_us; }
uint32_t wifirom_sim_fine_us(void) { return (uint32_t)now_us; }
void wifirom_sim_menu_event(int ev) { (void)ev; }
uint32_t rom_bus_reads(void) { return reads; }
uint32_t rom_bus_last_word_index(void) { return last_idx; }
uint32_t rom_bus_late(void) { return 0; }

// link.c is linked in (RESTART 0xfb); its firmware slots are never given here, their hardware unused.
static link_buf_t lb;
link_stub_dma_t link_stub_dma;
bool link_stub_ncs = true, link_stub_ready;
void fw_hw_watchdog_start(uint32_t ms) { (void)ms; }
void fw_hw_watchdog_feed(void) {}
void fw_hw_watchdog_stop(void) {}
int fw_hw_reboot_flash_update(uint32_t off, uint32_t ms) { (void)off; (void)ms; return 0; }

#define P_IDX     (NS_PARAMS / 2)
#define MAGIC_IDX (BANNER_MAGIC / 2)
#define SAY(c)    (NS_SAY_IDX + (c))

static romswitch_t sw;
static uint8_t img[3][K256];

// What the adapter sees of the 68000's reads: all (the model), or with one read hidden from it (the log lost it).
static int hide_at = -1;   // the n-th read from now (counted by bus) never reaches romswitch
static uint32_t bus_n;

static void bus(uint32_t idx) {
    now_us += 1;   // (the tests' clock: a read a microsecond)
    reads++;
    last_idx = idx;
    if ((int)bus_n++ != hide_at) romswitch_read(&sw, idx);
}

static uint16_t P(uint32_t off) { return table[P_IDX + off / 2]; }

// Three images in the store, entry 0 the default and running.
static void setup(unsigned seed) {
    host_reset_flash();
    memset(table, 0x5a, sizeof table);
    now_us = 1000000;
    hide_at = -1;
    bus_n = 0;
    static const uint16_t ver[3][2] = {{40, 63}, {34, 5}, {37, 175}};
    for (int i = 0; i < 3; i++) {
        make_payload(img[i], K256, ver[i][0], ver[i][1], seed + i);
        static const uint8_t pc[4] = {0x00, 0xfc, 0x00, 0xd2};
        memcpy(img[i] + 4, pc, 4);
        CHECK(host_add_image(img[i], K256) != HOST_ADD_FAIL);
    }
    CHECK(romswitch_init(&sw));
    CHECK(romswitch_load(&sw, sw.current));
    CHECK(sw.count == 3 && sw.current == 0);
    romswitch_poll(&sw);
}

static bool serving(int i) {
    for (uint32_t w = 0; w < ROM_TABLE_WORDS; w++)
        if (table[w] != rom_entry_word(&sw.entries[i], w)) return false;
    return sw.current == i && !romswitch_banner_up(&sw);
}

// The running OS loops at word x in the trap's field until caught; the catch code: move.w #$2700,sr; parked (bra.s *)
// until the program is in the block and the loop a nop; reset; jmp entry. True if it got to the program's entry.
static bool catch_cpu(uint32_t x) {
    for (int t = 0; t < 1000 && table[x] == 0x60fe; t++) { bus(x); bus(x + 1); }
    uint16_t br = table[x];
    if ((br & 0xff00) != 0x6000 || br == 0x60fe) return false;
    uint32_t at = (uint32_t)((int32_t)x + 1 + (int8_t)(br & 0xff) / 2);
    if (table[at] != 0x46fc || table[at + 1] != 0x2700) return false;
    bus(at); bus(at + 1);
    if (table[at + 2] != 0x60fe) return false;   // parked: the block is still the field
    for (uint32_t w = BANNER_BLOCK / 2; w < (BANNER_BLOCK + BANNER_BLOCK_SIZE) / 2; w++)
        if (table[w] != 0x60fe) return false;
    for (int t = 0; t < 1000 && table[at + 2] == 0x60fe; t++) { bus(at + 2); bus(at + 3); }
    if (table[at + 2] != 0x4e71) return false;
    bus(at + 2);
    at++;
    if (table[at + 2] != 0x4e70 || table[at + 3] != 0x4ef9) return false;
    bus(at + 2); bus(at + 3);
    uint32_t to = (uint32_t)table[at + 4] << 16 | table[at + 5];
    bus(at + 4); bus(at + 5);
    if (to != BANNER_ROM_BASE + BANNER_BLOCK) return false;
    bus(BANNER_BLOCK / 2);   // the program's entry: it runs
    return true;
}

// ---- the 68000 (netspike.S)

typedef struct {
    int corrupt_chunk, corrupt_word;   // the word the 68000 reads wrong (a bad line), or -1
    bool stop_after_hello;             // the 68000 stops there (a reset: the caller takes over)
    uint32_t fetches;                  // the reads it made outside the window between START and END
    char said;                         // 'P', 'F', 0 (no chunk: timed out), 'H' (no ACK)
    uint16_t f[4];                     // what it told with FAIL
} cpu_t;

#define POLLS 2000   // the waits' polls (NS_POLLS on the real one: fewer here, same logic)
#define CODE  (BANNER_BLOCK / 2 + 0x40)   // where the model says the code's words are (only "in the block" matters)

static bool hello(void) {
    for (int t = 0; t < POLLS; t++) {
        bus(SAY(NS_SAY_HELLO));
        bus(P_IDX + NS_ACK / 2);
        if (P(NS_ACK)) return true;
        bus(CODE); bus(CODE + 1);
    }
    return false;
}

// One send word: the instruction's fetches (opcode, extension), the data read, the next ones' fetches.
static void send(cpu_t *c, uint16_t v, unsigned i) {
    uint32_t at = CODE + 8 + (i % NS_UNROLL) * 6;
    bus(at); bus(at + 1);
    bus(NS_WIN_IDX + v);
    bus(at + 2); bus(at + 3); bus(at + 4);
    c->fetches += 5;
}

// The program from its entry to FINAL (not the FINAL loop): the result in c.
static void program(cpu_t *c) {
    c->said = 0;
    if (!hello()) { c->said = 'H'; return; }
    if (c->stop_after_hello) return;
    uint32_t words = P(NS_SBLK) * NS_UNROLL;
    uint16_t v = NS_SEED_TX;
    bus(SAY(NS_SAY_START));
    for (uint32_t i = 0; i < words; i++) {
        send(c, v, i);
        v = ns_lfsr(v);
    }
    bus(SAY(NS_SAY_END));
    uint16_t want = NS_SEED_RX;
    uint32_t chunks = P(NS_CHUNKS);
    for (uint32_t ch = 0; ch < chunks; ch++) {
        bool in = false;
        for (int t = 0; t < POLLS && !in; t++) {
            bus(SAY(NS_SAY_REQ + (ch & 1)));
            bus(P_IDX + NS_SEQ / 2);
            in = P(NS_SEQ) == ch + 1;
        }
        if (!in) return;
        uint16_t first = want, diff = 0;
        for (uint32_t i = 0; i < NS_RX_WORDS; i++) {
            bus(CODE + 400 + i % 7);
            bus(NS_RX_IDX + i);
            uint16_t got = table[NS_RX_IDX + i];
            if ((int)ch == c->corrupt_chunk && (int)i == c->corrupt_word) got ^= 0x0100;
            diff |= got ^ want;
            want = ns_lfsr(want);
        }
        if (diff) {   // the second look finds the word; then FAIL until DONE
            want = first;
            uint32_t k = 0;
            uint16_t got = 0;
            for (; k < NS_RX_WORDS; k++) {
                bus(NS_RX_IDX + k);
                got = table[NS_RX_IDX + k];
                if ((int)ch == c->corrupt_chunk && (int)k == c->corrupt_word) got ^= 0x0100;
                if (got != want) break;
                want = ns_lfsr(want);
            }
            c->said = 'F';
            c->f[0] = (uint16_t)ch; c->f[1] = (uint16_t)k; c->f[2] = got; c->f[3] = want;
            for (int t = 0; t < POLLS && !P(NS_DONE); t++) {
                bus(SAY(NS_SAY_FAIL));
                for (int q = 0; q < 4; q++) bus(NS_WIN_IDX + c->f[q]);
                bus(P_IDX + NS_DONE / 2);
            }
            return;
        }
    }
    c->said = 'P';
    for (int t = 0; t < POLLS && !P(NS_DONE); t++) {
        bus(SAY(NS_SAY_PASS));
        bus(P_IDX + NS_DONE / 2);
    }
}

// The adapter's state lives in the table, which the hand-over fills with the image: a copy just before.
static netspike_t snap;

// FINAL: polls MAGIC until the image is in around it, then RESET + JMP $F80002 (the image's word 1) and on.
static bool final_loop(void) {
    snap = *netspike_state();
    for (int t = 0; t < 10 && table[MAGIC_IDX] == BANNER_MARKER; t++) bus(MAGIC_IDX);
    if (table[MAGIC_IDX] == BANNER_MARKER) return false;
    for (int t = 0; t < 10 && romswitch_banner_up(&sw); t++) bus(1);
    return true;
}

// setup, the spike started (kb each way) and the CPU caught into it.
static void open_spike(unsigned seed, uint32_t kb) {
    setup(seed);
    CHECK(romswitch_netspike(&sw, kb));
    CHECK(sw.phase == ROMSWITCH_TRAP);
    CHECK(catch_cpu(0x1000));
    CHECK(sw.phase == ROMSWITCH_NET);
}

// ---- the whole run

static void t_install(void) {
    open_spike(1, 8);
    for (int i = 0; i < 4; i++) CHECK(table[i] == netspike_head[i]);
    CHECK(netspike_head[2] == menu_head[2] && netspike_head[3] == menu_head[3]);   // the catch's jmp: the block's entry
    CHECK(table[MAGIC_IDX] == BANNER_MARKER);
    CHECK(P(NS_SBLK) == 8 * 512 / NS_UNROLL && P(NS_CHUNKS) == 4);
    CHECK(P(NS_ACK) == 1 && P(NS_SEQ) == 0 && P(NS_DONE) == 0);   // (the model sees every read: the log is on at once)
    netspike_t *r = netspike_state();
    CHECK(((uintptr_t)r & 15) == 0 && (uint8_t *)r >= (uint8_t *)table + NS_STATE &&
          (uint8_t *)(r + 1) <= (uint8_t *)table + BANNER_BLOCK);
    CHECK(r->kb == 8 && r->phase == NSP_HELLO && r->acked);
    // the cache warm-up (before the log starts, on the adapter) touches neither the table nor the run's state
    static uint16_t before[ROM_TABLE_WORDS];
    memcpy(before, table, sizeof table);
    netspike_warm();
    CHECK(!memcmp(before, table, sizeof table));
}

static void t_clean_run(void) {
    open_spike(2, 64);
    cpu_t c = {.corrupt_chunk = -1};
    program(&c);
    CHECK(c.said == 'P');
    CHECK(final_loop());
    CHECK(snap.phase == NSP_DONE && snap.result == 'P');
    CHECK(snap.s_words == 64 * 512 && snap.ok == snap.s_words && snap.data == snap.s_words);
    CHECK(snap.dropped == 0 && snap.dups == 0 && snap.reordered == 0 && snap.bad == 0 && snap.extra == 0 && snap.lost == 0);
    CHECK(c.fetches > 0 && snap.fetches == 0);   // the program's fetches (A17 = 1) never reach the log, nor the check
    CHECK(snap.chunks == 32 && snap.filled == 32 && snap.r_reads == 32 * NS_RX_WORDS);
    CHECK(snap.s_t1 > snap.s_t0 && snap.r_t1 > snap.r_t0);
    CHECK(serving(0));   // the image whole again, word for word: the receive window, the scratch, the block, all of it
    CHECK(sw.phase == ROMSWITCH_IDLE && sw.trap_prog == 0);
}

static void t_big_runs(void) {   // 128, 256, 512 KB each way: the LFSR wraps (65535 words), 256 chunks, all clean
    static const uint32_t kbs[] = {128, 256, 512};
    for (unsigned i = 0; i < 3; i++) {
        open_spike(20 + i, kbs[i]);
        cpu_t c = {.corrupt_chunk = -1};
        program(&c);
        CHECK(c.said == 'P');
        CHECK(final_loop());
        CHECK(snap.result == 'P' && snap.ok == kbs[i] * 512 && snap.s_words == kbs[i] * 512 && snap.dropped == 0 &&
              snap.dups == 0 && snap.reordered == 0 && snap.bad == 0 && snap.extra == 0);
        CHECK(snap.chunks == kbs[i] / 2 && snap.filled == kbs[i] / 2);
        CHECK(serving(0));
    }
}

static void t_window_restored_byte_for_byte(void) {
    open_spike(3, 4);
    cpu_t c = {.corrupt_chunk = -1};
    program(&c);
    // The pattern is in the window now, the hand-back not done yet: nothing of the image there.
    uint16_t w = NS_SEED_RX;
    for (int ch = 0; ch < 1; ch++) for (uint32_t i = 0; i < NS_RX_WORDS; i++) w = ns_lfsr(w);   // chunk 1's start
    CHECK(table[NS_RX_IDX] == w);
    // netspike_restore alone puts the image's words back (from flash) over the window, and nothing else
    uint16_t before = table[NS_RX_IDX - 1], after = table[NS_RX_IDX + NS_RX_WORDS];
    netspike_restore(&sw.entries[sw.current]);
    const uint8_t *im = img[0];
    bool same = true;
    for (uint32_t i = NS_RX_IDX; i < NS_RX_IDX + NS_RX_WORDS; i++) {
        uint32_t o = (2 * i) % K256;   // (a 256 KB image, mirrored: the window is in its second copy)
        same &= table[i] == (uint16_t)(im[o] << 8 | im[o + 1]);
    }
    CHECK(same);
    CHECK(table[NS_RX_IDX - 1] == before && table[NS_RX_IDX + NS_RX_WORDS] == after);
    CHECK(final_loop());
    CHECK(snap.result == 'P' && serving(0));
    // and the whole table is the image's bytes, as the 68000 reads them (mirrored for 256 KB)
    same = true;
    for (uint32_t i = 0; i < ROM_TABLE_WORDS; i++) {
        uint32_t o = (2 * i) % K256;
        same &= table[i] == (uint16_t)(im[o] << 8 | im[o + 1]);
    }
    CHECK(same);
}

static void t_receive_fail_reported(void) {
    open_spike(4, 16);
    cpu_t c = {.corrupt_chunk = 5, .corrupt_word = 77};
    program(&c);
    CHECK(c.said == 'F' && c.f[0] == 5 && c.f[1] == 77);
    CHECK(final_loop());
    CHECK(snap.result == 'F' && snap.f[0] == 5 && snap.f[1] == 77 && snap.f[2] == c.f[2] && snap.f[3] == c.f[3]);
    CHECK(snap.f[2] == (snap.f[3] ^ 0x0100));
    CHECK(snap.filled == 6);   // the chunks up to the bad one
    CHECK(serving(0));
}

static void t_send_drop_counted(void) {
    open_spike(5, 4);
    // the log loses the 3rd data word of the send (read 11: HELLO's 2, START, then 5 fetch + 1 data each... found below)
    cpu_t c = {.corrupt_chunk = -1};
    // HELLO: 2 reads, START: 1, then send word i's data read is read 3 + 6i + 2
    hide_at = (int)bus_n + 3 + 6 * 2 + 2;
    program(&c);
    CHECK(final_loop());
    CHECK(snap.dropped == 1 && snap.ok == snap.s_words - 1 && snap.dups == 0 && snap.reordered == 0 && snap.bad == 0);
    CHECK(snap.result == 'P' && serving(0));
}

static void t_refused(void) {
    setup(6);
    CHECK(!romswitch_netspike(&sw, 0));
    CHECK(!romswitch_netspike(&sw, NS_KB_MAX + 1));
    CHECK(sw.phase == ROMSWITCH_IDLE && serving(0));
    rom_role_set(ROM_ROLE_32_HI);   // a 32-bit pair: refused, nothing touched
    CHECK(!romswitch_netspike(&sw, 64));
    CHECK(sw.phase == ROMSWITCH_IDLE && serving(0));
    rom_role_set(ROM_ROLE_16);
    CHECK(romswitch_netspike(&sw, NS_KB_MAX));
    CHECK(!romswitch_netspike(&sw, 64));   // already switching
}

static void t_reset_while_it_runs(void) {
    open_spike(7, 8);
    cpu_t c = {.corrupt_chunk = -1, .stop_after_hello = true};
    program(&c);   // it has its ACK; then the machine goes quiet (a reset)
    now_us += 1000;
    romswitch_poll(&sw);   // (the reads so far)
    CHECK(!netspike_state()->reset);
    now_us += 200000;
    romswitch_poll(&sw);
    CHECK(netspike_state()->reset && netspike_state()->phase == NSP_ABORTED && P(NS_ACK) == 0);
    // started again from words 0-3: no ACK, it leaves through FINAL
    bus(0); bus(1); bus(2); bus(3); bus(BANNER_BLOCK / 2);
    c.stop_after_hello = false;
    program(&c);
    CHECK(c.said == 'H');
    CHECK(final_loop());
    CHECK(snap.reset && snap.result == 0 && serving(0));
}

static void t_lost_program_handed_back(void) {
    open_spike(8, 8);
    // the 68000 stops reading the ROM (crashed): after NS_IDLE_US the image goes back, the run as far as it got logged
    for (int k = 0; k < 7; k++) { now_us += 1000000; romswitch_poll(&sw); }
    CHECK(sw.phase == ROMSWITCH_RELEASING || sw.phase == ROMSWITCH_IDLE);
    now_us += 2000000;
    romswitch_poll(&sw);
    CHECK(serving(0));
}

// ---- the link: RESTART 0xfb [kb]

static int link_call(const uint8_t *req, uint32_t n) {
    memcpy(lb.rx, req, n);
    link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - n;
    link_poll();
    if (!link_stub_ready) return -1;
    uint32_t len = lb.tx[0] | lb.tx[1] << 8;
    int st = lb.tx[3];
    link_stub_dma.ch[0].transfer_count = LINK_RX_MAX - (2 + len);
    link_poll();
    return st;
}

static void t_link_restart_0xfb(void) {
    setup(9);
    link_init(&lb, &sw);
    CHECK(link_call((const uint8_t[]){0x07, 0xfb, 0x01}, 3) == 2);          // kb must be a u16
    CHECK(link_call((const uint8_t[]){0x07, 0xfb, 0x01, 0x02}, 4) == 2);    // 513: too big
    CHECK(link_call((const uint8_t[]){0x07, 0xfb, 0x00, 0x00}, 4) == 2);    // 0
    CHECK(sw.phase == ROMSWITCH_IDLE);
    CHECK(link_call((const uint8_t[]){0x07, 0xfb, 0x10, 0x00}, 4) == 0);    // 16 KB each way
    CHECK(sw.phase == ROMSWITCH_TRAP && sw.net_kb == 16);
    CHECK(link_call((const uint8_t[]){0x07, 0xfb}, 2) == 7);                // busy meanwhile
    CHECK(link_call((const uint8_t[]){0x01}, 1) == 0 && lb.tx[4 + 5] == ROMSWITCH_TRAP);   // HELLO: the phase
    CHECK(catch_cpu(0x2000));
    CHECK(link_call((const uint8_t[]){0x01}, 1) == 0 && lb.tx[4 + 5] == ROMSWITCH_NET);
    cpu_t c = {.corrupt_chunk = -1};
    program(&c);
    CHECK(final_loop() && snap.result == 'P' && snap.s_words == 16 * 512 && snap.chunks == 8 && serving(0));
    CHECK(link_call((const uint8_t[]){0x07, 0xfb}, 2) == 0 && sw.net_kb == NS_KB_DEFAULT);   // left out: 64
    // 512 (0x0200, little-endian as every link field) end to end, the link answering between and after
    setup(11);
    link_init(&lb, &sw);
    CHECK(link_call((const uint8_t[]){0x07, 0xfb, 0x00, 0x02}, 4) == 0 && sw.net_kb == 512);
    CHECK(catch_cpu(0x3000));
    c = (cpu_t){.corrupt_chunk = -1};
    program(&c);
    CHECK(link_call((const uint8_t[]){0x06}, 1) == 0);   // LOG: (what it has so far)
    CHECK(final_loop() && snap.result == 'P' && snap.s_words == 512 * 512 && snap.ok == snap.s_words && snap.chunks == 256);
    CHECK(serving(0) && link_call((const uint8_t[]){0x01}, 1) == 0 && lb.tx[4 + 5] == ROMSWITCH_IDLE);
    // a 32-bit pair: bad arguments
    setup(10);
    link_init(&lb, &sw);
    rom_role_set(ROM_ROLE_32_LO);
    CHECK(link_call((const uint8_t[]){0x07, 0xfb}, 2) == 2 && sw.phase == ROMSWITCH_IDLE);
    rom_role_set(ROM_ROLE_16);
}

// ---- the send's check alone (netspike_read against streams of reads)

static netspike_t chk;

// A run of kb KB: started, logging, START; then the caller's stream; finish() ends it.
static void chk_start(uint32_t kb) {
    netspike_start(&chk, kb, 0, 0, 0);
    netspike_logging(&chk);
    netspike_read(&chk, SAY(NS_SAY_START), 10);
    CHECK(chk.phase == NSP_SEND && netspike_timed(&chk));
}
static void chk_word(uint16_t v) { netspike_read(&chk, NS_WIN_IDX + v, 20); }
static void chk_end(void) {
    netspike_read(&chk, SAY(NS_SAY_END), 30);
    CHECK(chk.phase == NSP_SENT && !netspike_timed(&chk));
}
static uint32_t errors(void) { return chk.dropped + chk.dups + chk.reordered + chk.bad + chk.extra + chk.lost; }

// The pattern's words 0..n-1, with what the caller does to word i: 'd' drop, '2' twice, 's' swapped with the next,
// 'x' damaged, 'f' a fetch in front, or ' '.
static void stream(uint32_t n, uint32_t at, char what) {
    uint16_t v = NS_SEED_TX;
    for (uint32_t i = 0; i < n; i++) {
        uint16_t next = ns_lfsr(v);
        if (i == at && what == 'd') { v = next; continue; }
        if (i == at && what == 's') { chk_word(next); chk_word(v); v = ns_lfsr(next); i++; continue; }
        if (what == 'f') netspike_read(&chk, BANNER_BLOCK / 2 + i % 100, 20);   // fetches everywhere
        chk_word(i == at && what == 'x' ? (uint16_t)(v ^ 0x8000) : v);
        if (i == at && what == '2') chk_word(v);
        v = next;
    }
}

static void t_log_word_layout(void) {   // rom_log's word: the count in 31..20, /OE in 0, GP17 in 1, A0-A17 in 19..2
    uint32_t a = 0xabcu << 20 | 0x1abcdu << 2 | 2u, b = 0xabbu << 20 | 0x10002u << 2, c = 0xab8u << 20;
    CHECK(ROM_BUS_LOG_IDX(a) == 0x1abcd && ROM_BUS_LOG_IDX(b) == 0x10002 && ROM_BUS_LOG_COUNT(a) == 0xabc);
    CHECK(ROM_BUS_LOG_GAP(a, b) == 0 && ROM_BUS_LOG_GAP(b, c) == 2);
    CHECK(ROM_BUS_LOG_GAP(0u << 20, 0xfffu << 20) == 0);   // (the count wraps)
    CHECK(NS_WIN_IDX + 0xffff < ROM_BUS_LOG_HALF && NS_SAY_IDX + 8 < ROM_BUS_LOG_HALF && NS_RX_IDX + NS_RX_WORDS < ROM_BUS_LOG_HALF);
    CHECK(BANNER_BLOCK / 2 >= ROM_BUS_LOG_HALF && BANNER_MAGIC / 2 >= ROM_BUS_LOG_HALF);
}

static void t_check_clean_and_fetches(void) {
    chk_start(2);
    stream(1024, ~0u, 'f');
    chk_end();
    CHECK(chk.ok == 1024 && errors() == 0 && chk.fetches == 1024 && chk.data == 1024);
}

static void t_check_drop(void) {
    chk_start(2);
    stream(1024, 500, 'd');
    chk_end();
    CHECK(chk.dropped == 1 && chk.ok == 1023 && errors() == 1);
    chk_start(2);   // the last word dropped: missing at the end
    stream(1024, 1023, 'd');
    chk_end();
    CHECK(chk.dropped == 1 && errors() == 1);
    chk_start(2);   // the first
    stream(1024, 0, 'd');
    chk_end();
    CHECK(chk.dropped == 1 && chk.ok == 1023 && errors() == 1);
}

static void t_check_duplicate(void) {
    chk_start(2);
    stream(1024, 300, '2');
    chk_end();
    CHECK(chk.dups == 1 && chk.ok == 1024 && errors() == 1);
}

static void t_check_reorder(void) {
    chk_start(2);
    stream(1024, 700, 's');
    chk_end();
    CHECK(chk.reordered == 1 && chk.dropped == 0 && chk.ok == 1023 && errors() == 1);
}

static void t_check_damaged(void) {
    chk_start(2);
    stream(1024, 10, 'x');
    chk_end();
    CHECK(chk.bad == 1 && chk.ok == 1023 && errors() == 1);
}

static void t_check_run_lost_and_extra(void) {
    // a run of 100 words lost: all dropped, and the check picks up after them
    chk_start(2);
    uint16_t v = NS_SEED_TX;
    for (uint32_t i = 0; i < 1024; i++, v = ns_lfsr(v))
        if (i < 400 || i >= 500) chk_word(v);
    chk_end();
    CHECK(chk.dropped == 100 && chk.ok == 924 && chk.bad == 0 && errors() == 100);
    // words beyond the count: extra
    chk_start(2);
    v = NS_SEED_TX;
    for (uint32_t i = 0; i < 1030; i++, v = ns_lfsr(v)) chk_word(v);
    chk_end();
    CHECK(chk.extra == 6 && errors() == 6);
    // what the log lost while the send ran counts; outside it, not
    chk_start(2);
    stream(1024, ~0u, ' ');
    netspike_lost(&chk, 3);
    chk_end();
    netspike_lost(&chk, 5);
    CHECK(chk.lost == 3 && errors() == 3);
}

static void t_check_before_start_and_stray(void) {
    netspike_start(&chk, 2, 0, 0, 0);
    netspike_read(&chk, SAY(NS_SAY_START), 1);   // no ACK yet: the send can't have started
    CHECK(chk.phase == NSP_HELLO);
    chk_word(NS_SEED_TX);   // a window read outside the send
    CHECK(chk.stray == 1 && chk.data == 0);
    netspike_logging(&chk);
    netspike_read(&chk, SAY(NS_SAY_START), 2);
    stream(1024, ~0u, ' ');
    chk_end();
    CHECK(errors() == 0 && chk.ok == 1024);
    // a request with the wrong parity puts nothing in; the right one chunk 0, then chunk 1 only for an odd one
    netspike_read(&chk, SAY(NS_SAY_REQ + 1), 40);
    CHECK(chk.filled == 0);
    netspike_read(&chk, SAY(NS_SAY_REQ), 41);
    netspike_read(&chk, SAY(NS_SAY_REQ), 42);   // (seen again)
    CHECK(chk.filled == 1 && chk.phase == NSP_RECV);
    netspike_read(&chk, SAY(NS_SAY_REQ + 1), 43);
    CHECK(chk.filled == 1);   // kb 2: one chunk only
}

static void t_check_fail_values_after_a_loss(void) {
    chk_start(2);
    stream(1024, ~0u, ' ');
    chk_end();
    netspike_read(&chk, SAY(NS_SAY_REQ), 50);
    netspike_read(&chk, SAY(NS_SAY_FAIL), 51);
    CHECK(chk.phase == NSP_RESULT);
    chk_word(0);            // the chunk
    netspike_lost(&chk, 1);  // the word in it lost: this turn's values are no good
    chk_word(0x1234);       // got
    chk_word(0x1334);       // want
    CHECK(chk.phase == NSP_RESULT && chk.result == 0);
    netspike_read(&chk, SAY(NS_SAY_FAIL), 52);   // the next turn, whole
    chk_word(0); chk_word(9); chk_word(0x1234); chk_word(0x1334);
    CHECK(chk.result == 'F' && chk.phase == NSP_DONE && chk.f[0] == 0 && chk.f[1] == 9 && chk.f[2] == 0x1234 &&
          chk.f[3] == 0x1334);
}

int main(void) {
    static const harness_test_t tests[] = {
        {"spike: the trap's catch puts the program in; its state in the table's scratch", t_install},
        {"spike: a clean run, 64 KB each way: no errors, every fetch filtered, the image whole again", t_clean_run},
        {"spike: 128, 256 and 512 KB each way, end to end", t_big_runs},
        {"spike: the receive window filled with the pattern, restored byte for byte from flash", t_window_restored_byte_for_byte},
        {"spike: a receive word wrong: FAIL with the chunk, the word, got and want", t_receive_fail_reported},
        {"spike: a send word the log lost: dropped, counted", t_send_drop_counted},
        {"spike: refused for kb out of range, on a 32-bit pair, while switching", t_refused},
        {"spike: a reset while it runs: aborted, the program leaves, the image back", t_reset_while_it_runs},
        {"spike: the program lost: handed back after NS_IDLE_US", t_lost_program_handed_back},
        {"spike: the link's RESTART 0xfb [kb]: arguments, BUSY, HELLO's phase 7, a 32-bit pair refused", t_link_restart_0xfb},
        {"log: the word's layout, the count's gaps; the windows logged, the program not", t_log_word_layout},
        {"check: a clean stream, the fetches between dropped", t_check_clean_and_fetches},
        {"check: a dropped word (first, middle, last)", t_check_drop},
        {"check: a duplicated word", t_check_duplicate},
        {"check: two words swapped: reordered, not dropped", t_check_reorder},
        {"check: a damaged word: bad", t_check_damaged},
        {"check: a run lost, words past the count, the log's own losses", t_check_run_lost_and_extra},
        {"check: before the start, stray window reads, the receive's request parity", t_check_before_start_and_stray},
        {"check: FAIL's values taken again after a loss in them", t_check_fail_values_after_a_loss},
    };
    return run_tests(tests, sizeof tests / sizeof tests[0]);
}
