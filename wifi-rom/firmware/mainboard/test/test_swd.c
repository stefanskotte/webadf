// Host tests for the adapter rescue over SWD: the wire (swd_wire.c) against a clock-level fake SWD target (dormant
// state, line reset, multidrop TARGETSEL, ack / parity / turnaround, WAIT, FAULT, posted AP reads, TAR wrapping at
// 1 KB), the RP2350 layer (swd_rp2350.c) and the install (adapter_rescue.c) against a model of the chip behind it
// (the debug registers, the boot ROM's table and its flash functions, run when the core is let go at the batch stub),
// and the automatic rescue's gate. Run: make -C wifi-rom/firmware/mainboard/test
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "adapter_rescue.h"
#include "swd_rp2350.h"
#include "swd_wire.h"

static int failures, checks;
#define CHECK(c) do { checks++; if (!(c)) { printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

// ================================================================= the chip behind the AP

#define FLASH_BYTES (1u << 20)
#define FN_IF 0x1001u
#define FN_EX 0x1011u
#define FN_RE 0x1021u
#define FN_RP 0x1031u
#define FN_FC 0x1041u
#define FN_SR 0x1051u
#define FN_RA 0x1061u
#define FN_RV 0x7001u   // a RISC-V entry the walk must skip
#define TABLE 0x7E00u

typedef struct {
    uint8_t rom[0x8000];
    uint8_t scratch[0x2000];            // 0x20080000..0x20082000
    uint8_t flash[FLASH_BYTES];
    uint32_t regs[32];
    bool halted, debugen, maskints;
    uint32_t dscsr, sau, mpu, accessctrl_lock;
    bool accessctrl_reset, watchdog_off, rcp_done, connected, xip_exited, flushed;
    int calls[8];                       // per function: IF EX RE RP FC SR RA
    int protect_violations, misaligned;
    bool hang;                          // a let-go core never halts again (a lockup)
    bool hide_halt;                     // DHCSR never shows S_HALT (the halt lands; its poll times out)
    bool regrdy_stuck;                  // DHCSR never shows S_REGRDY (a register transfer never completes)
    int delay_polls;                    // a let-go core halts at its BKPT only after this many DHCSR reads
    int busy;                           // ... the reads still to come for the run under way
    char log[512];
} chip_t;
static chip_t *C;

static void wr16(uint8_t *m, uint32_t a, uint16_t v) { m[a] = (uint8_t)v; m[a + 1] = (uint8_t)(v >> 8); }
static void wr32(uint8_t *m, uint32_t a, uint32_t v) { for (int i = 0; i < 4; i++) m[a + i] = (uint8_t)(v >> (8 * i)); }
static uint32_t rd32m(const uint8_t *m, uint32_t a) {
    return (uint32_t)m[a] | (uint32_t)m[a + 1] << 8 | (uint32_t)m[a + 2] << 16 | (uint32_t)m[a + 3] << 24;
}

static void chip_init(chip_t *c) {
    memset(c, 0, sizeof *c);
    wr32(c->rom, 0x10, 0x0102754Du);   // 'M' 'u' 2, version
    wr16(c->rom, 0x14, TABLE);
    uint32_t p = TABLE;
#define ENTRY(a, b, flags) (wr16(c->rom, p, RP_TAG(a, b)), wr16(c->rom, p + 2, flags), p += 4)
    ENTRY('Z', 'Z', 0x04); wr16(c->rom, p, 0x2222); p += 2;                           // another function first
    ENTRY('I', 'F', 0x04); wr16(c->rom, p, FN_IF); p += 2;
    ENTRY('E', 'X', 0x05); wr16(c->rom, p, FN_RV); wr16(c->rom, p + 2, FN_EX); p += 4;   // RISC-V first, then Arm Secure
    ENTRY('R', 'E', 0x14); wr16(c->rom, p, FN_RE); wr16(c->rom, p + 2, 0x3333); p += 4; // Arm Secure, then Non-secure
    ENTRY('R', 'P', 0x15); wr16(c->rom, p, FN_RV); wr16(c->rom, p + 2, FN_RP); wr16(c->rom, p + 4, 0x3333); p += 6;
    ENTRY('F', 'C', 0x04); wr16(c->rom, p, FN_FC); p += 2;
    ENTRY('D', 'X', 0x40); wr16(c->rom, p, 0x4444); p += 2;                           // data, not a function
    ENTRY('S', 'R', 0x04); wr16(c->rom, p, FN_SR); p += 2;
    ENTRY('R', 'A', 0x04); wr16(c->rom, p, FN_RA); p += 2;
    wr16(c->rom, p, 0);
#undef ENTRY
    memset(c->flash, 0xFF, sizeof c->flash);
}

static void logf_(const char *s) { strncat(C->log, s, sizeof C->log - strlen(C->log) - 1); }

static void rom_call(uint32_t pc, const uint32_t *a) {
    chip_t *c = C;
    if (!c->rcp_done) { c->hang = true; return; }   // the ROM's functions fault without the RCP
    switch (pc) {
    case FN_SR: c->calls[5]++; logf_("SR "); break;
    case FN_IF: c->calls[0]++; c->connected = true; logf_("IF "); break;
    case FN_EX: c->calls[1]++; if (!c->connected) c->hang = true; c->xip_exited = true; logf_("EX "); break;
    case FN_RE: {
        c->calls[2]++; logf_("RE ");
        if (!c->xip_exited) { c->hang = true; return; }
        if (a[0] % 4096 || a[1] % 4096 || a[2] != 65536 || a[3] != 0xD8) { c->misaligned++; return; }
        if (a[0] + a[1] > ADAPTER_PROTECT) c->protect_violations++;
        memset(c->flash + a[0], 0xFF, a[1]);
        break;
    }
    case FN_RP: {
        c->calls[3]++; logf_("RP ");
        if (!c->xip_exited) { c->hang = true; return; }
        if (a[0] % 256 || a[2] % 256 || a[1] < 0x20080000u || a[1] + a[2] > 0x20082000u) { c->misaligned++; return; }
        if (a[0] + a[2] > ADAPTER_PROTECT) c->protect_violations++;
        for (uint32_t i = 0; i < a[2]; i++) c->flash[a[0] + i] &= c->scratch[a[1] - 0x20080000u + i];
        break;
    }
    case FN_FC: c->calls[4]++; c->flushed = true; logf_("FC "); break;
    case FN_RA: c->calls[6]++; logf_("RA "); break;
    default: c->hang = true;
    }
}

// The core let go at PC: the RCP stub or the batch stub, by their first bytes.
static void chip_run(void) {
    chip_t *c = C;
    const uint32_t pc = c->regs[15];
    if (c->hang || pc != RP_ALGO) { c->hang = true; return; }
    const uint8_t *code = c->scratch;
    if (!c->maskints || (c->regs[16] & 0x01000000u) == 0) { c->hang = true; return; }
    if (code[0] == 0x06 && code[1] == 0x48) {           // rcp_init: needs Secure and ACCESSCTRL reset
        if (!(c->dscsr & (1u << 16)) || !c->accessctrl_reset) { c->hang = true; return; }
        c->rcp_done = true;
        logf_("RCP ");
        c->regs[15] = RP_ALGO + 24;
    } else if (code[0] == 0x07 && code[1] == 0xa7) {    // the batch stub: records after its 32 bytes
        uint32_t r = 32;
        for (;;) {
            const uint32_t fn = rd32m(code, r);
            if (!fn) break;
            uint32_t a[4];
            for (int i = 0; i < 4; i++) a[i] = rd32m(code, r + 8 + 4u * (uint32_t)i);
            rom_call(fn, a);
            if (c->hang) return;
            r += 24;
        }
        c->regs[15] = RP_ALGO + 30;
    } else {
        c->hang = true;
        return;
    }
    if (c->delay_polls) c->busy = c->delay_polls;   // (its effects are in; the core shows as running a while)
    else c->halted = true;
}

static bool mem_read(uint32_t a, uint32_t *v) {
    chip_t *c = C;
    if (a < 0x8000u) { *v = rd32m(c->rom, a); return true; }
    if (a >= 0x20080000u && a < 0x20082000u) { *v = rd32m(c->scratch, a - 0x20080000u); return true; }
    if (a >= RP_XIP_RAW && a < RP_XIP_RAW + FLASH_BYTES) { *v = rd32m(c->flash, a - RP_XIP_RAW); return true; }
    switch (a) {
    case 0x40000000u: *v = 0x20004927u; return true;
    case 0x40060000u: *v = c->accessctrl_lock; return true;
    case 0xE000EDF0u:
        if (c->busy && --c->busy == 0) c->halted = true;
        *v = (c->halted && !c->hide_halt ? 1u << 17 : 0) | (c->regrdy_stuck ? 0 : 1u << 16) | (c->debugen ? 1u : 0);
        return true;
    case 0xE000EDF8u: *v = c->regs[31]; return true;
    case 0xE000EE08u: *v = c->dscsr; return true;
    case 0xE000EDD0u: *v = c->sau; return true;
    case 0xE000ED94u: *v = c->mpu; return true;
    }
    *v = 0;
    return true;
}

static void mem_write(uint32_t a, uint32_t v) {
    chip_t *c = C;
    if (a >= 0x20080000u && a < 0x20082000u) { wr32(c->scratch, a - 0x20080000u, v); return; }
    switch (a) {
    case 0xE000EDF0u:
        if ((v & 0xFFFF0000u) != 0xA05F0000u) return;
        c->debugen = v & 1u;
        if (c->halted) c->maskints = (v & 8u) != 0;
        if (c->debugen && (v & 2u)) c->halted = true;
        else if (c->halted && c->debugen && !(v & 2u)) { c->halted = false; chip_run(); }
        else if (!c->debugen) c->halted = false;
        return;
    case 0xE000EDF8u: c->regs[31] = v; return;
    case 0xE000EDF4u:
        if (!c->halted) return;
        if (v & (1u << 16)) c->regs[v & 0x1Fu] = c->regs[31];
        else c->regs[31] = c->regs[v & 0x1Fu];
        return;
    case 0xE000EE08u: c->dscsr = v; return;
    case 0xE000EDD0u: c->sau = v; return;
    case 0xE000ED94u: c->mpu = v; return;
    case 0x40060008u: if (v == 0xACCE0001u) c->accessctrl_reset = true; return;
    case 0x400DB000u: if (v & (1u << 30)) c->watchdog_off = true; return;
    }
}

// ================================================================= the SWD target, clock by clock

enum { S_DORMANT, S_RESET, S_IDLE, S_REQ, S_TS_SKIP, S_TS_DATA, S_TRN1, S_ACK, S_RDATA, S_TRN2, S_WDATA, S_TRN_END };

typedef struct {
    int st;
    bool multidrop, selected, first_after_reset;
    uint32_t targetsel_id;
    uint8_t hist[160];      // the host's last bits (dormant only)
    int nhist;
    int ones;
    uint32_t req, nbits;
    uint64_t data;
    int ack;                // 1 ok, 2 wait, 4 fault, 0 none
    uint32_t out_word;
    bool ap, rnw;
    uint8_t a;
    // registers
    uint32_t select, select1, ctrl, rdbuff, csw, tar;
    bool sticky;
    // faults to inject
    int wait_next, fault_next, bad_parity_next;
    // what the host did wrong
    int contention, host_parity_errors, bad_requests;
    int targetsel_seen, aborts;
} tgt_t;
static tgt_t T;
static uint64_t cycles;

static uint8_t EXPECT_WAKE[140];
static void expect_init(void) {
    static const uint8_t alert[16] = {0x92, 0xf3, 0x09, 0x62, 0x95, 0x2d, 0x85, 0x86,
                                      0xe9, 0xaf, 0xdd, 0xe3, 0xa2, 0x0e, 0xbc, 0x19};
    int k = 0;
    for (int i = 0; i < 16; i++) for (int b = 0; b < 8; b++) EXPECT_WAKE[k++] = (alert[i] >> b) & 1;
    for (int i = 0; i < 4; i++) EXPECT_WAKE[k++] = 0;
    for (int b = 0; b < 8; b++) EXPECT_WAKE[k++] = (0x1A >> b) & 1;
}

static void tgt_init(bool dormant, bool multidrop) {
    memset(&T, 0, sizeof T);
    T.st = dormant ? S_DORMANT : S_RESET;
    T.multidrop = multidrop;
    T.targetsel_id = RP_TARGETSEL;
}

static uint32_t par(uint64_t v, int n) { uint32_t p = 0; for (int i = 0; i < n; i++) p ^= (uint32_t)(v >> i) & 1u; return p; }

static uint32_t dp_read(uint8_t a) {
    switch (a) {
    case 0x0: return RP_DPIDR;
    case 0x4: {
        if ((T.select & 0xF) == 5) return T.select1;
        uint32_t c = T.ctrl;
        if (c & 0x10000000u) c |= 0x20000000u;
        if (c & 0x40000000u) c |= 0x80000000u;
        return c | (T.sticky ? 0x20u : 0);
    }
    case 0xC: return T.rdbuff;
    }
    return 0;
}

static void dp_write(uint8_t a, uint32_t v) {
    switch (a) {
    case 0x0: T.aborts++; if (v & 0x4u) T.sticky = false; break;
    case 0x4: if ((T.select & 0xF) == 5) T.select1 = v; else T.ctrl = v; break;
    case 0x8: T.select = v; break;
    }
}

static uint32_t ap_addr(void) { return (T.select & ~0xFu) | T.a; }

static uint32_t tar_next(uint32_t t) { return (t & ~0x3FFu) | ((t + 4u) & 0x3FFu); }   // the 1 KB wrap

static uint32_t ap_read(void) {
    const uint32_t a = ap_addr();
    uint32_t v = 0;
    if (a == 0x2D00) v = T.csw;
    else if (a == 0x2D04) v = T.tar;
    else if (a == 0x2D0C) { mem_read(T.tar, &v); T.tar = tar_next(T.tar); }
    const uint32_t prev = T.rdbuff;
    T.rdbuff = v;
    return prev;   // posted
}

static void ap_write(uint32_t v) {
    const uint32_t a = ap_addr();
    if (a == 0x2D00) T.csw = v;
    else if (a == 0x2D04) T.tar = v;
    else if (a == 0x2D0C) { mem_write(T.tar, v); T.tar = tar_next(T.tar); }
}

// One SWCLK cycle: h the host's bit (-1: released). Returns what the line reads (the target's bit, or 1 undriven).
static int clk(int h) {
    if (h == 1) { if (++T.ones >= 50 && T.st != S_DORMANT) T.st = S_RESET; }
    else if (h == 0) T.ones = 0;
    switch (T.st) {
    case S_DORMANT:
        if (h < 0) return 1;
        memmove(T.hist, T.hist + 1, sizeof T.hist - 1);
        T.hist[sizeof T.hist - 1] = (uint8_t)h;
        if (++T.nhist >= 140 && !memcmp(T.hist + sizeof T.hist - 140, EXPECT_WAKE, 140)) { T.st = S_RESET; T.ones = 0; }
        return 1;
    case S_RESET:
        if (h == 0) { T.st = S_IDLE; T.selected = true; T.first_after_reset = true; }
        return 1;
    case S_IDLE:
        if (h == 1) { T.st = S_REQ; T.req = 1; T.nbits = 1; }
        return 1;
    case S_REQ: {
        if (h < 0) { T.contention++; T.st = S_IDLE; return 1; }
        T.req |= (uint32_t)h << T.nbits;
        if (++T.nbits < 8) return 1;
        const uint32_t r = T.req;
        T.ap = r >> 1 & 1;
        T.rnw = r >> 2 & 1;
        T.a = (uint8_t)(((r >> 3) & 1) << 2 | ((r >> 4) & 1) << 3);
        const bool ok = (r & 1) && !((r >> 6) & 1) && ((r >> 7) & 1) && par(r >> 1, 4) == ((r >> 5) & 1);
        // (all ones: the start of a line reset, which a real target takes the same way until the 50th)
        if (!ok) { if (r != 0xFF) T.bad_requests++; T.st = S_IDLE; return 1; }
        const bool targetsel = !T.ap && !T.rnw && T.a == 0xC;
        const bool first = T.first_after_reset;
        T.first_after_reset = false;
        if (targetsel) {
            T.targetsel_seen++;
            T.st = S_TS_SKIP;
            T.nbits = 0;
            return 1;
        }
        if (T.multidrop && !T.selected) { T.st = S_IDLE; return 1; }
        (void)first;
        T.st = S_TRN1;
        return 1;
    }
    case S_TS_SKIP:
        if (h >= 0) T.contention++;
        if (++T.nbits == 5) { T.st = S_TS_DATA; T.nbits = 0; T.data = 0; }
        return 1;
    case S_TS_DATA:
        if (h < 0) { T.contention++; h = 1; }
        T.data |= (uint64_t)h << T.nbits;
        if (++T.nbits == 33) {
            const uint32_t v = (uint32_t)T.data;
            T.selected = T.multidrop ? (v == T.targetsel_id && par(v, 32) == (uint32_t)(T.data >> 32)) : true;
            T.st = S_IDLE;
        }
        return 1;
    case S_TRN1:
        if (h >= 0) T.contention++;
        // the answer to this request
        if (T.fault_next > 0) { T.fault_next--; T.ack = 4; T.sticky = true; }
        else if (T.sticky && T.ap) T.ack = 4;
        else if (T.wait_next > 0 && T.ap) { T.wait_next--; T.ack = 2; }
        else T.ack = 1;
        if (T.ack == 1 && T.rnw) {
            T.out_word = T.ap ? ap_read() : dp_read(T.a);
            T.data = T.out_word | (uint64_t)par(T.out_word, 32) << 32;
            if (T.bad_parity_next > 0) { T.bad_parity_next--; T.data ^= 1ull << 32; }
        }
        T.st = S_ACK;
        T.nbits = 0;
        return 1;
    case S_ACK: {
        if (h >= 0) T.contention++;
        const int bit = (T.ack >> T.nbits) & 1;
        if (++T.nbits == 3) {
            T.nbits = 0;
            if (T.ack != 1) T.st = S_TRN_END;
            else if (T.rnw) T.st = S_RDATA;
            else { T.st = S_TRN2; }
        }
        return bit;
    }
    case S_RDATA: {
        if (h >= 0) T.contention++;
        const int bit = (int)((T.data >> T.nbits) & 1);
        if (++T.nbits == 33) T.st = S_TRN_END;
        return bit;
    }
    case S_TRN2:   // a write's turnaround, then the host's data
        if (h >= 0) T.contention++;
        T.st = S_WDATA;
        T.nbits = 0;
        T.data = 0;
        return 1;
    case S_WDATA:
        if (h < 0) { T.contention++; h = 1; }
        T.data |= (uint64_t)h << T.nbits;
        if (++T.nbits == 33) {
            const uint32_t v = (uint32_t)T.data;
            if (par(v, 32) != (uint32_t)(T.data >> 32)) { T.host_parity_errors++; T.sticky = true; }
            else if (T.ap) ap_write(v);
            else dp_write(T.a, v);
            T.st = S_IDLE;
        }
        return 1;
    case S_TRN_END:
        if (h >= 0) T.contention++;
        T.st = S_IDLE;
        return 1;
    }
    return 1;
}

// swd_io_t over clk(): the host drives or releases SWDIO as the protocol layer says.
static bool host_drives = true;

static void io_out(void *ctx, uint32_t v, int n) {
    (void)ctx;
    for (int i = 0; i < n; i++) { cycles++; if (!host_drives) T.contention += 0; clk((int)((v >> i) & 1u)); }
}
static uint32_t io_in(void *ctx, int n) {
    (void)ctx;
    uint32_t v = 0;
    for (int i = 0; i < n; i++) { cycles++; v |= (uint32_t)(clk(-1) & 1) << i; }
    return v;
}
static void io_turn(void *ctx, bool host_after) {
    (void)ctx;
    cycles++;
    clk(-1);
    host_drives = host_after;
}
static const swd_io_t IO = {io_out, io_in, io_turn, NULL};

static uint32_t fake_ms;
static uint32_t now_ms(void *ctx) { (void)ctx; return fake_ms++; }
static int ticks;
static void tick(void *ctx) { (void)ctx; ticks++; }

// ================================================================= the wire

static void wire_wakes_a_dormant_target_and_selects_it(void) {
    tgt_init(true, true);
    swd_t s;
    swd_init(&s, &IO, RP_AP_CORE0);
    uint32_t id = 0;
    CHECK(swd_connect(&s, RP_TARGETSEL, &id) == SWD_E_PROTOCOL);   // dormant: nothing answers a line reset alone
    swd_wakeup(&s);
    CHECK(swd_connect(&s, RP_TARGETSEL, &id) == SWD_OK);
    CHECK(id == RP_DPIDR);
    CHECK(T.targetsel_seen >= 1 && T.selected);
    CHECK(T.select1 == 0 && T.select == 0);   // DPv3: SELECT1 cleared, SELECT 0
    CHECK(T.contention == 0 && T.bad_requests == 0 && T.host_parity_errors == 0);
    if (T.contention || T.bad_requests) printf("  contention %d bad %d\n", T.contention, T.bad_requests);
}

static void wire_a_wrong_targetsel_gets_no_answer(void) {
    tgt_init(false, true);
    swd_t s;
    swd_init(&s, &IO, RP_AP_CORE0);
    uint32_t id = 0;
    CHECK(swd_connect(&s, 0x01040927u, &id) == SWD_E_PROTOCOL);   // instance 1: another chip on the wire
    CHECK(swd_connect(&s, RP_TARGETSEL, &id) == SWD_OK && id == RP_DPIDR);
    CHECK(T.contention == 0);
}

static void wire_power_up_and_registers(void) {
    tgt_init(false, false);
    swd_t s;
    swd_init(&s, &IO, RP_AP_CORE0);
    CHECK(swd_connect(&s, 0, NULL) == SWD_OK);
    CHECK(swd_power_up(&s, 10) == SWD_OK);
    CHECK((T.ctrl & SWD_CTRL_PWRUPREQ) == SWD_CTRL_PWRUPREQ);
    CHECK(swd_mem_write_csw(&s) == SWD_OK && T.csw == SWD_CSW_WORD);
    CHECK((T.select & ~0xFu) == 0x2D00u);   // ADIv6: the AP's base + 0xD00
    uint32_t v = 0;
    CHECK(swd_ap_read(&s, SWD_AP_CSW, &v) == SWD_OK && v == SWD_CSW_WORD);   // posted: RDBUFF gives the real answer
    CHECK(T.contention == 0 && T.host_parity_errors == 0);
}

static chip_t *chip_new(void) {
    chip_t *c = calloc(1, sizeof *c);
    chip_init(c);
    C = c;
    return c;
}

static void wire_blocks_cross_1k_boundaries(void) {
    chip_t *c = chip_new();
    tgt_init(false, false);
    swd_t s;
    swd_init(&s, &IO, RP_AP_CORE0);
    CHECK(swd_connect(&s, 0, NULL) == SWD_OK && swd_mem_write_csw(&s) == SWD_OK);
    uint32_t w[300], r[300];
    for (int i = 0; i < 300; i++) w[i] = 0xA5000000u + (uint32_t)i;
    const uint32_t at = 0x20080000u + 0x3C0u;   // 16 words to the first boundary, then 1 KB, then the rest
    CHECK(swd_mem_write_block(&s, at, w, 300) == SWD_OK);
    for (int i = 0; i < 300; i++) CHECK(rd32m(c->scratch, 0x3C0u + 4u * (uint32_t)i) == w[i]);
    memset(r, 0, sizeof r);
    CHECK(swd_mem_read_block(&s, at, r, 300) == SWD_OK);
    CHECK(!memcmp(r, w, sizeof w));
    CHECK(swd_mem_read(&s, at + 4u * 299u, &r[0]) == SWD_OK && r[0] == w[299]);
    CHECK(T.contention == 0);
    free(c);
}

static void wire_wait_is_retried_then_given_up(void) {
    chip_t *c = chip_new();
    tgt_init(false, false);
    swd_t s;
    swd_init(&s, &IO, RP_AP_CORE0);
    CHECK(swd_connect(&s, 0, NULL) == SWD_OK && swd_mem_write_csw(&s) == SWD_OK);
    T.wait_next = 5;
    CHECK(swd_mem_write(&s, 0x20080010u, 0x12345678u) == SWD_OK);
    CHECK(s.waits == 5 && rd32m(c->scratch, 0x10) == 0x12345678u);
    T.wait_next = SWD_WAIT_RETRIES + 10;
    uint32_t v;
    CHECK(swd_mem_read(&s, 0x20080010u, &v) == SWD_E_WAIT);
    T.wait_next = 0;
    CHECK(swd_mem_read(&s, 0x20080010u, &v) == SWD_OK && v == 0x12345678u);   // the line still in step
    CHECK(T.contention == 0);
    free(c);
}

static void wire_fault_clears_the_sticky_error(void) {
    chip_t *c = chip_new();
    tgt_init(false, false);
    swd_t s;
    swd_init(&s, &IO, RP_AP_CORE0);
    CHECK(swd_connect(&s, 0, NULL) == SWD_OK && swd_mem_write_csw(&s) == SWD_OK);
    const int aborts = T.aborts;
    T.fault_next = 1;
    CHECK(swd_mem_write(&s, 0x20080020u, 1) == SWD_E_FAULT);
    CHECK(T.aborts == aborts + 1 && !T.sticky);   // ABORT with STKERRCLR went out
    CHECK(swd_mem_write(&s, 0x20080020u, 7) == SWD_OK && rd32m(c->scratch, 0x20) == 7);   // TAR written afresh
    CHECK(T.contention == 0);
    free(c);
}

static void wire_bad_parity_is_reported(void) {
    chip_t *c = chip_new();
    tgt_init(false, false);
    swd_t s;
    swd_init(&s, &IO, RP_AP_CORE0);
    CHECK(swd_connect(&s, 0, NULL) == SWD_OK);
    T.bad_parity_next = 1;
    uint32_t v = 0;
    CHECK(swd_dp_read(&s, SWD_DP_DPIDR, &v) == SWD_E_PARITY);
    CHECK(swd_dp_read(&s, SWD_DP_DPIDR, &v) == SWD_OK && v == RP_DPIDR);
    CHECK(T.contention == 0);
    free(c);
}

static void wire_no_target_is_a_protocol_error(void) {
    tgt_init(true, false);   // never woken: the line reads 1s (undriven, pulled up)
    swd_t s;
    swd_init(&s, &IO, RP_AP_CORE0);
    uint32_t v;
    CHECK(swd_dp_read(&s, SWD_DP_DPIDR, &v) == SWD_E_PROTOCOL);
}

// ================================================================= the RP2350 layer and the install

static uint8_t *make_image(uint32_t n, uint16_t flags, uint32_t *type_word) {
    uint8_t *img = malloc(n);
    for (uint32_t i = 0; i < n; i++) img[i] = (uint8_t)(i * 7u + 3u);
    const uint32_t b = 0x110;                       // the block, past a vector table
    wr32(img, b, 0xFFFFDED3u);
    wr32(img, b + 4, 0x42u | 1u << 8 | (uint32_t)flags << 16);   // IMAGE_TYPE, 1 word
    wr32(img, b + 8, 0x44u | 1u << 8);              // some other 1-word item
    wr32(img, b + 12, 0xFFu | 3u << 8);             // LAST (size of the items)
    wr32(img, b + 16, 0);                           // the link
    wr32(img, b + 20, 0xAB123579u);
    *type_word = b + 4;
    return img;
}

static void image_type_is_found(void) {
    uint32_t w;
    uint8_t *img = make_image(8192, 0x9021, &w);
    uint32_t off = 0;
    uint16_t fl = 0;
    CHECK(adapter_image_type(img, 8192, &off, &fl) && off == w && fl == 0x9021);
    wr32(img, 0x110 + 20, 0);   // the end marker gone: no block
    CHECK(!adapter_image_type(img, 8192, &off, &fl));
    free(img);
}

static void plan_keeps_off_the_store(void) {
    CHECK(adapter_rescue_plan_check(143000, 300) == NULL);
    CHECK(adapter_rescue_plan_check(ADAPTER_IMAGE_MAX, 4096) == NULL);
    CHECK(adapter_rescue_plan_check(ADAPTER_IMAGE_MAX + 1, 300) != NULL);
    CHECK(adapter_rescue_plan_check(1000, 4097) != NULL);
    CHECK(adapter_rescue_plan_check(0, 300) != NULL);
    CHECK(ADAPTER_SLOT_B + RP_FLASH_SECTOR <= ADAPTER_PROTECT);
}

static bool rd16_rom(void *ctx, uint32_t a, uint16_t *v) {
    const chip_t *c = ctx;
    *v = (uint16_t)(c->rom[a] | c->rom[a + 1] << 8);
    return true;
}

static void rom_table_walk(void) {
    chip_t *c = chip_new();
    CHECK(rp_rom_lookup(rd16_rom, c, TABLE, RP_TAG('I', 'F')) == FN_IF);
    CHECK(rp_rom_lookup(rd16_rom, c, TABLE, RP_TAG('E', 'X')) == FN_EX);   // past the RISC-V halfword
    CHECK(rp_rom_lookup(rd16_rom, c, TABLE, RP_TAG('R', 'E')) == FN_RE);   // the Secure one, not the Non-secure
    CHECK(rp_rom_lookup(rd16_rom, c, TABLE, RP_TAG('R', 'P')) == FN_RP);
    CHECK(rp_rom_lookup(rd16_rom, c, TABLE, RP_TAG('S', 'R')) == FN_SR);   // after a data entry
    CHECK(rp_rom_lookup(rd16_rom, c, TABLE, RP_TAG('D', 'X')) == 0);       // data, not an Arm function
    CHECK(rp_rom_lookup(rd16_rom, c, TABLE, RP_TAG('Q', 'Q')) == 0);
    free(c);
}

static int last_pct;
static void progress(void *ctx, int pct) { (void)ctx; CHECK(pct >= last_pct); last_pct = pct; }

static void install_writes_what_swd_sh_install_writes(void) {
    chip_t *c = chip_new();
    // An adapter with junk everywhere: an old table, old firmware in both slots, settings and images up top.
    for (uint32_t i = 0; i < FLASH_BYTES; i++) c->flash[i] = (uint8_t)(i * 13u + 1u);
    uint8_t store_before[FLASH_BYTES - ADAPTER_PROTECT];
    memcpy(store_before, c->flash + ADAPTER_PROTECT, sizeof store_before);
    uint8_t slot_b_rest[0x1000];
    memcpy(slot_b_rest, c->flash + ADAPTER_SLOT_B + 0x1000, sizeof slot_b_rest);
    tgt_init(true, true);
    uint32_t tw;
    const uint32_t n = 143013;   // not a page multiple: the tail padded
    uint8_t *img = make_image(n, 0x9021, &tw);
    uint8_t pt[300];
    for (int i = 0; i < 300; i++) pt[i] = (uint8_t)(0x40 + i);
    rp_t r;
    ticks = 0;
    CHECK(rp_attach(&r, &IO, tick, now_ms, NULL) == SWD_OK);
    CHECK((r.chip_id & RP_CHIP_ID_MASK) == RP_CHIP_ID_2350);
    last_pct = 0;
    const char *e = adapter_rescue_install(&r, img, n, tw, pt, sizeof pt, progress, NULL);
    CHECK(e == NULL);
    if (e) printf("  (%s) log: %s\n", e, c->log);
    CHECK(last_pct == 100);
    CHECK(c->watchdog_off && c->accessctrl_reset && (c->dscsr & (1u << 16)) && c->rcp_done);
    CHECK(c->protect_violations == 0 && c->misaligned == 0);
    CHECK(!memcmp(c->flash, pt, sizeof pt));
    for (uint32_t i = sizeof pt; i < 0x2000; i++) if (c->flash[i] != 0xFF) { CHECK(!"the table's sectors blank past it"); break; }
    // slot A: the image, TBYB cleared in its type word, nothing else changed
    uint8_t *want = malloc(n);
    memcpy(want, img, n);
    wr32(want, tw, rd32m(want, tw) & ~ADAPTER_TYPE_TBYB);
    CHECK(!memcmp(c->flash + ADAPTER_SLOT_A, want, n));
    CHECK((rd32m(c->flash + ADAPTER_SLOT_A, tw) >> 16) == (0x9021 & ~0x8000));
    for (uint32_t i = n; i < ((n + 4095u) & ~4095u); i++)
        if (c->flash[ADAPTER_SLOT_A + i] != 0xFF) { CHECK(!"slot A's last sector blank past the image"); break; }
    for (uint32_t i = 0; i < 0x1000; i++)
        if (c->flash[ADAPTER_SLOT_B + i] != 0xFF) { CHECK(!"slot B's first sector blank"); break; }
    CHECK(!memcmp(c->flash + ADAPTER_SLOT_B + 0x1000, slot_b_rest, sizeof slot_b_rest));   // only its first sector
    CHECK(!memcmp(c->flash + ADAPTER_PROTECT, store_before, sizeof store_before));          // the store untouched
    CHECK(strstr(c->log, "RCP SR IF EX RE") == c->log);   // the order the ROM needs
    CHECK(c->calls[4] >= 1 && c->calls[6] >= 1);           // flushed, address translation reset
    CHECK(ticks > 0);                                       // the caller's watchdog was fed
    CHECK(T.contention == 0 && T.host_parity_errors == 0 && T.bad_requests == 0);
    if (T.contention || T.bad_requests) printf("  contention %d bad %d\n", T.contention, T.bad_requests);
    printf("  (install: %llu SWD clock cycles, %d program calls)\n", (unsigned long long)cycles, c->calls[3]);
    rp_detach(&r);
    CHECK(!c->debugen);
    CHECK((T.ctrl & SWD_CTRL_PWRUPREQ) == 0);   // the debug domain's power requests let go (item 7)
    free(want);
    free(img);
    free(c);
}

static void install_refuses_an_image_that_is_not_tbyb(void) {
    chip_t *c = chip_new();
    tgt_init(false, false);
    uint32_t tw;
    uint8_t *img = make_image(5000, 0x1021, &tw);   // no TBYB flag: not the carried update build
    uint8_t pt[16] = {1};
    rp_t r;
    CHECK(rp_attach(&r, &IO, tick, now_ms, NULL) == SWD_OK);
    CHECK(adapter_rescue_install(&r, img, 5000, tw, pt, sizeof pt, NULL, NULL) != NULL);
    CHECK(adapter_rescue_install(&r, img, 5000, tw + 4, pt, sizeof pt, NULL, NULL) != NULL);
    CHECK(c->calls[2] == 0 && c->calls[3] == 0);   // nothing erased, nothing written
    free(img);
    free(c);
}

static void a_hung_core_times_out(void) {
    chip_t *c = chip_new();
    tgt_init(false, false);
    uint32_t tw;
    uint8_t *img = make_image(5000, 0x9021, &tw);
    uint8_t pt[16] = {1};
    rp_t r;
    CHECK(rp_attach(&r, &IO, tick, now_ms, NULL) == SWD_OK);
    c->hang = true;   // the core never comes back to its BKPT
    const uint32_t t0 = fake_ms;
    const char *e = adapter_rescue_install(&r, img, 5000, tw, pt, sizeof pt, NULL, NULL);
    CHECK(e != NULL && strstr(e, "RCP") != NULL);
    CHECK(fake_ms - t0 < 20000);   // bounded
    free(img);
    free(c);
}

static void blank_check(void) {
    chip_t *c = chip_new();
    tgt_init(false, false);
    rp_t r;
    bool blank = false;
    CHECK(rp_attach(&r, &IO, tick, now_ms, NULL) == SWD_OK);
    CHECK(adapter_rescue_blank(&r, &blank) == NULL && blank);
    free(c);
    c = chip_new();
    c->flash[ADAPTER_SLOT_A + 4095] = 0x00;   // slot A written, no table: an install cut before its table
    tgt_init(false, false);
    CHECK(rp_attach(&r, &IO, tick, now_ms, NULL) == SWD_OK);
    CHECK(adapter_rescue_blank(&r, &blank) == NULL && blank);
    CHECK(c->calls[2] == 0 && c->calls[3] == 0);   // a look erases and writes nothing
    free(c);
}

// The verdict (review 2026-12-02 item 3): an install cut short reads as needing the install; a working one, or
// anything at flash 0 that is not a table, never does.
static bool step_all(rescue_run_t *s, uint32_t max_steps);
static void table(chip_t *c, bool whole) {
    wr32(c->flash, 0, ADAPTER_BLOCK_START);
    wr32(c->flash, 4, 0x0000020Au);
    if (whole) wr32(c->flash, 40, ADAPTER_BLOCK_END);
}
static void slot_image(chip_t *c, uint32_t slot) {
    uint32_t tw;
    uint8_t *img = make_image(4096, 0x1021, &tw);
    memcpy(c->flash + slot, img, 4096);
    free(img);
}
static bool looks_blank(chip_t *c) {
    rp_t r;
    bool blank = false;
    tgt_init(false, false);
    CHECK(rp_attach(&r, &IO, tick, now_ms, NULL) == SWD_OK);
    CHECK(adapter_rescue_blank(&r, &blank) == NULL);
    CHECK(c->calls[2] == 0 && c->calls[3] == 0);
    return blank;
}
static void blank_check_reads_the_install(void) {
    CHECK(adapter_rescue_needed(false, false, false, false, false));   // never installed
    CHECK(adapter_rescue_needed(false, false, false, true, false));    // slot A in, no table: cut before the table
    CHECK(adapter_rescue_needed(true, true, false, true, false));      // a table cut short
    CHECK(adapter_rescue_needed(true, true, true, false, false));      // a table, no image in either slot
    CHECK(!adapter_rescue_needed(true, true, true, true, false));      // a working install (slot A)
    CHECK(!adapter_rescue_needed(true, true, true, false, true));      // ... or running from slot B
    CHECK(!adapter_rescue_needed(true, false, false, false, false));   // an unpartitioned image, something unknown
    chip_t *c = chip_new();
    slot_image(c, ADAPTER_SLOT_A);
    CHECK(looks_blank(c));                       // the install's first chunks in, cut before the table
    free(c);
    c = chip_new();
    slot_image(c, ADAPTER_SLOT_A);
    table(c, false);
    CHECK(looks_blank(c));                       // cut inside the table's write
    free(c);
    c = chip_new();
    table(c, true);
    CHECK(looks_blank(c));                       // a table, both slots empty
    free(c);
    c = chip_new();
    table(c, true);
    slot_image(c, ADAPTER_SLOT_A);
    CHECK(!looks_blank(c));                      // working
    free(c);
    c = chip_new();
    table(c, true);
    slot_image(c, ADAPTER_SLOT_B);
    c->flash[ADAPTER_SLOT_A] = 0x00;             // slot A's update cut (the link's), B running
    CHECK(!looks_blank(c));
    free(c);
    c = chip_new();
    slot_image(c, 0);                            // an old unpartitioned install: its image at flash 0
    CHECK(!looks_blank(c));
    free(c);
}

// An install cut after its first slot-A chunk (a power cut mid-rescue), then the automatic rescue at the next power-on:
// it finds the install cut short and installs it whole; once whole, the next look leaves it alone.
static void auto_finishes_a_cut_install(void) {
    uint32_t tw;
    uint8_t *img = make_image(20000, 0x9021, &tw);
    uint8_t pt[64];
    memset(pt, 0x11, sizeof pt);
    wr32(pt, 0, ADAPTER_BLOCK_START);
    wr32(pt, 60, ADAPTER_BLOCK_END);
    rp_t r;
    rescue_run_t s;
    chip_t *c = chip_new();
    tgt_init(false, false);
    adapter_rescue_begin(&s, &r, &IO, tick, now_ms, NULL, RESCUE_INSTALL, img, 20000, tw, pt, sizeof pt, NULL, NULL);
    uint32_t wait;
    for (int i = 0; i < 100000 && c->calls[3] < 1; i++) CHECK(!adapter_rescue_step(&s, &wait));
    CHECK(c->calls[3] == 1);   // one program call made: slot A's first chunk
    for (int i = 0; i < 4; i++) (void)adapter_rescue_step(&s, &wait);   // (and its call under way) -- then the power goes
    CHECK(c->flash[0] == 0xFF);                  // no table yet
    tgt_init(false, false);
    adapter_rescue_begin(&s, &r, &IO, tick, now_ms, NULL, RESCUE_AUTO, img, 20000, tw, pt, sizeof pt, NULL, NULL);
    CHECK(step_all(&s, 100000) && adapter_rescue_err(&s) == NULL);
    CHECK(!memcmp(c->flash, pt, sizeof pt));
    uint8_t *want = malloc(20000);
    memcpy(want, img, 20000);
    wr32(want, tw, rd32m(want, tw) & ~ADAPTER_TYPE_TBYB);
    CHECK(!memcmp(c->flash + ADAPTER_SLOT_A, want, 20000));
    const int programs = c->calls[3];
    tgt_init(false, false);
    adapter_rescue_begin(&s, &r, &IO, tick, now_ms, NULL, RESCUE_AUTO, img, 20000, tw, pt, sizeof pt, NULL, NULL);
    CHECK(step_all(&s, 100000));
    CHECK(adapter_rescue_err(&s) != NULL && !strcmp(adapter_rescue_err(&s), RESCUE_ERR_NOT_BLANK));
    CHECK(c->calls[3] == programs);              // a working install: nothing written
    free(want);
    free(img);
    free(c);
}

static void not_an_rp2350(void) {
    chip_t *c = chip_new();
    tgt_init(false, false);
    rp_t r;
    c->rom[0x10] = 0;   // (CHIP_ID is fine; the ROM is not one we know)
    CHECK(rp_attach(&r, &IO, tick, now_ms, NULL) == SWD_OK);
    CHECK(rp_halt(&r) == SWD_OK);
    CHECK(rp_flash_prepare(&r) == SWD_E_TARGET);
    free(c);
}


// ================================================================= the step machine (the board's poll loop steps it)

static void none_out(void *ctx, uint32_t v, int n) { (void)ctx; (void)v; cycles += (uint64_t)n; }
static uint32_t none_in(void *ctx, int n) { (void)ctx; cycles += (uint64_t)n; return n >= 32 ? 0xFFFFFFFFu : (1u << n) - 1u; }
static void none_turn(void *ctx, bool host_after) { (void)ctx; (void)host_after; cycles++; }
static const swd_io_t IO_NONE = {none_out, none_in, none_turn, NULL};

static uint64_t s_max_step_cycles;
static uint32_t s_steps, s_waits;

// Steps s to its end, measuring each step's SWD clock cycles; stops early (false) after max_steps.
static uint32_t s_max_step_ms;   // the longest step on the fake clock (each look at it is a millisecond)
static bool step_all(rescue_run_t *s, uint32_t max_steps) {
    s_max_step_cycles = 0;
    s_max_step_ms = 0;
    s_steps = s_waits = 0;
    for (;;) {
        const uint64_t c0 = cycles;
        const uint32_t m0 = fake_ms;
        uint32_t wait = 0;
        const bool over = adapter_rescue_step(s, &wait);
        const uint64_t d = cycles - c0;
        if (d > s_max_step_cycles) s_max_step_cycles = d;
        if (fake_ms - m0 > s_max_step_ms) s_max_step_ms = fake_ms - m0;
        s_steps++;
        if (wait) s_waits++;
        if (over) return true;
        if (s_steps >= max_steps) return false;
    }
}

static void stepped_install_is_sliced_and_whole(void) {
    chip_t *c = chip_new();
    for (uint32_t i = 0; i < FLASH_BYTES; i++) c->flash[i] = (uint8_t)(i * 7u + 3u);
    uint8_t store_before[FLASH_BYTES - ADAPTER_PROTECT];
    memcpy(store_before, c->flash + ADAPTER_PROTECT, sizeof store_before);
    c->delay_polls = 3;   // every ROM call (and the RCP stub) runs for a few looks
    tgt_init(true, true);
    uint32_t tw;
    const uint32_t n = 143013;
    uint8_t *img = make_image(n, 0x9021, &tw);
    uint8_t pt[300];
    for (int i = 0; i < 300; i++) pt[i] = (uint8_t)(0x40 + i);
    rp_t r;
    rescue_run_t s;
    last_pct = 0;
    adapter_rescue_begin(&s, &r, &IO, tick, now_ms, NULL, RESCUE_INSTALL, img, n, tw, pt, sizeof pt, progress, NULL);
    CHECK(c->calls[2] == 0 && T.selected == false);   // nothing on the wire before the first step
    CHECK(step_all(&s, 100000));
    CHECK(adapter_rescue_err(&s) == NULL);
    if (s.err) printf("  (%s) log: %s\n", s.err, c->log);
    CHECK(last_pct == 100);
    CHECK(adapter_rescue_halted(&s));
    uint8_t *want = malloc(n);
    memcpy(want, img, n);
    wr32(want, tw, rd32m(want, tw) & ~ADAPTER_TYPE_TBYB);
    CHECK(!memcmp(c->flash + ADAPTER_SLOT_A, want, n));
    CHECK(!memcmp(c->flash, pt, sizeof pt));
    CHECK(!memcmp(c->flash + ADAPTER_PROTECT, store_before, sizeof store_before));
    CHECK(c->protect_violations == 0 && c->misaligned == 0);
    CHECK(strstr(c->log, "RCP SR IF EX RE") == c->log);
    // Every step bounded: at most RESCUE_STEP_MAX_CYCLES of SWD clock (~40 ms at swd_pico's ~1 MHz).
    CHECK(s_max_step_cycles <= RESCUE_STEP_MAX_CYCLES);
    CHECK(s_waits > 0);   // the ROM calls polled, never waited for inside a step
    printf("  (stepped install: %u steps, %u polls, the longest step %llu SWD clock cycles)\n", s_steps, s_waits,
           (unsigned long long)s_max_step_cycles);
    rp_detach(&r);
    free(want);
    free(img);
    free(c);
}

static void a_stepped_rescue_cut_mid_erase_leaves_the_store(void) {
    chip_t *c = chip_new();
    for (uint32_t i = 0; i < FLASH_BYTES; i++) c->flash[i] = (uint8_t)(i * 5u + 1u);
    uint8_t store_before[FLASH_BYTES - ADAPTER_PROTECT];
    memcpy(store_before, c->flash + ADAPTER_PROTECT, sizeof store_before);
    c->delay_polls = 50;
    tgt_init(false, false);
    uint32_t tw;
    uint8_t *img = make_image(200000, 0x9021, &tw);
    uint8_t pt[64] = {1};
    rp_t r;
    rescue_run_t s;
    adapter_rescue_begin(&s, &r, &IO, tick, now_ms, NULL, RESCUE_INSTALL, img, 200000, tw, pt, sizeof pt, NULL, NULL);
    // step until the first erase is under way, then stop stepping (the board's cancel: rp_detach, then the reset)
    uint32_t wait;
    for (int i = 0; i < 10000 && c->calls[2] == 0; i++) CHECK(!adapter_rescue_step(&s, &wait));
    CHECK(c->calls[2] == 1 && c->calls[3] == 0);   // erasing, nothing written yet
    CHECK(adapter_rescue_halted(&s));              // halted: the board resets it (its RUN), which boots what is there
    rp_detach(&r);
    CHECK(!c->debugen);
    CHECK(!memcmp(c->flash + ADAPTER_PROTECT, store_before, sizeof store_before));
    CHECK(c->protect_violations == 0);
    free(img);
    free(c);
}

static void auto_installs_only_a_blank_adapter(void) {
    uint32_t tw;
    uint8_t *img = make_image(5000, 0x9021, &tw);
    uint8_t pt[64];
    for (int i = 0; i < 64; i++) pt[i] = (uint8_t)i;
    rp_t r;
    rescue_run_t s;
    // blank: checked, then installed
    chip_t *c = chip_new();
    c->delay_polls = 2;
    tgt_init(true, true);
    adapter_rescue_begin(&s, &r, &IO, tick, now_ms, NULL, RESCUE_AUTO, img, 5000, tw, pt, sizeof pt, NULL, NULL);
    CHECK(step_all(&s, 100000) && adapter_rescue_err(&s) == NULL);
    CHECK(!memcmp(c->flash, pt, sizeof pt) && c->calls[3] > 0);
    CHECK(s_max_step_cycles <= RESCUE_STEP_MAX_CYCLES);
    free(c);
    // firmware there (one byte in the table's sector): looked at, left alone
    c = chip_new();
    c->flash[100] = 0x12;
    tgt_init(false, false);
    adapter_rescue_begin(&s, &r, &IO, tick, now_ms, NULL, RESCUE_AUTO, img, 5000, tw, pt, sizeof pt, NULL, NULL);
    CHECK(step_all(&s, 100000));
    CHECK(adapter_rescue_err(&s) != NULL && !strcmp(adapter_rescue_err(&s), RESCUE_ERR_NOT_BLANK));
    CHECK(c->calls[2] == 0 && c->calls[3] == 0);   // nothing erased, nothing written
    CHECK(adapter_rescue_halted(&s));              // (halted for the look: reset after it)
    free(c);
    // no SWD answer at all (nothing on the wire: SWDIO reads its pull-up): over at the first step, nothing halted
    c = chip_new();
    adapter_rescue_begin(&s, &r, &IO_NONE, tick, now_ms, NULL, RESCUE_AUTO, img, 5000, tw, pt, sizeof pt, NULL, NULL);
    bool ended = step_all(&s, 10);
    if (!ended || !s.err) printf("  (no target: ended %d err %s halted %d)\n", ended, s.err ? s.err : "-", adapter_rescue_halted(&s));
    CHECK(ended && adapter_rescue_err(&s) != NULL && !adapter_rescue_halted(&s));
    free(c);
    free(img);
}

// Review 2026-12-02 item 7: a halt whose poll never sees S_HALT (it timed out, or an SWD error) still counts as
// halted for the end (the board resets the adapter); the debug domain's requests are let go at the end; a register
// transfer that never completes keeps every step under ~40 ms (it was 4 x 100 ms in one step).
static void an_unseen_halt_still_resets(void) {
    uint32_t tw;
    uint8_t *img = make_image(5000, 0x9021, &tw);
    uint8_t pt[16] = {1};
    rp_t r;
    rescue_run_t s;
    chip_t *c = chip_new();
    c->hide_halt = true;
    tgt_init(false, false);
    adapter_rescue_begin(&s, &r, &IO, tick, now_ms, NULL, RESCUE_INSTALL, img, 5000, tw, pt, sizeof pt, NULL, NULL);
    CHECK(step_all(&s, 100000));
    CHECK(adapter_rescue_err(&s) != NULL && strstr(adapter_rescue_err(&s), "halt") != NULL);
    CHECK(c->halted);                    // (the core did halt)
    CHECK(adapter_rescue_halted(&s));    // ... so the end resets it
    CHECK(c->calls[2] == 0 && c->calls[3] == 0);
    rp_detach(&r);
    CHECK(!c->debugen && (T.ctrl & SWD_CTRL_PWRUPREQ) == 0);
    free(c);
    free(img);
}

static void a_stuck_register_transfer_keeps_steps_short(void) {
    uint32_t tw;
    uint8_t *img = make_image(5000, 0x9021, &tw);
    uint8_t pt[16] = {1};
    rp_t r;
    rescue_run_t s;
    chip_t *c = chip_new();
    c->regrdy_stuck = true;
    tgt_init(false, false);
    adapter_rescue_begin(&s, &r, &IO, tick, now_ms, NULL, RESCUE_INSTALL, img, 5000, tw, pt, sizeof pt, NULL, NULL);
    CHECK(step_all(&s, 100000));
    CHECK(adapter_rescue_err(&s) != NULL);   // (the RCP stub can't be started)
    CHECK(adapter_rescue_halted(&s));
    CHECK(s_max_step_ms <= 40);
    if (s_max_step_ms > 40) printf("  (the longest step: %u ms)\n", (unsigned)s_max_step_ms);
    free(c);
    free(img);
}

// Review 2026-12-02 item 6: the 5 V is gone only when every look in a row says so.
static int s_pw_i;
static const char *s_pw;
static bool pw_powered(void *ctx) { (void)ctx; char ch = s_pw[s_pw_i]; if (s_pw[s_pw_i + 1]) s_pw_i++; return ch == '1'; }
static uint32_t s_pw_waited;
static void pw_wait(void *ctx, uint32_t us) { (void)ctx; s_pw_waited += us; }
static bool power_gone(const char *looks) {
    s_pw = looks;
    s_pw_i = 0;
    s_pw_waited = 0;
    return adapter_rescue_power_gone(pw_powered, pw_wait, NULL);
}
static void one_low_sample_is_not_power_gone(void) {
    CHECK(!power_gone("1"));
    CHECK(!power_gone("01"));    // one low sample (ADC noise): not gone
    CHECK(!power_gone("001"));
    CHECK(power_gone("000"));
    CHECK(s_pw_waited == 2 * RESCUE_POWER_GAP_US);   // over a few ms
}

static void a_bad_image_ends_before_the_wire(void) {
    uint32_t tw;
    uint8_t *img = make_image(5000, 0x1021, &tw);   // no TBYB
    uint8_t pt[16] = {1};
    rp_t r;
    memset(&r, 0, sizeof r);
    rescue_run_t s;
    const uint64_t c0 = cycles;
    adapter_rescue_begin(&s, &r, &IO, tick, now_ms, NULL, RESCUE_INSTALL, img, 5000, tw, pt, sizeof pt, NULL, NULL);
    uint32_t wait;
    CHECK(adapter_rescue_step(&s, &wait) && adapter_rescue_err(&s) != NULL && cycles == c0);
    free(img);
}

// ================================================================= the automatic rescue's gate

static void gate_only_for_a_silent_adapter_once_per_power_on(void) {
    rescue_gate_t g;
    rescue_gate_init(&g);
    CHECK(!rescue_gate_step(&g, false, false, 0));          // no 5 V: never
    CHECK(!rescue_gate_step(&g, true, false, 1000));        // 5 V comes
    CHECK(!rescue_gate_step(&g, true, false, 1000 + ADAPTER_RESCUE_SILENT_MS - 1));
    CHECK(rescue_gate_step(&g, true, false, 1000 + ADAPTER_RESCUE_SILENT_MS));   // silent for 20 s: look
    CHECK(!rescue_gate_step(&g, true, false, 1000 + 10 * ADAPTER_RESCUE_SILENT_MS));   // once
    CHECK(!rescue_gate_step(&g, false, false, 500000));     // power gone
    CHECK(!rescue_gate_step(&g, true, false, 600000));      // and back: counted afresh
    CHECK(rescue_gate_step(&g, true, false, 600000 + ADAPTER_RESCUE_SILENT_MS));
}

static void gate_never_for_an_adapter_that_answered(void) {
    rescue_gate_t g;
    rescue_gate_init(&g);
    CHECK(!rescue_gate_step(&g, true, false, 0));
    CHECK(!rescue_gate_step(&g, true, true, 5000));          // one HELLO answered: it has firmware
    for (uint32_t t = 10000; t < 200000; t += 5000) CHECK(!rescue_gate_step(&g, true, false, t));   // silent after
}

static void gate_wraps(void) {
    rescue_gate_t g;
    rescue_gate_init(&g);
    CHECK(!rescue_gate_step(&g, true, false, 0xFFFFF000u));
    CHECK(rescue_gate_step(&g, true, false, 0xFFFFF000u + ADAPTER_RESCUE_SILENT_MS));
}

int main(void) {
    expect_init();
    wire_wakes_a_dormant_target_and_selects_it();
    wire_a_wrong_targetsel_gets_no_answer();
    wire_power_up_and_registers();
    wire_blocks_cross_1k_boundaries();
    wire_wait_is_retried_then_given_up();
    wire_fault_clears_the_sticky_error();
    wire_bad_parity_is_reported();
    wire_no_target_is_a_protocol_error();
    image_type_is_found();
    plan_keeps_off_the_store();
    rom_table_walk();
    install_writes_what_swd_sh_install_writes();
    install_refuses_an_image_that_is_not_tbyb();
    a_hung_core_times_out();
    blank_check();
    not_an_rp2350();
    stepped_install_is_sliced_and_whole();
    a_stepped_rescue_cut_mid_erase_leaves_the_store();
    auto_installs_only_a_blank_adapter();
    blank_check_reads_the_install();
    an_unseen_halt_still_resets();
    a_stuck_register_transfer_keeps_steps_short();
    one_low_sample_is_not_power_gone();
    auto_finishes_a_cut_install();
    a_bad_image_ends_before_the_wire();
    gate_only_for_a_silent_adapter_once_per_power_on();
    gate_never_for_an_adapter_that_answered();
    gate_wraps();
    printf("test_swd: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
