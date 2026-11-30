#pragma once
/*
 * romnet's Amiga side, one C library for every user of a session (romnet.device, romnettest's ping, and the host test
 * that runs it against the adapter's own code: sim/test/test_romnet.c). The protocol is ../adapter/src/romnet_proto.h.
 * Everything here runs inside a session, under Disable(), so it calls nothing in ROM: the ROM reads and the clock are
 * the caller's (rd, line), the hot loops may be the caller's too (asm on the Amiga), and nothing else is used.
 */
#include <stdbool.h>
#include <stdint.h>
#include "romnet_proto.h"

// A DOWN the main board says is coming (DOWNSOON), waited for in a budgeted session: 64 us ticks at most a DOWNPOLL.
#define RN_SOON_TICKS 32u

enum { RNC_OK, RNC_NONE, RNC_BAD, RNC_LOST, RNC_BUSY, RNC_DUP, RNC_PARTIAL };

typedef struct rn_client {
    uint16_t (*rd)(struct rn_client *c, uint32_t idx);   // one ROM read: word idx (the Amiga: $F80000 + 2 idx)
    // The beam's line, all of it (V8 from VPOSR and VHPOSR's V7-V0: 0-311 PAL, 0-262 NTSC): one more every 64 us, back to
    // 0 each frame. (Its low 8 bits alone go 255 -> 0 and 55 -> 0 in a PAL frame: taken as 8-bit steps, the 55 -> 0 was a
    // jump of 201 lines, 12.9 ms, once a frame: bench 2026-11-30, sessions cut short and their phases misread.)
    unsigned (*line)(struct rn_client *c);
    // the hot loops, or NULL for the C ones: UP n words as window reads (rn_sum carried in s); DOWN n words from the
    // overlay's word idx into dst (rn_sum carried in s)
    uint32_t (*up_words)(struct rn_client *c, const uint16_t *w, unsigned n, uint32_t s);
    uint32_t (*down_words)(struct rn_client *c, uint32_t idx, uint16_t *dst, unsigned n, uint32_t s);
    void *ctx;
    uint32_t ov;              // the overlay (rn_overlay), its length, and its first word as the image has it
    unsigned ovn;
    uint16_t image0;
    uint8_t useq, last_dseq;
    bool have_dseq;
    uint16_t w[2 + RN_MTU / 2 + 2 + RN_OV_MAX];   // a DOWN frame's words
    uint32_t sessions, ups, upbad, busy, downs, downbad, dups, nosession;
    uint16_t piece_late;   // a DOWN's next piece not presented within the wait (rnc_down): the read stopped there
    // Where a session's time goes (64 us ticks, summed; INFO): reading DOWN pieces from the window, copying UP frames
    // into it, placing a frame's data (a partial read's, kept in w between sessions), waiting briefly for a DOWN the main
    // board says is coming; and the DOWN pieces read.
    uint32_t t_rom, t_upc, t_place, t_soon, pieces;
    // A session's time budget (rnc_turn): the 64 us clock kept from line() by every wait, and the deadline on it.
    unsigned clk_last, lines_max;   // (lines_max: the frame's last line seen, for its length)
    uint32_t clk, deadline;
    bool budget_on;
    bool more_down;   // rnc_turn: the budget cut it short while DOWNs kept coming: turn again soon
    bool soon;        // rnc_down's last answer: none yet, but the main board holds one (DOWNSOON)
    const uint16_t *info;   // RN_INFO_WORDS to say (INFO) right after the next session opens, then NULL (rnc_turn)
    // The hard end of a session (RN_SESSION_HARD from its start: every wait, the opening's too), and its longest:
    // worst[0] in all, then opening, UPs, DOWNs, closing (64 us ticks; for INFO).
    uint32_t hard_end;
    bool hard_on;
    uint16_t worst[5];
    // What a whole frame costs this machine, measured (64 us ticks; a 576-byte UP, and a DOWN): a frame starts only if it
    // fits before the budget's end (bench 2026-11-30: the A500+'s 68000 copies from chip RAM, contended by the display, so
    // the cycle counts' estimate let a frame begin too late and run a session to 20 ms).
    uint16_t up_cost, down_cost;   // (down_cost: a DOWN piece's read, measured: the next starts only if it fits)
    // A DOWN read in part (RNC_PARTIAL: the budget ended it between pieces): the next session's DOWNPOLL gets it back
    // from the adapter (held, RN_HOLD_US) at piece dn_p, and the read goes on from dn_n words, its sum dn_sum.
    bool dn_part;
    uint8_t dn_p;
    uint32_t dn_n, dn_sum, dn_total;
    bool knocked;   // the caller knocked and waited (rnc_knock): rnc_open goes straight to the unlock
    bool adapter_kt;   // the last OPEN was RN_ST_OPEN_KT: the knock's wait may be with interrupts on
} rn_client_t;

// Finds the overlay (outside a session: reads the ROM). False: none on this Kickstart (no session possible).
bool rnc_init(rn_client_t *c, bool is256);
// Knock, unlock, OPEN. False: no session (the adapter didn't answer). With c->knocked (rnc_knock done, and
// RN_KNOCK_WAIT_US waited by the caller, interrupts on: an adapter from romnet phase 5 lets the OS's reads by until the
// unlock), the unlock and OPEN only.
bool rnc_open(rn_client_t *c);
void rnc_knock(rn_client_t *c);
// One UP frame of len bytes (<= RN_MTU). RNC_OK taken; RNC_BUSY the last one not out on the link yet (do DOWNs, then
// again); RNC_BAD its sum didn't check (again); RNC_LOST no answer.
int rnc_up(rn_client_t *c, const uint8_t *d, unsigned len);
// One DOWN frame into out (RN_MTU bytes), *len its length. nowait: DOWNPOLL (RNC_NONE at once if none), else waits up
// to RN_DOWN_WAIT_US. RNC_DUP: one had already (the main board sent it again: drop it). RNC_PARTIAL (in rnc_turn's
// budget): read in part, the rest in the next session (dn_*).
// out must be 2-byte aligned: the data's words go straight into it (on the 68000 the bytes in order; no unpacking).
int rnc_down(rn_client_t *c, uint8_t *out, unsigned *len, bool nowait);
// UPWAIT (the last UP taken), LOCK, and the image's word back.
void rnc_close(rn_client_t *c);
// romnet.device's session (one a turn of its task), here so the host test runs the driver's own code: open, the frames
// tx[i] (txlen[i] bytes) UP (sent[i]: taken), the DOWN frames waiting into rx[] (rxlen[]), up to rxmax, close.
// budget (64 us ticks, 0: none): the frame work stops once it is spent, so a session's Disable() stays short (bench
// 2026-11-30: 60-90 ms); *ntried: the frames tried (those after are untouched: the caller sends them next turn).
// Returns how many came down; -1 no session.
int rnc_turn(rn_client_t *c, uint8_t (*tx)[RN_MTU], const uint16_t *txlen, int ntx, bool *sent, uint8_t (*rx)[RN_MTU],
             uint16_t *rxlen, int rxmax, unsigned budget, int *ntried);
