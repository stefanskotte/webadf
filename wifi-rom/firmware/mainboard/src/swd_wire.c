// SWD, the wire protocol: see swd_wire.h.
#include "swd_wire.h"

#include <string.h>

const char *swd_status_str(swd_status_t s) {
    switch (s) {
    case SWD_OK: return "ok";
    case SWD_E_WAIT: return "SWD WAIT (target busy)";
    case SWD_E_FAULT: return "SWD FAULT";
    case SWD_E_PROTOCOL: return "no SWD answer";
    case SWD_E_PARITY: return "SWD parity error";
    case SWD_E_TIMEOUT: return "SWD timeout";
    case SWD_E_TARGET: return "not an RP2350 on SWD";
    }
    return "?";
}

static uint32_t parity32(uint32_t v) {
    v ^= v >> 16;
    v ^= v >> 8;
    v ^= v >> 4;
    v ^= v >> 2;
    v ^= v >> 1;
    return v & 1u;
}

// The request byte: start, APnDP, RnW, A[2], A[3], parity, stop, park.
static uint32_t request(bool ap, bool rnw, uint8_t a) {
    const uint32_t body = (ap ? 1u : 0u) | (rnw ? 2u : 0u) | (((a >> 2) & 1u) << 2) | (((a >> 3) & 1u) << 3);
    return 1u | body << 1 | parity32(body) << 5 | 0u << 6 | 1u << 7;
}

#define IDLE_CYCLES 8

void swd_init(swd_t *s, const swd_io_t *io, uint32_t ap_base) {
    memset(s, 0, sizeof *s);
    s->io = io;
    s->ap = ap_base;
}

void swd_line_reset(swd_t *s) {
    s->io->out(s->io->ctx, 0xFFFFFFFFu, 32);
    s->io->out(s->io->ctx, 0xFFFFFFFFu, 24);   // 56 high (>= 50)
    s->io->out(s->io->ctx, 0, 8);              // idle (>= 2)
    s->select_ok = false;
    s->tar_ok = false;
}

// ADIv5.2 B5.3.4: the selection alert, LSB-first byte by byte as it goes on the wire.
static const uint8_t ALERT[16] = {0x92, 0xf3, 0x09, 0x62, 0x95, 0x2d, 0x85, 0x86,
                                  0xe9, 0xaf, 0xdd, 0xe3, 0xa2, 0x0e, 0xbc, 0x19};

void swd_wakeup(swd_t *s) {
    const swd_io_t *io = s->io;
    io->out(io->ctx, 0xFF, 8);                         // >= 8 cycles high
    for (int i = 0; i < 16; i++) io->out(io->ctx, ALERT[i], 8);
    io->out(io->ctx, 0x0, 4);                          // 4 cycles low
    io->out(io->ctx, 0x1A, 8);                         // the SWD activation code
    io->out(io->ctx, 0xFF, 8);                         // >= 8 cycles high
    swd_line_reset(s);
}

static swd_status_t xfer(swd_t *s, bool ap, bool rnw, uint8_t a, uint32_t *v);

static void abort_clear(swd_t *s) {
    uint32_t v = SWD_ABORT_CLEAR;
    (void)xfer(s, false, false, SWD_DP_ABORT, &v);   // ABORT is always taken (never WAIT or FAULT)
}

static swd_status_t xfer(swd_t *s, bool ap, bool rnw, uint8_t a, uint32_t *v) {
    const swd_io_t *io = s->io;
    const uint32_t req = request(ap, rnw, a);
    for (int tries = 0;; tries++) {
        io->out(io->ctx, req, 8);
        io->turn(io->ctx, false);
        const uint32_t ack = io->in(io->ctx, 3);
        if (ack == 1u) {
            if (rnw) {
                const uint32_t d = io->in(io->ctx, 32);
                const uint32_t p = io->in(io->ctx, 1);
                io->turn(io->ctx, true);
                io->out(io->ctx, 0, IDLE_CYCLES);
                if (p != parity32(d)) return SWD_E_PARITY;
                *v = d;
            } else {
                io->turn(io->ctx, true);
                io->out(io->ctx, *v, 32);
                io->out(io->ctx, parity32(*v), 1);
                io->out(io->ctx, 0, IDLE_CYCLES);
            }
            return SWD_OK;
        }
        io->turn(io->ctx, true);
        if (ack == 2u) {   // WAIT: the same request again
            s->waits++;
            io->out(io->ctx, 0, IDLE_CYCLES);
            if (tries + 1 >= SWD_WAIT_RETRIES) return SWD_E_WAIT;
            continue;
        }
        if (ack == 4u) {   // FAULT: a sticky error; cleared, and the caller told
            io->out(io->ctx, 0, IDLE_CYCLES);
            if (!(a == SWD_DP_ABORT && !ap && !rnw)) abort_clear(s);
            s->tar_ok = false;
            return SWD_E_FAULT;
        }
        // No ack (an undriven line reads 0b111) or a garbled one: back in step with a line reset.
        swd_line_reset(s);
        return SWD_E_PROTOCOL;
    }
}

swd_status_t swd_connect(swd_t *s, uint32_t targetsel, uint32_t *dpidr) {
    const swd_io_t *io = s->io;
    swd_line_reset(s);
    if (targetsel) {
        // TARGETSEL: request, then five cycles the target never drives (turnaround, ack, turnaround), then the data.
        io->out(io->ctx, request(false, false, SWD_DP_TARGETSEL), 8);
        io->turn(io->ctx, false);
        (void)io->in(io->ctx, 3);
        io->turn(io->ctx, true);
        io->out(io->ctx, targetsel, 32);
        io->out(io->ctx, parity32(targetsel), 1);
        io->out(io->ctx, 0, IDLE_CYCLES);
    }
    uint32_t id = 0;
    swd_status_t st = swd_dp_read(s, SWD_DP_DPIDR, &id);
    if (st) return st;
    if (dpidr) *dpidr = id;
    // ADIv6 (DPv3): SELECT1 (bank 5 of 0x4) holds the AP address's top half; 0 for a 32-bit AP address.
    if (((id >> 12) & 0xFu) >= 3u) {
        if ((st = swd_dp_write(s, SWD_DP_SELECT, 0x5u))) return st;
        if ((st = swd_dp_write(s, SWD_DP_CTRLSTAT, 0u))) return st;
    }
    if ((st = swd_dp_write(s, SWD_DP_SELECT, 0u))) return st;
    s->select = 0;
    s->select_ok = true;
    return swd_dp_write(s, SWD_DP_ABORT, SWD_ABORT_CLEAR);
}

swd_status_t swd_dp_read(swd_t *s, uint8_t a, uint32_t *v) { return xfer(s, false, true, a, v); }

swd_status_t swd_dp_write(swd_t *s, uint8_t a, uint32_t v) {
    if (a == SWD_DP_SELECT) s->select_ok = false;   // (set again by the caller that knows what it wrote)
    return xfer(s, false, false, a, &v);
}

swd_status_t swd_power_up(swd_t *s, int tries) {
    swd_status_t st = swd_dp_write(s, SWD_DP_ABORT, SWD_ABORT_CLEAR);
    if (st) return st;
    if (!s->select_ok || (s->select & 0xFu)) {   // CTRL/STAT is bank 0
        if ((st = swd_dp_write(s, SWD_DP_SELECT, s->select & ~0xFu))) return st;
        s->select &= ~0xFu;
        s->select_ok = true;
    }
    if ((st = swd_dp_write(s, SWD_DP_CTRLSTAT, SWD_CTRL_PWRUPREQ))) return st;
    for (int i = 0; i < tries; i++) {
        uint32_t c = 0;
        if ((st = swd_dp_read(s, SWD_DP_CTRLSTAT, &c))) return st;
        if ((c & SWD_CTRL_PWRUPACK) == SWD_CTRL_PWRUPACK) return SWD_OK;
    }
    return SWD_E_TIMEOUT;
}

swd_status_t swd_power_down(swd_t *s) {
    swd_status_t st;
    if (!s->select_ok || (s->select & 0xFu)) {   // CTRL/STAT is bank 0
        if ((st = swd_dp_write(s, SWD_DP_SELECT, s->select & ~0xFu))) return st;
        s->select &= ~0xFu;
        s->select_ok = true;
    }
    return swd_dp_write(s, SWD_DP_CTRLSTAT, 0);
}

static swd_status_t ap_select(swd_t *s, uint32_t reg) {
    const uint32_t sel = (s->ap + reg) & ~0xFu;
    if (s->select_ok && s->select == sel) return SWD_OK;
    swd_status_t st = swd_dp_write(s, SWD_DP_SELECT, sel);
    if (st) return st;
    s->select = sel;
    s->select_ok = true;
    return SWD_OK;
}

swd_status_t swd_ap_read(swd_t *s, uint32_t reg, uint32_t *v) {
    swd_status_t st = ap_select(s, reg);
    if (st) return st;
    uint32_t stale;
    if ((st = xfer(s, true, true, (uint8_t)(reg & 0xCu), &stale))) return st;   // posted: the answer comes next
    return swd_dp_read(s, SWD_DP_RDBUFF, v);
}

swd_status_t swd_ap_write(swd_t *s, uint32_t reg, uint32_t v) {
    swd_status_t st = ap_select(s, reg);
    if (st) return st;
    if (reg == SWD_AP_TAR) s->tar_ok = false;
    return xfer(s, true, false, (uint8_t)(reg & 0xCu), &v);
}

swd_status_t swd_mem_write_csw(swd_t *s) { return swd_ap_write(s, SWD_AP_CSW, SWD_CSW_WORD); }

static swd_status_t set_tar(swd_t *s, uint32_t addr) {
    if (s->tar_ok && s->tar == addr) return SWD_OK;
    swd_status_t st = swd_ap_write(s, SWD_AP_TAR, addr);
    if (st) return st;
    s->tar = addr;
    s->tar_ok = true;
    return SWD_OK;
}

// After a DRW access at addr, the AP's TAR moved on by 4, but auto-increment is only guaranteed within 1 KB.
static void tar_moved(swd_t *s, uint32_t addr) {
    s->tar = addr + 4u;
    s->tar_ok = (s->tar & 0x3FFu) != 0;
}

swd_status_t swd_mem_read(swd_t *s, uint32_t addr, uint32_t *v) { return swd_mem_read_block(s, addr, v, 1); }
swd_status_t swd_mem_write(swd_t *s, uint32_t addr, uint32_t v) { return swd_mem_write_block(s, addr, &v, 1); }

swd_status_t swd_mem_read_block(swd_t *s, uint32_t addr, uint32_t *out, uint32_t words) {
    swd_status_t st;
    while (words) {
        uint32_t run = (0x400u - (addr & 0x3FFu)) / 4u;   // to the 1 KB boundary
        if (run > words) run = words;
        if ((st = set_tar(s, addr)) || (st = ap_select(s, SWD_AP_DRW))) return st;
        uint32_t stale;
        // Posted reads: each DRW read returns the previous one's word; RDBUFF the last.
        if ((st = xfer(s, true, true, SWD_AP_DRW & 0xCu, &stale))) { s->tar_ok = false; return st; }
        for (uint32_t i = 1; i < run; i++)
            if ((st = xfer(s, true, true, SWD_AP_DRW & 0xCu, &out[i - 1]))) { s->tar_ok = false; return st; }
        if ((st = swd_dp_read(s, SWD_DP_RDBUFF, &out[run - 1]))) { s->tar_ok = false; return st; }
        tar_moved(s, addr + (run - 1u) * 4u);
        addr += run * 4u;
        out += run;
        words -= run;
    }
    return SWD_OK;
}

swd_status_t swd_mem_write_block(swd_t *s, uint32_t addr, const uint32_t *in, uint32_t words) {
    return swd_mem_write_bytes(s, addr, (const uint8_t *)in, words * 4u, UINT32_MAX, 0);
}

swd_status_t swd_mem_write_bytes(swd_t *s, uint32_t addr, const uint8_t *in, uint32_t n, uint32_t patch_at,
                                 uint32_t patch_clear) {
    swd_status_t st;
    for (uint32_t off = 0; off + 4u <= n; off += 4u, addr += 4u) {
        if ((st = set_tar(s, addr)) || (st = ap_select(s, SWD_AP_DRW))) return st;
        uint32_t w;
        memcpy(&w, in + off, 4);
        if (off == patch_at) w &= ~patch_clear;
        if ((st = xfer(s, true, false, SWD_AP_DRW & 0xCu, &w))) { s->tar_ok = false; return st; }
        tar_moved(s, addr);
    }
    return SWD_OK;
}
