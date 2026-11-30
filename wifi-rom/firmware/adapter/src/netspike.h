#pragma once
/*
 * romnet, phase 1: the transport spike (docs/superpowers/specs/2026-11-30-romnet-design.md; wifirom#6, #21). A 68000
 * program the adapter serves, run the way the boot menu runs (romswitch_netspike: the trap catches the CPU in the ROM,
 * RESET + JMP into the block), measures how fast the ROM socket carries data each way, and whether it carries it
 * without a single error. Shared by banner/netspike.S and the adapter (#defines only for the assembler). Offsets are
 * bytes into the 512 KB ROM space ($F80000 + offset).
 *
 * THE TABLE while it runs (no image: the trap's field, then this; hand_over reloads the image from flash):
 *   0x00000-0x00007  words 0-3: SSP, JMP, the entry (a reset while it runs starts it again: it then finds no ACK)
 *   0x10000-0x107FF  NS_RX, the receive window (2 KB, 1024 words): the adapter puts the pattern here, a chunk at a time
 *   0x1FC00-         NS_SAY: the program reads NS_SAY + 2 * NS_SAY_* to tell the adapter something
 *   0x20000-0x3FFFF  NS_WIN, the send window (128 KB, 64 K words). The 68000 sends a 16-bit value v as a read of the
 *                    word at NS_WIN + 2v; what it reads there is ignored.
 *   0x40000-         NS_STATE: the adapter's state for the run (netspike_t), in the scratch area the menu uses
 *   0x7E000-0x7EBFF  the program (BANNER_BLOCK, the entry first, as the menu's)
 *   0x7EC00          NS_PARAMS (= BANNER_PARAMS): the words below, written by the adapter
 *   0x7EE00, 0x7EF00 FINAL loop and MAGIC, in the banner's places, so romswitch's hand_over works unchanged
 * Everything the adapter must see in the log (the windows, the say words) lies in the ROM space's first half (A17 = 0),
 * clear of words 0-3 and the vectors; the program, its parameters and FINAL in the second (A17 = 1). The log's state
 * machine pushes only reads with A17 = 0, so the program's own fetches (6 of every 7 reads in the send) never reach the
 * FIFO, and the drain has a read's worth of time (~6 us in the send) per word it takes. MAGIC is in the second half:
 * the hand-over is seen by sampling the DMA's last address, as for the menu.
 *
 * THE LOG. The adapter's usual follow loop samples the DMA's last address, which misses most reads. For the run a
 * third state machine on PIO1 (rom_bus.pio: rom_log) samples A0-A17 at every /OE fall into its own RX FIFO (joined, 8
 * deep), with a count beside it, and the CPU drains that in a tight loop (romswitch.c, net_follow): every read with
 * A17 = 0, in order, and a gap in the count says how many the FIFO lost. The state machine only reads pins; the bus
 * is served by SM0, the DMA pair and PIO0 exactly as ever. It runs only while a run does.
 *
 * THE RUN, as the program sees it:
 *   1. HELLO: reads NS_SAY_HELLO until NS_ACK is 1 (the adapter logs every read from then on). No ACK within
 *      NS_POLLS: FINAL, nothing done.
 *   2. SEND: reads NS_SAY_START once, then NS_SBLK x NS_UNROLL reads in NS_WIN carrying the pattern (below), then
 *      NS_SAY_END once. The adapter checks each against its own copy of the pattern and times START to END. Its own
 *      instruction fetches (the block) are reads too, between the data: the log never takes them (A17 = 1), and the
 *      check drops any other read outside NS_WIN.
 *   3. RECEIVE: for chunk c = 0, 1, ... NS_CHUNKS - 1, reads NS_SAY_REQ + (c & 1) until NS_SEQ is c + 1 (the adapter
 *      has put chunk c, the next NS_RX_WORDS words of the receive pattern, into NS_RX), then reads the window and
 *      checks it against its own copy of the pattern. Timed by the adapter from the first window read to the last.
 *      (The parity keeps a stale read of the last request, still in the log, from asking for a chunk twice.)
 *   4. RESULT: all chunks matched: reads NS_SAY_PASS until NS_DONE is not 0. A chunk that didn't: reads NS_SAY_FAIL
 *      and then NS_WIN + 2x for x = the chunk, the word in it, the word it got and the word it wanted, the five reads
 *      over again until NS_DONE is not 0. Either way at most NS_POLLS times. No chunk within NS_POLLS: no result.
 *   5. FINAL: as the banner's (a0 = $F80002): the adapter puts the running image back around the loop (the receive
 *      window's words first) and releases MAGIC: RESET + JMP, and the image boots again, as after the menu's Cancel.
 * It writes no RAM at all (registers only, no stack: build.sh checks), only custom chip registers (interrupts and DMA
 * off, COLOR00 to show where it is: grey waiting, green sending, blue receiving, then bright green pass / red fail).
 *
 * THE PATTERN: a 16-bit Galois LFSR, v' = v >> 1, xor NS_LFSR_TAPS if v's low bit was set (x^16 + x^14 + x^13 + x^11
 * + 1: maximal, period 65535), from NS_SEED_TX for the send and NS_SEED_RX for the receive. Both sides compute it.
 */
#include "banner_layout.h"

#define NS_WIN          0x20000   // the send window (A16 = 1, A17 = 0)
#define NS_WIN_BYTES    0x20000
#define NS_RX           0x10000   // the receive window
#define NS_STATE        0x40000   // the adapter's state (= MENU_SCRATCH)
#define NS_LOGGED       0x40000   // the log takes reads below this (A17 = 0) only
#define NS_RX_WORDS     1024
#define NS_PARAMS       BANNER_PARAMS
#define NS_ACK          0x00      // 1: the adapter logs every read (the program may send)
#define NS_SEQ          0x02      // receive chunks put into NS_RX so far
#define NS_DONE         0x04      // not 0 once the adapter has taken the result
#define NS_SBLK         0x06      // the send: this many blocks of NS_UNROLL words
#define NS_CHUNKS       0x08      // the receive: this many chunks of NS_RX_WORDS words
#define NS_SAY          0x1FC00
#define NS_SAY_HELLO    1
#define NS_SAY_START    2
#define NS_SAY_END      3
#define NS_SAY_REQ      4         // + (chunk & 1): 4 or 5
#define NS_SAY_PASS     6
#define NS_SAY_FAIL     7
#define NS_LFSR_TAPS    0xB400
#define NS_SEED_TX      0xACE1
#define NS_SEED_RX      0x1D0F
#define NS_UNROLL       64        // send words per turn of the program's loop (one dbf per block)
#define NS_RX_UNROLL    32        // receive words per turn
#define NS_POLLS        200000    // a wait's polls (about 1.4 s at 7 MHz), then the program goes on without

#define NS_KB_DEFAULT   64        // KB each way, if the command names none
#define NS_KB_MAX       512       // a timed phase holds the adapter's loop (no link, no watchdog feed): ~1.7 s at most

#ifndef __ASSEMBLER__
#include <stdbool.h>
#include <stdint.h>
#include "rom_store.h"

#define NS_WIN_IDX   (NS_WIN / 2)
#define NS_WIN_WORDS (NS_WIN_BYTES / 2)
#define NS_RX_IDX    (NS_RX / 2)
#define NS_SAY_IDX   (NS_SAY / 2)
#define NS_LOOK      8            // how far the send check looks either way for a word out of place

static inline uint16_t ns_lfsr(uint16_t v) { return (uint16_t)(v >> 1 ^ (v & 1 ? NS_LFSR_TAPS : 0)); }

// The adapter's side of a run: what the reads it sees mean, the check of the send, the receive window's chunks, the
// result and its log line. Pure table logic, no bus (romswitch.c feeds it every read; the host test plays the 68000).
enum { NSP_HELLO, NSP_SEND, NSP_SENT, NSP_RECV, NSP_RESULT, NSP_DONE, NSP_ABORTED };

typedef struct {
    uint8_t phase;              // NSP_*
    bool acked;                 // NS_ACK is 1 (the log runs)
    bool reset;                 // a reset while it ran: aborted (NS_ACK 0, so the program, started again, leaves)
    char result;                // 'P' (pass), 'F' (fail), 0 (none)
    uint32_t kb;                // the size asked for, KB each way
    // the send's check: the next word expected is e_k = expect; ring[] the last NS_LOOK before it (e_{k-1} at
    // ring[(k - 1) % NS_LOOK]), holes bit m: e_{k-1-m} hasn't come (yet: it counts as dropped once it is NS_LOOK back)
    uint32_t s_words;           // words it sends (NS_SBLK x NS_UNROLL)
    uint32_t k;
    uint16_t expect;
    uint16_t ring[NS_LOOK];
    uint8_t holes;
    uint32_t ok, dropped, dups, reordered, bad, extra, lost, stray;
    uint32_t data, fetches;     // window reads seen in the send; other reads in it (the program's fetches), dropped
    uint32_t s_t0, s_t1;        // us: START, END
    // the receive
    uint32_t chunks, filled;    // chunks it reads; put into NS_RX so far
    uint16_t r_next;            // the receive pattern's next word to put in
    uint32_t r_reads;           // window reads seen
    uint32_t r_t0, r_t1;        // us: the first window read, the last
    bool r_seen;
    // the result: FAIL's four values (chunk, word, got, want), as they come
    uint16_t f[4];
    uint8_t f_n;
    uint32_t t_start, t_last;   // us: the program's start; its last sign of life (a say read, a phase)
    uint32_t reads0, late0;     // rom_bus_reads() and rom_bus_late() at the start
    uint32_t late_sent, late_res;   // rom_bus_late() at the send's end and at the result (where a late read fell)
    uint32_t busy_us_max;       // the longest the drain was away from the log at once (LED, link), us
} netspike_t;

// The state, at the start of the table's scratch area (aligned; the menu's place: never both at once).
netspike_t *netspike_state(void);

// Puts the program into the table: words 0-3 and the block, its parameters for kb KB each way (NS_ACK, NS_SEQ,
// NS_DONE cleared). At the trap's catch, the CPU parked in the catch code (nowhere in the block).
void netspike_install(uint32_t kb);

// Words sent and chunks received for kb KB each way (kb rounded up to whole 2 KB chunks for the receive).
uint32_t netspike_send_words(uint32_t kb);
uint32_t netspike_chunks(uint32_t kb);

// The program has started (its first fetch in the block): the state set up. us: now; reads, late: the bus's counters.
void netspike_start(netspike_t *r, uint32_t kb, uint32_t us, uint32_t reads, uint32_t late);

// The adapter logs every read now (the drain runs): NS_ACK, the program may send.
void netspike_logging(netspike_t *r);

// One ROM read at word index idx, at time us, in the order the bus saw them (every read: from the log on the
// adapter, from the emulator in the model). Not MAGIC (romswitch hands over there).
void netspike_read(netspike_t *r, uint32_t idx, uint32_t us);

// The log lost n reads (its FIFO was full): counted as errors while the send runs (between phases it is only the
// program polling); in the result, FAIL's values are taken again from its next turn.
void netspike_lost(netspike_t *r, uint32_t n);

// Runs the send's check (and the receive's window path) over a few words on a state of its own (on the stack), so its code is in the XIP cache before
// the send starts: a cache miss there costs about a microsecond, and the log holds 8 reads (~4.5 us).
void netspike_warm(void);

// True while a measured phase runs (the send, the receive): the adapter's loop serves the link and the LED only every
// NS_TIMED_BUSY_US then (the log holds 8 data words, ~40 us of them), as against every ms between phases.
bool netspike_timed(const netspike_t *r);
#define NS_TIMED_BUSY_US 10000u

// The drain was away from the log for us (the LED, the link): the longest is logged.
static inline void netspike_busy(netspike_t *r, uint32_t us) { if (us > r->busy_us_max) r->busy_us_max = us; }

// A measured phase that has run this long is given up (the program lost): the loop goes back to its housekeeping.
#define NS_PHASE_MAX_US 4000000u
void netspike_abort(netspike_t *r, uint32_t us);

// A reset while it ran (the machine quiet): aborted. NS_ACK goes to 0, so the program, started again from its words
// 0-3, waits for it in vain and leaves through FINAL.
void netspike_reset(netspike_t *r);

// The image's words back over the receive window (from flash), before the hand-over (which reloads the rest).
void netspike_restore(const rom_entry_t *e);

// printf's how it went: the send, the receive, and a last line starting "netspike  done" (the console and link.py
// wait for it). reads, late: the bus's counters now.
void netspike_log(const netspike_t *r, uint32_t reads, uint32_t late);
#endif
