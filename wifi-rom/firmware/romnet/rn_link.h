#pragma once
/*
 * romnet.device's pace when sessions get nowhere (bench 2026-12-27, an A500 with no wifirom: one frame to send was put
 * back and tried again every millisecond, each try up to 9 ms under Disable(), and the Amiga crawled until its reset).
 * Asked before every session (rnl_due), told after it (rnl_session). Time is in frames (the driver's VBL count).
 *
 *  - Nothing opens: RNL_QUICK_SHUT tries at the driver's quick pace (a stray read may spoil a few), then waits of
 *    1, 2, 4 ... RNL_WAIT_SHUT frames. From RNL_DOWN frames on the link is down: writes are refused, not kept.
 *  - It opens but nothing moves (the main board away): RNL_QUICK_STUCK quick tries, then waits up to RNL_WAIT_STUCK
 *    frames. Never down: the adapter is there, and the main board may be a moment late.
 *  - Anything moved: the quick pace again at once.
 *
 * Portable C, tested on the host (sim/test/test_rn_link.c); no multiply, no divide (romnet_device.c, now_lines).
 */
#include <stdbool.h>
#include <stdint.h>

#define RNL_QUICK_SHUT  8
#define RNL_WAIT_SHUT   250u   // 5 s (PAL)
#define RNL_DOWN        32u
#define RNL_QUICK_STUCK 25
#define RNL_WAIT_STUCK  10u    // 200 ms

typedef struct {
    bool heard;      // a session opened once: there is a wifirom
    bool down;       // nothing has opened for a while: refuse writes
    bool shut;       // the tries counted are ones that didn't open (else: that opened and moved nothing)
    uint8_t tries;   // in a row
    uint32_t wait, at;   // the next session `wait` frames after `at` (0: now)
} rnl_t;

static inline bool rnl_due(const rnl_t *l, uint32_t now) { return now - l->at >= l->wait; }

// A session ended: it opened or not; it moved something, or there was nothing to move. True: the quick pace may go on.
static inline bool rnl_session(rnl_t *l, uint32_t now, bool opened, bool moved) {
    if (opened) { l->heard = true; l->down = false; }
    if (opened && moved) { l->tries = 0; l->wait = 0; return true; }
    if (l->shut == opened) { l->shut = !opened; l->tries = 0; l->wait = 0; }   // (the other kind until now: counted anew)
    if (l->tries < (opened ? RNL_QUICK_STUCK : RNL_QUICK_SHUT)) { l->tries++; return true; }
    uint32_t most = opened ? RNL_WAIT_STUCK : RNL_WAIT_SHUT;
    l->wait = l->wait ? l->wait + l->wait : 1;
    if (l->wait > most) l->wait = most;
    l->at = now;
    if (!opened && l->wait >= RNL_DOWN) l->down = true;
    return false;
}
