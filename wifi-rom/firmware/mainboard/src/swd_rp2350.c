// An RP2350 on SWD, its flash through the boot ROM: see swd_rp2350.h.
#include "swd_rp2350.h"

#include <stdio.h>
#include <string.h>

// Cortex-M33 debug registers
#define DHCSR   0xE000EDF0u
#define DCRSR   0xE000EDF4u
#define DCRDR   0xE000EDF8u
#define DFSR    0xE000ED30u
#define DSCSR   0xE000EE08u
#define SAU_CTRL 0xE000EDD0u
#define MPU_CTRL 0xE000ED94u
#define DHCSR_KEY       0xA05F0000u
#define DHCSR_C_DEBUGEN 0x1u
#define DHCSR_C_HALT    0x2u
#define DHCSR_C_MASKINTS 0x8u
#define DHCSR_S_REGRDY  (1u << 16)
#define DHCSR_S_HALT    (1u << 17)
#define DCRSR_WRITE     (1u << 16)
#define DSCSR_CDS       (1u << 16)
#define REG_SP   13
#define REG_PC   15
#define REG_XPSR 16
#define REG_CFBP 20   // CONTROL[31:24] FAULTMASK[23:16] BASEPRI[15:8] PRIMASK[7:0]

// RP2350 peripherals
#define ACCESSCTRL_LOCK     0x40060000u
#define ACCESSCTRL_CFGRESET 0x40060008u
#define ACCESSCTRL_LOCK_DEBUG 0x8u
#define ACCESSCTRL_PASSWORD 0xACCE0000u
#define WATCHDOG_CTRL_CLR   (0x400D8000u + 0x3000u)   // the atomic clear alias of WATCHDOG CTRL
#define WATCHDOG_ENABLE     (1u << 30)

// The ROM
#define ROM_MAGIC_ADDR 0x10u
#define ROM_MAGIC_2350 0x02754Du
#define RT_FLAG_FUNC_ARM_SEC 0x04u
#define STATE_RESET_CURRENT_CORE RP_STATE_RESET_CURRENT_CORE

// openocd rp2xxx.c rcp_init_code: CP7 on in CPACR, the canary seeds set unless they already are, then BKPT (at +24).
static const uint8_t RCP_INIT[] = {
    0x06, 0x48,             // ldr r0, = PPB_BASE + M33_CPACR_OFFSET
    0x5f, 0xf4, 0x40, 0x41, // movs r1, #M33_CPACR_CP7_BITS
    0x01, 0x60,             // str r1, [r0]
    0x30, 0xee, 0x10, 0xf7, // mrc p7, #1, r15, c0, c0, #0
    0x04, 0xd4,             // bmi 1f
    0x40, 0xec, 0x80, 0x07, // mcrr p7, #8, r0, r0, c0
    0x40, 0xec, 0x81, 0x07, // mcrr p7, #8, r0, r0, c1
    0x40, 0xbf,             // sev
    0x00, 0xbe,             // 1: bkpt
    0x00, 0x00,             // pad
    0x88, 0xed, 0x00, 0xe0  // PPB_BASE + M33_CPACR_OFFSET
};
#define RCP_INIT_BKPT 24u

// openocd rp2xxx.c rp2xxx_rom_call_batch_algo_armv8m: MSPLIM/PSPLIM cleared, then for each {pc, sp, r0-r3} record
// after it, sp set and pc called; a 0 pc ends the list at the BKPT (+30).
static const uint8_t BATCH[32] = {
    0x07, 0xa7,             // add   r7, pc, #28 ; (adr r7, 20 <_args>)
    0x00, 0x20,             // movs  r0, #0
    0x80, 0xf3, 0x0a, 0x88, // msr   MSPLIM, r0
    0x80, 0xf3, 0x0b, 0x88, // msr   PSPLIM, r0
    0x10, 0xcf,             // ldmia r7!, {r4}
    0x00, 0x2c,             // cmp   r4, #0
    0x05, 0xd0,             // beq.n 1e <_done>
    0x20, 0xcf,             // ldmia r7!, {r5}
    0xad, 0x46,             // mov   sp, r5
    0x0f, 0xcf,             // ldmia r7!, {r0, r1, r2, r3}
    0xa0, 0x47,             // blx   r4
    0xf7, 0xe7,             // b.n   c <_do_next>
    0xc0, 0x46,             // nop
    0x00, 0xbe,             // bkpt  0x0000
};
#define BATCH_BKPT 30u

static void tick(rp_t *r) { if (r->tick) r->tick(r->ctx); }
static uint32_t now(rp_t *r) { return r->now_ms(r->ctx); }
static swd_status_t fail(rp_t *r, swd_status_t st, const char *why) {
    if (st && !r->why) r->why = why;
    return st;
}

swd_status_t rp_attach(rp_t *r, const swd_io_t *io, void (*tick_fn)(void *), uint32_t (*now_fn)(void *), void *ctx) {
    memset(r, 0, sizeof *r);
    r->tick = tick_fn;
    r->now_ms = now_fn;
    r->ctx = ctx;
    swd_init(&r->swd, io, RP_AP_CORE0);
    swd_wakeup(&r->swd);
    swd_status_t st = swd_connect(&r->swd, RP_TARGETSEL, &r->dpidr);
    if (st) st = swd_connect(&r->swd, 0, &r->dpidr);   // (a DP that takes no TARGETSEL: a plain line reset)
    if (st) return fail(r, st, "no SWD answer from the adapter");
    if (r->dpidr != RP_DPIDR) return fail(r, SWD_E_TARGET, "the SWD port is not an RP2350's (DPIDR)");
    if ((st = swd_power_up(&r->swd, 100))) return fail(r, st, "the adapter's debug port did not power up");
    if ((st = swd_mem_write_csw(&r->swd))) return fail(r, st, "the adapter's debug port refused its setup");
    if ((st = swd_mem_read(&r->swd, RP_CHIP_ID_ADDR, &r->chip_id))) return fail(r, st, "CHIP_ID unreadable over SWD");
    if ((r->chip_id & RP_CHIP_ID_MASK) != RP_CHIP_ID_2350) return fail(r, SWD_E_TARGET, "the adapter is not an RP2350");
    return SWD_OK;
}

swd_status_t rp_read(rp_t *r, uint32_t addr, uint32_t *out, uint32_t words) {
    return swd_mem_read_block(&r->swd, addr, out, words);
}

static swd_status_t wait_dhcsr(rp_t *r, uint32_t bits, uint32_t ms) {
    const uint32_t t0 = now(r);
    uint32_t last_tick = t0;
    for (;;) {
        uint32_t v = 0;
        swd_status_t st = swd_mem_read(&r->swd, DHCSR, &v);
        if (st) return st;
        if ((v & bits) == bits) return SWD_OK;
        const uint32_t t = now(r);
        if (t - last_tick >= 50u) { tick(r); last_tick = t; }
        if (t - t0 >= ms) return SWD_E_TIMEOUT;
    }
}

static swd_status_t reg_write(rp_t *r, uint32_t reg, uint32_t v) {
    swd_status_t st;
    if ((st = swd_mem_write(&r->swd, DCRDR, v)) || (st = swd_mem_write(&r->swd, DCRSR, DCRSR_WRITE | reg))) return st;
    return wait_dhcsr(r, DHCSR_S_REGRDY, RP_REGRDY_MS);
}

static swd_status_t reg_read(rp_t *r, uint32_t reg, uint32_t *v) {
    swd_status_t st;
    if ((st = swd_mem_write(&r->swd, DCRSR, reg)) || (st = wait_dhcsr(r, DHCSR_S_REGRDY, RP_REGRDY_MS))) return st;
    return swd_mem_read(&r->swd, DCRDR, v);
}

swd_status_t rp_halt_begin(rp_t *r) {
    swd_status_t st = swd_mem_write(&r->swd, DHCSR, DHCSR_KEY | DHCSR_C_DEBUGEN | DHCSR_C_HALT);
    r->halt_asked = true;   // (even when the write's ack was lost: it may have landed)
    if (st) return fail(r, st, "the adapter's core did not halt");
    r->halting = true;
    r->run_t0 = now(r);
    return SWD_OK;
}

swd_status_t rp_halt_poll(rp_t *r, bool *done) {
    *done = false;
    uint32_t v = 0;
    swd_status_t st = swd_mem_read(&r->swd, DHCSR, &v);
    if (!st && !(v & DHCSR_S_HALT) && now(r) - r->run_t0 >= RP_HALT_MS) st = SWD_E_TIMEOUT;
    if (st) { r->halting = false; return fail(r, st, "the adapter's core did not halt"); }
    if (!(v & DHCSR_S_HALT)) return SWD_OK;
    r->halting = false;
    r->halted = true;
    *done = true;
    if ((st = swd_mem_write(&r->swd, WATCHDOG_CTRL_CLR, WATCHDOG_ENABLE)))
        return fail(r, st, "the adapter's watchdog could not be stopped");
    return SWD_OK;
}

swd_status_t rp_halt(rp_t *r) {
    swd_status_t st = rp_halt_begin(r);
    uint32_t last_tick = now(r);
    for (bool done = false; !st && !done;) {
        st = rp_halt_poll(r, &done);
        if (now(r) - last_tick >= 50u) { tick(r); last_tick = now(r); }
    }
    return st;
}

// Lets the halted core run from pc (Thumb, privileged, MSP, interrupts masked) to the BKPT at bkpt (rp_run_poll).
static swd_status_t run_begin(rp_t *r, uint32_t pc, uint32_t bkpt, uint32_t ms) {
    swd_status_t st;
    if ((st = reg_write(r, REG_PC, pc)) || (st = reg_write(r, REG_XPSR, 0x01000000u)) ||
        (st = reg_write(r, REG_CFBP, 0x00000001u)) || (st = reg_write(r, REG_SP, RP_STACK_TOP)))
        return st;
    if ((st = swd_mem_write(&r->swd, DFSR, 0x1Fu))) return st;   // (the halt reasons, write-one-to-clear)
    // C_MASKINTS may change only while halted: set it first, then let go of C_HALT.
    if ((st = swd_mem_write(&r->swd, DHCSR, DHCSR_KEY | DHCSR_C_DEBUGEN | DHCSR_C_HALT | DHCSR_C_MASKINTS)) ||
        (st = swd_mem_write(&r->swd, DHCSR, DHCSR_KEY | DHCSR_C_DEBUGEN | DHCSR_C_MASKINTS)))
        return st;
    r->running = true;
    r->run_bkpt = bkpt;
    r->run_ms = ms;
    r->run_t0 = now(r);
    return SWD_OK;
}

swd_status_t rp_run_poll(rp_t *r, bool *done) {
    *done = false;
    if (!r->running) { *done = true; return SWD_E_TARGET; }   // (nothing let go)
    uint32_t v = 0;
    swd_status_t st = swd_mem_read(&r->swd, DHCSR, &v);
    if (st) { r->running = false; return st; }
    if (!(v & DHCSR_S_HALT)) {
        if (now(r) - r->run_t0 < r->run_ms) return SWD_OK;
        // stop it where it is, for the next attempt
        (void)swd_mem_write(&r->swd, DHCSR, DHCSR_KEY | DHCSR_C_DEBUGEN | DHCSR_C_HALT | DHCSR_C_MASKINTS);
        r->running = false;
        return SWD_E_TIMEOUT;
    }
    r->running = false;
    *done = true;
    uint32_t at = 0;
    if ((st = reg_read(r, REG_PC, &at))) return st;
    return at == r->run_bkpt ? SWD_OK : SWD_E_TARGET;   // somewhere else: a fault (the ROM's own BKPT, a lockup)
}

// The run begun, waited for (the blocking half), tick every 50 ms.
static swd_status_t run_wait(rp_t *r) {
    uint32_t last_tick = now(r);
    for (;;) {
        bool done = false;
        swd_status_t st = rp_run_poll(r, &done);
        if (st || done) return st;
        if (now(r) - last_tick >= 50u) { tick(r); last_tick = now(r); }
    }
}

static swd_status_t write_code(rp_t *r, uint32_t addr, const uint8_t *code, uint32_t n) {
    uint8_t buf[64];
    memset(buf, 0, sizeof buf);
    memcpy(buf, code, n);
    return swd_mem_write_bytes(&r->swd, addr, buf, (n + 3u) & ~3u, UINT32_MAX, 0);
}

swd_status_t rp_call_begin(rp_t *r, uint16_t fn, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3) {
    const uint32_t rec[7] = {(uint32_t)fn, RP_STACK_TOP, a0, a1, a2, a3, 0};
    swd_status_t st = write_code(r, RP_ALGO, BATCH, sizeof BATCH);
    if (!st) st = swd_mem_write_block(&r->swd, RP_ALGO + sizeof BATCH, rec, 7);
    if (!st) st = run_begin(r, RP_ALGO, RP_ALGO + BATCH_BKPT, RP_CALL_MS);
    return st;
}

// One ROM function through the batch stub, waited for (the blocking half).
static swd_status_t call(rp_t *r, uint16_t fn, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3) {
    swd_status_t st = rp_call_begin(r, fn, a0, a1, a2, a3);
    return st ? st : run_wait(r);
}

typedef struct { rp_t *r; } rd_ctx_t;
static bool rd16_swd(void *ctx, uint32_t addr, uint16_t *v) {
    rp_t *r = ((rd_ctx_t *)ctx)->r;
    uint32_t w = 0;
    if (swd_mem_read(&r->swd, addr & ~3u, &w)) return false;
    *v = (uint16_t)(addr & 2u ? w >> 16 : w);
    return true;
}

uint16_t rp_rom_lookup(bool (*rd16)(void *ctx, uint32_t addr, uint16_t *v), void *ctx, uint32_t table, uint16_t tag) {
    uint32_t p = table;
    for (int guard = 0; guard < 512; guard++) {
        uint16_t etag, eflags;
        if (!rd16(ctx, p, &etag) || etag == 0) return 0;
        if (!rd16(ctx, p + 2u, &eflags)) return 0;
        p += 4u;
        uint16_t match = (uint16_t)(eflags & RT_FLAG_FUNC_ARM_SEC);
        if (etag == tag && match) {
            // one halfword per set flag bit, in bit order: skip those below ours
            uint16_t f = eflags;
            while (!(match & 1u)) {
                if (f & 1u) p += 2u;
                match >>= 1;
                f >>= 1;
            }
            uint16_t v;
            return rd16(ctx, p, &v) ? v : 0;
        }
        for (uint16_t f = eflags; f; f >>= 1)
            if (f & 1u) p += 2u;
    }
    return 0;
}

swd_status_t rp_prepare_regs(rp_t *r) {
    if (!r->halted) return fail(r, SWD_E_TARGET, "not halted");
    r->prepared = false;
    swd_status_t st;
    uint32_t v = 0;
    // 1. ACCESSCTRL to its reset permissions (SRAM, ROM and QMI for the Secure core), unless it is locked.
    if ((st = swd_mem_read(&r->swd, ACCESSCTRL_LOCK, &v))) return fail(r, st, "ACCESSCTRL unreadable");
    if (!(v & ACCESSCTRL_LOCK_DEBUG) &&
        (st = swd_mem_write(&r->swd, ACCESSCTRL_CFGRESET, ACCESSCTRL_PASSWORD | 1u)))
        return fail(r, st, "ACCESSCTRL reset refused");
    // Core 0 Secure, SAU and MPU off (openocd cortex_m_set_secure).
    if ((st = swd_mem_read(&r->swd, DSCSR, &v))) return fail(r, st, "DSCSR unreadable");
    if (!(v & DSCSR_CDS) && (st = swd_mem_write(&r->swd, DSCSR, DSCSR_CDS))) return fail(r, st, "DSCSR refused");
    if ((st = swd_mem_read(&r->swd, SAU_CTRL, &v)) || ((v & 1u) && (st = swd_mem_write(&r->swd, SAU_CTRL, v & ~1u))))
        return fail(r, st, "SAU refused");
    if ((st = swd_mem_read(&r->swd, MPU_CTRL, &v)) || ((v & 1u) && (st = swd_mem_write(&r->swd, MPU_CTRL, v & ~1u))))
        return fail(r, st, "MPU refused");
    // 2. The RCP: its stub, let go (rp_run_poll).
    if ((st = write_code(r, RP_ALGO, RCP_INIT, sizeof RCP_INIT)) ||
        (st = run_begin(r, RP_ALGO, RP_ALGO + RCP_INIT_BKPT, RP_RCP_MS)))
        return fail(r, st, "the RCP init stub did not run");
    r->lookup_i = 0;
    return SWD_OK;
}

swd_status_t rp_lookup_next(rp_t *r, bool *done) {
    *done = false;
    rd_ctx_t rc = {r};
    if (r->lookup_i == 0) {   // 3. The ROM's functions: its magic and its table first
        uint32_t v = 0;
        swd_status_t st;
        if ((st = swd_mem_read(&r->swd, ROM_MAGIC_ADDR, &v))) return fail(r, st, "the boot ROM is unreadable");
        if ((v & 0xFFFFFFu) != ROM_MAGIC_2350) return fail(r, SWD_E_TARGET, "not an RP2350 boot ROM");
        if (!rd16_swd(&rc, ROM_MAGIC_ADDR + 4u, &r->rom_table))
            return fail(r, SWD_E_PROTOCOL, "the ROM table is unreadable");
        if (r->rom_table < 0x7C00u) return fail(r, SWD_E_TARGET, "an RP2350 A0 boot ROM (its table is not supported)");
        r->lookup_i = 1;
        return SWD_OK;
    }
    // ... then one function a call (each a walk of the table)
    static const uint16_t TAGS[7] = {RP_TAG('I', 'F'), RP_TAG('E', 'X'), RP_TAG('R', 'E'), RP_TAG('R', 'P'),
                                     RP_TAG('F', 'C'), RP_TAG('S', 'R'), RP_TAG('R', 'A')};
    uint16_t *const fn[7] = {&r->f_if, &r->f_ex, &r->f_re, &r->f_rp, &r->f_fc, &r->f_sr, &r->f_ra};
    const int i = r->lookup_i - 1;
    *fn[i] = rp_rom_lookup(rd16_swd, &rc, r->rom_table, TAGS[i]);
    if (++r->lookup_i <= 7) return SWD_OK;
    if (!r->f_if || !r->f_ex || !r->f_re || !r->f_rp || !r->f_fc)
        return fail(r, SWD_E_TARGET, "a flash function is missing from the boot ROM");
    *done = true;
    return SWD_OK;
}

swd_status_t rp_flash_prepare(rp_t *r) {
    swd_status_t st = rp_prepare_regs(r);
    if (st) return st;
    if ((st = run_wait(r))) return fail(r, st, "the RCP init stub did not run");
    for (bool done = false; !done;)
        if ((st = rp_lookup_next(r, &done))) return st;
    if (r->f_sr && (st = call(r, r->f_sr, STATE_RESET_CURRENT_CORE, 0, 0, 0)))
        return fail(r, st, "bootrom_state_reset failed");
    if ((st = call(r, r->f_if, 0, 0, 0, 0)) || (st = call(r, r->f_ex, 0, 0, 0, 0)))
        return fail(r, st, "connect_internal_flash / flash_exit_xip failed");
    r->prepared = true;
    return SWD_OK;
}

swd_status_t rp_flash_verify(rp_t *r, uint32_t off, const uint8_t *src, uint32_t n, uint32_t patch_at,
                             uint32_t patch_clear) {
    uint32_t got[32];
    for (uint32_t done = 0; done < n; done += sizeof got) {
        const uint32_t k = n - done < sizeof got ? n - done : (uint32_t)sizeof got;
        const uint32_t words = (k + 3u) / 4u;
        swd_status_t st = swd_mem_read_block(&r->swd, RP_XIP_RAW + off + done, got, words);
        if (st) return fail(r, st, "the read-back failed");
        for (uint32_t i = 0; i < k; i++) {
            uint8_t want = src ? src[done + i] : 0xFF;
            const uint32_t at = done + i;
            if (src && patch_at != UINT32_MAX && at >= patch_at && at < patch_at + 4u)
                want = (uint8_t)(want & ~(patch_clear >> (8u * (at - patch_at))));
            const uint8_t have = (uint8_t)(got[i / 4u] >> (8u * (i % 4u)));
            if (have != want) {
                static char why[64];
                snprintf(why, sizeof why, "the read-back differs at flash 0x%lx", (unsigned long)(off + at));
                return fail(r, SWD_E_TARGET, why);
            }
        }
        tick(r);
    }
    return SWD_OK;
}

void rp_detach(rp_t *r) {
    (void)swd_mem_write(&r->swd, DHCSR, DHCSR_KEY);
    (void)swd_power_down(&r->swd);   // CDBGPWRUPREQ, CSYSPWRUPREQ let go
    r->halted = r->prepared = r->running = r->halting = r->halt_asked = false;
}
