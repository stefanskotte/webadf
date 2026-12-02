#pragma once
/*
 * An RP2350 on SWD (swd_wire.h), as far as the ROM adapter's rescue needs it: wake it, select it (multidrop TARGETSEL,
 * core 0's MEM-AP at 0x2000), halt core 0, and write its QSPI flash through the RP2350 boot ROM's own flash functions,
 * called over SWD (the method of openocd's rp2xxx flash driver, src/flash/nor/rp2xxx.c, which is the reference):
 *
 *   1. ACCESSCTRL reset (CFGRESET, unless locked), core 0 Secure (DSCSR.CDS), SAU and MPU off;
 *   2. the RCP init stub (the boot ROM's functions check the redundancy coprocessor; a core halted outside the boot
 *      path may never have set it up), run from SRAM to its BKPT;
 *   3. the ROM functions looked up in the ROM's table ('SR' state reset, 'IF' connect_internal_flash, 'EX'
 *      flash_exit_xip, 'RE' flash_range_erase, 'RP' flash_range_program, 'FC' flash_flush_cache, 'RA'
 *      flash_reset_address_trans), and each called through a 32-byte batch stub (openocd's armv8m one) with its
 *      arguments in a record after it: PC at the stub, xPSR Thumb, interrupts masked (DHCSR.C_MASKINTS), run to the
 *      stub's BKPT, which halts the core (C_DEBUGEN).
 *
 * Everything the stubs, records, page buffer and stack need is in the 8 KB scratch banks (SRAM8/9, 0x20080000), which
 * the adapter's firmware uses for its own variables only: main SRAM (the Amiga's ROM table) is never written. After a
 * write the caller resets the chip (the adapter's RUN), which boots the new flash: nothing here resumes the old code.
 *
 * Two halves. The stepped one (rp_halt_begin/_poll, rp_prepare_regs, rp_lookup_next, rp_call_begin, rp_run_poll) never
 * waits: a call starts a halt or a ROM call and returns, and a later call looks once (one DHCSR read) whether it is
 * over -- adapter_rescue.c's step machine is built on it, so the board's poll loop is never held for a ROM call (an
 * erase of 128 KB takes a second or two). The blocking one (rp_halt, rp_flash_prepare) loops over the same calls; every
 * wait in it is bounded and calls tick (the caller's watchdog heartbeat) at least every 50 ms.
 */
#include <stdbool.h>
#include <stdint.h>
#include "swd_wire.h"

#define RP_TARGETSEL     0x00040927u   // RP2350's DP: TARGETID (designer 0x493, part 0x0004), instance 0 (openocd rp2350.cfg)
#define RP_DPIDR         0x4c013477u   // RP2350's DP (ADIv6, DPv3)
#define RP_AP_CORE0      0x00002000u   // core 0's AHB5-AP (rp2350.cfg -ap-num 0x2000)
#define RP_CHIP_ID_ADDR  0x40000000u   // SYSINFO CHIP_ID
#define RP_CHIP_ID_MASK  0x0FFFFFFFu
#define RP_CHIP_ID_2350  0x00004927u   // part 0x0004, manufacturer 0x493, bit 0 (swd.sh check: "ends in 0004927")

#define RP_XIP_RAW       0x1C000000u   // flash, uncached and untranslated (the partition table's slots don't move it)
#define RP_FLASH_PAGE    256u
#define RP_FLASH_SECTOR  4096u

// The scratch banks: the stub and its records, then a page buffer, the stack at the top.
#define RP_SCRATCH       0x20080000u
#define RP_ALGO          RP_SCRATCH              // 32-byte stub + records (<= 0x100)
#define RP_BOUNCE        (RP_SCRATCH + 0x100u)   // the page buffer: RP_BOUNCE_BYTES
#define RP_BOUNCE_BYTES  0x1800u                 // 24 pages
#define RP_STACK_TOP     0x20082000u             // 4 KB below it (the ROM's functions use well under 1 KB)

#define RP_CALL_MS       5000u   // one ROM call (an erase of up to 128 KB) before SWD_E_TIMEOUT
#define RP_ERASE_CHUNK   (128u * 1024u)
#define RP_STATE_RESET_CURRENT_CORE 0x01u   // bootrom_state_reset's argument ('SR')

typedef struct {
    swd_t swd;
    void (*tick)(void *ctx);           // may be NULL
    uint32_t (*now_ms)(void *ctx);
    void *ctx;
    uint32_t dpidr, chip_id;
    bool halted, prepared;
    bool halt_asked;                   // C_HALT written since attach: the core may be halted though no poll saw it
                                       // (rp_halt_poll failed): the rescue's end then treats it as halted (reset)
    uint16_t f_sr, f_if, f_ex, f_re, f_rp, f_fc, f_ra;   // ROM function addresses (0: not in this ROM, SR/RA only)
    const char *why;                   // after a failure: what failed, for the log and the job's word
    // the stepped half's state: a halt or a run under way (rp_run_poll), the ROM table's walk (rp_lookup_next)
    bool running, halting;
    uint32_t run_bkpt, run_t0, run_ms;
    uint16_t rom_table;
    uint8_t lookup_i;
} rp_t;

// Wakes the SWD port, selects the chip (TARGETSEL, then a plain line reset if that gets no answer), powers the debug
// domain up, sets the AP's CSW and checks CHIP_ID says RP2350. Halts nothing.
swd_status_t rp_attach(rp_t *r, const swd_io_t *io, void (*tick)(void *), uint32_t (*now_ms)(void *), void *ctx);

// Memory over the AP (attached; the core may run).
swd_status_t rp_read(rp_t *r, uint32_t addr, uint32_t *out, uint32_t words);

// Halts core 0 (DHCSR) and stops the watchdog (a firmware that armed it with pause-on-debug off would reset the chip in
// the middle of a write).
swd_status_t rp_halt(rp_t *r);

// Steps 1-3 above and connect_internal_flash + flash_exit_xip: the flash is the debugger's from then on (blocking:
// the stepped calls below, looped).
swd_status_t rp_flash_prepare(rp_t *r);
// Compares n bytes at flash off (through RP_XIP_RAW) with src; src NULL: all 0xFF. patch_at/patch_clear: the word at
// byte offset patch_at of src is compared with those bits cleared (UINT32_MAX: none). SWD_E_TARGET on a difference
// (why says where). n bytes of SWD reads: the caller slices it.
swd_status_t rp_flash_verify(rp_t *r, uint32_t off, const uint8_t *src, uint32_t n, uint32_t patch_at,
                             uint32_t patch_clear);

// --- the stepped half: none of these waits (each is a handful of SWD transactions, or one block write) ---
#define RP_HALT_MS 500u   // a halt (rp_halt_poll) before SWD_E_TIMEOUT
// A core register's transfer (DCRSR, DHCSR.S_REGRDY): done in a few core cycles on a halted core; given this long, so
// that the four of run_begin and the PC read of rp_run_poll keep one step under ~40 ms even when it never comes (review
// 2026-12-02 item 7: they were 100 ms each, 400 ms in one step).
#define RP_REGRDY_MS 8u
#define RP_RCP_MS  1000u  // the RCP init stub
// C_HALT written; rp_halt_poll until done (the watchdog then stopped: r->halted).
swd_status_t rp_halt_begin(rp_t *r);
swd_status_t rp_halt_poll(rp_t *r, bool *done);
// Step 1 (ACCESSCTRL, Secure, SAU, MPU) and step 2's stub written and let go: rp_run_poll until done.
swd_status_t rp_prepare_regs(rp_t *r);
// Step 3: the ROM's magic and table, then one function's entry a call (a walk of the table: a few hundred SWD reads);
// *done once all are looked up and the five the flash needs are there.
swd_status_t rp_lookup_next(rp_t *r, bool *done);
// One ROM function, fn(a0..a3), through the batch stub, let go: rp_run_poll until done.
swd_status_t rp_call_begin(rp_t *r, uint16_t fn, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3);
// The run under way, looked at once (one DHCSR read; the PC when halted): *done when it halted -- SWD_OK at its BKPT,
// SWD_E_TARGET elsewhere (a fault) -- else not yet, or SWD_E_TIMEOUT once its time ran out (the core halted again
// where it was).
swd_status_t rp_run_poll(rp_t *r, bool *done);
// Debug off (DHCSR.C_DEBUGEN 0) and the debug domain's power requests let go (DP CTRL/STAT CDBGPWRUPREQ and
// CSYSPWRUPREQ 0): the caller resets the chip next (its RUN), which boots what is in flash. Safe to call whatever state
// the attach reached (a write nothing answers is only a failed transaction).
void rp_detach(rp_t *r);

// The RP2350 ROM table's walk (exposed for the tests): the entry for tag with an Arm Secure function, given the
// table's halfwords read by rd16. 0 when absent.
uint16_t rp_rom_lookup(bool (*rd16)(void *ctx, uint32_t addr, uint16_t *v), void *ctx, uint32_t table, uint16_t tag);
#define RP_TAG(a, b) ((uint16_t)((b) << 8 | (a)))
