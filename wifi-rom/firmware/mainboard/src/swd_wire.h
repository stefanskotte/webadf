#pragma once
/*
 * SWD, the wire protocol (ARM ADIv5.2 / ADIv6 Serial Wire Debug), as the host: the dormant-to-SWD wakeup, line reset,
 * multidrop TARGETSEL, DP and AP register access with ack, parity and turnaround, WAIT retries and FAULT recovery, and
 * word access to a MEM-AP's memory with TAR auto-increment. Portable: the bits go through swd_io_t (a Pico's GPIOs on
 * the board, swd_pico.c; a fake target in test/test_swd.c). The target layer for an RP2350 is swd_rp2350.h.
 *
 * One transaction on the wire (LSB first, host changes SWDIO while SWCLK is low, both sample on the rising edge):
 *   request (8, host): start 1, APnDP, RnW, A[2], A[3], parity of those four, stop 0, park 1
 *   turnaround (1)     ack (3, target): OK 0b001, WAIT 0b010, FAULT 0b100 (anything else: no target / garbled)
 *   read:  data (32, target), parity (1, target), turnaround (1)
 *   write: turnaround (1), data (32, host), parity (1, host)
 *   WAIT or FAULT: turnaround (1), no data phase (ORUNDETECT stays 0)
 * then idle cycles (host low) before the next. All of it host-tested against a clock-level fake target.
 */
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    // n (1..32) bits of v, LSB first, the host driving SWDIO: one SWCLK cycle each.
    void (*out)(void *ctx, uint32_t v, int n);
    // n (1..32) bits sampled from the target (SWDIO released), LSB first: one cycle each.
    uint32_t (*in)(void *ctx, int n);
    // One turnaround cycle with SWDIO released; then SWDIO is the host's when host_after (else it stays released).
    void (*turn)(void *ctx, bool host_after);
    void *ctx;
} swd_io_t;

typedef enum {
    SWD_OK = 0,
    SWD_E_WAIT,       // WAIT for every retry (the target stayed busy)
    SWD_E_FAULT,      // FAULT: a sticky error (cleared through ABORT before returning)
    SWD_E_PROTOCOL,   // no ack or a garbled one (no target, a wrong wire, no power): the line is reset
    SWD_E_PARITY,     // a read whose parity was wrong
    SWD_E_TIMEOUT,    // a higher layer's wait ran out (a power-up ack, a halt)
    SWD_E_TARGET,     // a higher layer: the target is not what it should be (DPIDR, CHIP_ID, ROM table)
} swd_status_t;
const char *swd_status_str(swd_status_t s);

#define SWD_WAIT_RETRIES 200   // WAIT answers taken before SWD_E_WAIT

// DP registers (A[3:2]; ADIv6 bank in SELECT[3:0] for 0x4)
#define SWD_DP_DPIDR    0x0   // read
#define SWD_DP_ABORT    0x0   // write
#define SWD_DP_CTRLSTAT 0x4   // bank 0
#define SWD_DP_SELECT   0x8   // write
#define SWD_DP_RDBUFF   0xC   // read
#define SWD_DP_TARGETSEL 0xC  // write (multidrop, right after a line reset: no ack)
#define SWD_ABORT_CLEAR 0x1Eu // STKCMPCLR | STKERRCLR | WDERRCLR | ORUNERRCLR
#define SWD_CTRL_PWRUPREQ 0x50000000u   // CDBGPWRUPREQ | CSYSPWRUPREQ
#define SWD_CTRL_PWRUPACK 0xA0000000u   // CDBGPWRUPACK | CSYSPWRUPACK

typedef struct {
    const swd_io_t *io;
    uint32_t ap;          // the MEM-AP's base address (ADIv6: RP2350 core 0's is 0x2000); its registers at +0xD00
    uint32_t select;      // the DP SELECT last written (valid when select_ok)
    bool select_ok;
    uint32_t tar;         // the TAR last written (valid when tar_ok): a block after it needs no new TAR
    bool tar_ok;
    uint32_t waits;       // WAIT answers seen (all retried), for the log
} swd_t;

void swd_init(swd_t *s, const swd_io_t *io, uint32_t ap_base);

// The ADIv5.2 dormant-to-SWD sequence (>= 8 high, the 128-bit selection alert, 4 low, the SWD activation code 0x1A,
// >= 8 high), then a line reset (>= 50 high, 2 idle). A target already in SWD takes it as a line reset.
void swd_wakeup(swd_t *s);
// A line reset alone (>= 50 high, 2 idle): SELECT and TAR are forgotten.
void swd_line_reset(swd_t *s);

// Multidrop: TARGETSEL (no ack is driven: the five cycles after the request are clocked with SWDIO released), then
// DPIDR, whose answer selects the target. A line reset first. targetsel 0: no TARGETSEL (a single-drop target).
swd_status_t swd_connect(swd_t *s, uint32_t targetsel, uint32_t *dpidr);

swd_status_t swd_dp_read(swd_t *s, uint8_t a, uint32_t *v);
swd_status_t swd_dp_write(swd_t *s, uint8_t a, uint32_t v);
// The DP powered up (CTRL/STAT's two power-up requests, waited for their acks: up to tries reads) and any sticky
// error cleared.
swd_status_t swd_power_up(swd_t *s, int tries);
// CDBGPWRUPREQ and CSYSPWRUPREQ let go (CTRL/STAT 0): the debug domain may power down again.
swd_status_t swd_power_down(swd_t *s);

// A MEM-AP register (an offset from the AP's base, e.g. 0xD00 CSW). Reads are posted: swd_ap_read returns the real
// value (it reads RDBUFF after).
swd_status_t swd_ap_read(swd_t *s, uint32_t reg, uint32_t *v);
swd_status_t swd_ap_write(swd_t *s, uint32_t reg, uint32_t v);

#define SWD_AP_CSW 0xD00
#define SWD_AP_TAR 0xD04
#define SWD_AP_DRW 0xD0C
#define SWD_AP_IDR 0xDFC
// CSW for 32-bit, single auto-increment, privileged data, a Secure debug master access: DbgSwEnable | MasterType
// (debug) | HPROT[1] (privileged) | AddrInc single | Size 32 bits (the AHB5-AP's layout; HNONSEC 0 = Secure).
#define SWD_CSW_WORD 0xA2000012u

// Words of the target's memory (addr word-aligned; TAR auto-increment within each 1 KB, a new TAR at each boundary).
swd_status_t swd_mem_write_csw(swd_t *s);   // CSW to SWD_CSW_WORD (once after connecting)
swd_status_t swd_mem_read(swd_t *s, uint32_t addr, uint32_t *v);
swd_status_t swd_mem_write(swd_t *s, uint32_t addr, uint32_t v);
swd_status_t swd_mem_read_block(swd_t *s, uint32_t addr, uint32_t *out, uint32_t words);
swd_status_t swd_mem_write_block(swd_t *s, uint32_t addr, const uint32_t *in, uint32_t words);
// The same from bytes (n a multiple of 4; bytes are little-endian words, as the target stores them). A byte source
// in XIP flash or PSRAM is read in place, a word at a time (memcpy: no alignment needed). patch_at/patch_clear: the
// word at byte offset patch_at (from in) has those bits cleared on the way (UINT32_MAX: none) -- the rescue's TBYB
// flag, swd_rp2350.h.
swd_status_t swd_mem_write_bytes(swd_t *s, uint32_t addr, const uint8_t *in, uint32_t n, uint32_t patch_at,
                                 uint32_t patch_clear);
