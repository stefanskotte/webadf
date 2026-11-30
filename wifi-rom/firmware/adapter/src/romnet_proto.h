#pragma once
/*
 * romnet phase 3: the transport under a running AmigaOS (docs/superpowers/specs/2026-11-30-romnet-design.md, "Phase 3").
 * What the Amiga side (a driver; for now romnettest, firmware/romnet/) and the adapter (romnet.c) agree on. Plain
 * #defines and one inline function, so the Amiga's C includes it too. Word indices are A0-A17 (the ROM space's byte
 * offset / 2); the 68000 reads $F80000 + 2 * index.
 *
 * A SESSION, all of it under Disable() with the driver's code in RAM (so the only ROM reads are the driver's own):
 *   1. KNOCK: two reads in a row, RN_K0 then RN_K1 (nothing between them). PIO1 SM2 watches for exactly that pair
 *      while the OS runs (rom_bus.pio rom_knock), at no cost to the CPU.
 *   2. Wait RN_KNOCK_WAIT_US (a delay loop in RAM: no ROM reads), then UNLOCK: RN_K2..RN_K7, six reads in a row. The
 *      adapter, woken by the knock, logs every read now and opens only if these six are the first six, with no other
 *      read between them.
 *   3. Poll the overlay's STATUS (RN_OV_STATUS) and its check word (RN_OV_CHECK, ~STATUS) until RN_ST_OPEN. Before the
 *      session the overlay is the image's words (padding: nothing reads them).
 *   4. Any number of UP and DOWN exchanges, then LOCK: read RN_SAY_LOCK, and poll STATUS until it reads the image's own
 *      word again (the driver read it before the knock); then Enable().
 * A session carries any number of frames each way (phase 3b), within RN_SESSION_MAX_US and RN_IDLE_US: the driver may
 * send UP frames and take DOWN frames in any order, so the main board's link work overlaps the Amiga's reads.
 * The Amiga's check on this hop is rn_sum (below: two 16-bit running sums, a few cycles a word on a 68000, where a
 * CRC-32 costs ~80 cycles a byte); the adapter turns it into the link's CRC-32 and back, so every hop is checked.
 * UP (a frame Amiga -> main board): read RN_SAY_UPREQ, poll for RN_ST_UPGO (or RN_ST_BUSY: the last one isn't out on
 *   the link yet; take DOWN frames meanwhile, or ask again). Then the frame as reads of the send window, RN_WIN + v for
 *   each 16-bit v: useq (low 8 bits), len (bytes, <= RN_MTU), the data as big-endian words (the last byte padded with
 *   0), then rn_sum of those words (useq, len, data) as two words, high first; then RN_SAY_UPEND, and poll for
 *   RN_ST_UPOK + useq (taken) or RN_ST_UPBAD + useq (its sum or length didn't check: send it again).
 * DOWN (a frame main board -> Amiga): read RN_SAY_DOWNREQ, poll for RN_ST_DOWN + 0 (piece 0 is in) or RN_ST_NODOWN
 *   (none came in RN_DOWN_WAIT_US); or RN_SAY_DOWNPOLL, which answers NODOWN at once when none is in (streaming), or
 *   RN_ST_DOWNSOON when none is in yet but the main board has one waiting (it sends it once a POLL's answer has told
 *   it the session is open: within a few POLLs; say DOWNPOLL again, up to RN_DOWN_WAIT_US). A
 *   piece: RN_OV_COUNT words of data at RN_OV_DATA. The pieces together are: dseq (one word, low 8 bits), dlen (one
 *   word), the data (big-endian words), rn_sum of those words (two words, high first).
 *   After piece p, read RN_SAY_NEXT0 + (p & 1); poll for RN_ST_DOWN + p + 1. After the last, RN_SAY_DOWNOK (the CRC
 *   checked) or RN_SAY_DOWNBAD; the main board learns which (it sends a frame again until delivered).
 * RESULT (for the adapter's log): RN_SAY_RESULT, then three send-window reads: frames tried, frames echoed right,
 *   frames wrong (each up to 65535).
 * Anything else read while a session is open (an interrupt's code, a crash's handler, a reset's vector fetch) ends it
 * at once: the overlay goes back to the image's words. So does RN_IDLE_US with no read at all, or RN_SESSION_MAX_US.
 */
#define RN_K0          0x0A5C3u   // the knock: these two reads in a row (RN_K1 is RN_K0's 18 bits reversed, which the
#define RN_K1          0x30E94u   // state machine checks with one mov)
#define RN_K2          0x33061u   // the unlock: these six in a row, after the knock
#define RN_K3          0x24F97u
#define RN_K4          0x34DAEu
#define RN_K5          0x05680u
#define RN_K6          0x31082u
#define RN_K7          0x029B4u
#define RN_KNOCK_WAIT_US 2000     // the driver's wait between the knock and the unlock
#define RN_UNLOCK_US     20000    // the adapter's: the unlock must come within this of the knock

#define RN_WIN         0x10000u   // the send window, word index (64 K words, A16 = 1, A17 = 0: the phase-1 spike's)
#define RN_SAY         0x0FE00u   // the say words: RN_SAY + code
#define RN_SAY_UPREQ   1
#define RN_SAY_UPEND   2
#define RN_SAY_DOWNREQ 3
#define RN_SAY_NEXT0   4          // + (piece & 1)
#define RN_SAY_DOWNOK  6
#define RN_SAY_DOWNBAD 7
#define RN_SAY_LOCK    8
#define RN_SAY_RESULT  9
#define RN_SAY_DOWNPOLL 10
#define RN_SAY_UPWAIT  11         // RN_ST_UPCLEAR once no UP frame waits for the link (else RN_ST_BUSY): before a LOCK
// INFO (romnet phase 5): the driver says who it is and how it runs, RN_INFO_WORDS send-window reads after it: its build
// id (two words, high first: a hash of its sources, build.sh), then its counters (16 bits, wrapping): turns on a VBL,
// on its follow-on timer, on a write, on a read waiting; sessions its budget cut with work left; datagrams waiting for a
// read... now busy -> idle transitions; follow-on timer requests sent; a DOWN piece's measured cost (64 us ticks); then its longest session (64 us
// ticks): in all, opening it (knock, wait, unlock, OPEN), its UPs, its DOWNs, closing it (UPWAIT, LOCK); and an UP's
// measured cost (ticks; bit 15: the knock's wait under Disable(), the adapter closing on the OS's reads). The adapter
// keeps the last for NET STATS (`rom xfer stats`). Every 16th session, from a driver that knows its adapter has it.
#define RN_SAY_INFO    12
// A DOWN not finished when a session ends (never asked for, or read in part) is held, its POLL's answer waiting, for
// up to this long (us); the next session's DOWNPOLL (or DOWNREQ) gets it back at the piece it stopped at (DOWN + p).
// Past it, refused (the main board sends it again; its POLL waits 200 ms for an answer). Bench 2026-11-30: a full DOWN
// took 7.3 ms of interrupts off on the A500+; read in parts over sessions it needn't, and none is refused "late".
#define RN_HOLD_US     100000
#define RN_INFO_WORDS  34   // (16: the driver's longest wake latency (64 us lines); 17-22 from the last INFO window (16
                            //  turns) that moved 1 KB or more, so `rom xfer stats` after a copy shows the copy, not the
                            //  idle after it: the wake latency's sum and count, the idle task's loops / 16 and the
                            //  frames, lines with a session open and bytes it moved / 64; 23-25 since the driver started:
                            //  datagrams the stack refused (no buffer: lost after the board was told they came), writes
                            //  that failed (an UP lost), DOWN piece waits that ran out; 26-27 the idle task's loops / 16
                            //  and the frames of this window, whatever it moved: the idle baseline; 28-33 the cost
                            //  breakdown in the window 17-22 come from (64 us lines): reading DOWN pieces from the window,
                            //  DOWNPOLL and the short wait for a DOWN said coming, placing a partial frame's data, the
                            //  file channel's copies outside the sessions; then the pieces read and the sessions)
// The record's form (bench 2026-11-30: a 20-word adapter waited out a 16-word driver's INFO): RN_SAY_INFO, then its
// word count (<= RN_INFO_MAX), then the words. A first word over RN_INFO_MAX is an older driver's 16-word record without
// a count (its build id's high half). Any SAY read ends an INFO in progress.
#define RN_INFO_MAX    34
#define RN_SESSION_HARD 140   // the driver: no wait in a session goes past this from its start (64 us ticks, 9 ms)
                                  // (an UP the main board hasn't taken by then would be dropped)
#define RN_SAY_COUNT   16

// The overlay (the only words the session changes), found the same way by both sides (rn_overlay below).
#define RN_OV_STATUS   0          // word offsets in it
#define RN_OV_CHECK    1          // ~STATUS while it is the adapter's
#define RN_OV_COUNT    2          // data words in this piece
#define RN_OV_DATA     3
#define RN_OV_MIN      16         // fewer words of padding than this: no session on this image
#define RN_OV_MAX      256

#define RN_ST_OPEN     0x5201u
#define RN_ST_UPGO     0x5202u
#define RN_ST_BUSY     0x5203u
#define RN_ST_NODOWN   0x5204u
#define RN_ST_UPCLEAR  0x5205u
#define RN_ST_DOWNSOON 0x5206u
#define RN_ST_UPCLEAR_DOWN 0x5207u   // UPWAIT's UPCLEAR, and a DOWN is in or the main board holds one (more to come)
#define RN_ST_OPEN_KT  0x5208u   // OPEN, from an adapter that lets the OS's reads by between the knock and the unlock (the
                                 // driver may then wait out RN_KNOCK_WAIT_US with interrupts on; romnet phase 5)
#define RN_HARD_TICKS 47             // the driver: every wait ends this far (64 us ticks, 3 ms) past a session's budget
#define RN_ST_UPOK     0x5300u    // + useq
#define RN_ST_UPBAD    0x5400u    // + useq
#define RN_ST_DOWN     0x5600u    // + piece (low 8 bits)

// rn_sum: over 16-bit words, a = the sum of the words, b = the sum of the a's, both mod 2^16; (b << 16) | a. A word
// wrong, missing, doubled or out of place changes it.
static inline unsigned long rn_sum_step(unsigned long s, unsigned w) {
    unsigned a = (unsigned)((s + w) & 0xffffu), b = (unsigned)(((s >> 16) + a) & 0xffffu);
    return (unsigned long)b << 16 | a;
}

// The driver's clocks (romnettest). DateStamp stops under Disable(). The CIAs' 24-bit time-of-day counters count in
// hardware whatever the interrupts do: CIA-B's horizontal syncs (64 us each on PAL), but the OS sets it back while it
// runs (bench 2026-11-30: a run's end read 140 ticks before its start), so it times only what runs under Disable();
// CIA-A's vertical syncs (20000 us on PAL), for a whole run. rn_tod_ms: ms between two readings of tick_us ticks; *ok
// false if the counter went backwards (the difference over half its range: never a time).
static inline unsigned long rn_tod_ms(unsigned long t0, unsigned long t1, unsigned long tick_us, int *ok) {
    unsigned long d = (t1 - t0) & 0xFFFFFFul;
    *ok = d < 0x800000ul;
    return *ok ? d / 1000ul * tick_us + d % 1000ul * tick_us / 1000ul : 0;   // (in 32 bits, as on the 68000)
}
static inline unsigned long rn_hsync_ms(unsigned long t0, unsigned long t1) { int ok; return rn_tod_ms(t0, t1, 64, &ok); }

#define RN_MTU         576        // a frame's data, at most: it goes on the link in one answer (link.h LINK_TX_MAX 600)
#define RN_DOWN_WAIT_US 30000     // DOWNREQ: how long the adapter waits for the main board's frame
#define RN_IDLE_US     50000      // a session with no read this long has lost its driver (or the Amiga was reset)
#define RN_SESSION_MAX_US 1000000

/*
 * The overlay: where the session's status words and the down pieces go. Only words nothing reads while the OS runs:
 *   - a 256 KB image (mirrored in the 512 KB space): RN_OV_MIRROR..+RN_OV_MAX in the half the CPU never runs (the
 *     image runs at $FC0000, A17 = 1; its copy at $F80000 is read only at a reset's vector fetch, words 0-3);
 *   - a 512 KB image: the run of 0xFFFF padding that ends at most two words before the ROM's checksum (word 0x3FFF4,
 *     byte $7FFE8), its last min(run, RN_OV_MAX) words, if the run is RN_OV_MIN or more. (3.1 A1200: 42 words; 3.1
 *     A4000 2628; 3.2 7098; 2.0 A500 1138.) Shorter: no session (the adapter never opens; the driver says why).
 * word(i) reads word i of the image as the 68000 sees it. Returns the overlay's first word index and *n its length, or
 * 0 with *n 0 for none.
 */
#define RN_OV_MIRROR   0x08000u
#define RN_CHECKSUM_W  0x3FFF4u
static inline unsigned long rn_overlay(unsigned (*word)(void *ctx, unsigned long i), void *ctx, int is256,
                                       unsigned *n) {
    *n = 0;
    if (is256) { *n = RN_OV_MAX; return RN_OV_MIRROR; }
    unsigned long end = RN_CHECKSUM_W;   // one past the run's last word
    for (int skip = 0; skip < 2 && word(ctx, end - 1) != 0xFFFFu; skip++) end--;
    unsigned long i = end;
    while (i > RN_CHECKSUM_W - 0x4000u && word(ctx, i - 1) == 0xFFFFu && end - i < RN_OV_MAX) i--;
    if (end - i < RN_OV_MIN) return 0;
    *n = (unsigned)(end - i);
    return i;
}

/*
 * The link's side (adapter link.c, proto 9): NET 0x19, between the main board and the adapter, little-endian.
 *   0x19 1 POLL uack u8, dlen u16 [, dseq u8, data[dlen], crc u32 (CRC-32 of dseq and data)] [, waiting u8]
 *      waiting (optional): the DOWN frames the main board holds besides this one (bench 2026-11-30: a driver's
 *      session with nothing to send ended before the main board, which learns of a session from a POLL's answer, could
 *      bring the frame waiting for it; with this the adapter answers its DOWNPOLL "soon", not "none").
 *      uack: the next UP sequence number the main board wants (it has every one before): the adapter drops the UP frame
 *      it holds once uack is past it. dlen not 0: a DOWN frame for the Amiga, taken only while a session is open and
 *      no other DOWN waits (else answered at once with RN_NF_REFUSED); taken, the answer waits until the Amiga has it
 *      (RN_NF_DELIVERED) or the session has ended without it (RN_NF_REFUSED): a few ms.
 *      -> flags u8 (RN_NF_*), useq u8, ulen u16, then with RN_NF_UP data[ulen] and crc u32 (CRC-32 of useq and data,
 *         the Amiga's own, checked by the adapter).
 *   0x19 2 STATS -> knocks, sessions, ups, upbad, downs, downbad, strays (u32 each), state u8, end u8, updrop u32 (UP
 *      frames dropped at a session's end, not taken), then (romnet phase 5) session us sum, longest, frames sum, most,
 *      gaps < 6 ms, < 25, < 110, more, DOWNs refused for no session, another in, late, check (u32 each)
 * Other commands answer BUSY only while a session is open (their answers would go where the UP frame is written): a
 * few ms at a time while a driver runs, a second at the most. An UP frame not taken by the session's end is dropped.
 */
#define RN_LINK_CMD    0x19
#define RN_LINK_POLL   1
#define RN_LINK_STATS  2
#define RN_NF_OPEN      0x01   // a session is open
#define RN_NF_UP        0x02   // an UP frame follows
#define RN_NF_DELIVERED 0x04   // the DOWN frame sent went to the Amiga, checked
#define RN_NF_REFUSED   0x08   // ... didn't (no session, another waits, its CRC, the Amiga's check): send it again
#define RN_NF_WANTED    0x10   // the Amiga is waiting for a DOWN frame
