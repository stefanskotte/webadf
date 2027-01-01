/*
 * romnet.device: a SANA-II driver for romnet (docs/superpowers/specs/2026-11-30-romnet-design.md, "Phase 4"): IPv4
 * through the Kickstart ROM socket to the wifirom main board, which routes it onto its Wi-Fi (`rom net on`).
 *
 * Raw IP on a point-to-point link: S2WireType_SLIP, no hardware address, packet type 2048 (IP) only, MTU 576. The
 * Amiga is 10.42.0.2, its gateway and DNS 10.42.0.1 (the main board; the addresses never change: it NATs).
 *
 * One unit (0). A task of its own moves the frames: woken by a vertical-blank interrupt server (every frame while
 * there is traffic and 200 ms after, every fifth when idle) and by every write. Each turn: the writes' data copied into its own buffers
 * (the stack's CopyFromBuff: outside the session), then one session (rn_client.c: Disable(), knock, unlock, every
 * write UP, every waiting datagram DOWN, UPWAIT, LOCK, Enable(); nothing in ROM is called inside it), then the writes
 * replied to and the datagrams copied to the stack's reads (CopyToBuff).
 *
 * Built by ../build.sh with the toolchain the repo pins (m68k-amigaos-gcc, libnix, no startup code).
 */
#include <exec/types.h>
#include <exec/devices.h>
#include <exec/errors.h>
#include <exec/execbase.h>
#include <exec/interrupts.h>
#include <exec/memory.h>
#include <exec/resident.h>
#include <exec/tasks.h>
#include <hardware/intbits.h>
#include <devices/sana2.h>
#include <devices/timer.h>
#include <dos/dos.h>
#include <utility/tagitem.h>
#include <proto/exec.h>
#include <string.h>
#include "rn_client.h"
#include "rn_stream.h"
#include "rn_stream_dev.h"
#include "rn_copy68k.h"
#include "rn_link.h"

#define NAME    "romnet.device"
#define VERSION 1
#define REVISION 3
#define IDSTRING "romnet.device 1.3 (1.1.2027) wifirom"

// The first code in the file: run as a program, it does nothing.
int __start(void) { return -1; }

struct ExecBase *SysBase;

#define RX_MAX 8   // datagrams a session takes down at most (each RN_MTU bytes)
#define TX_MAX 8   // writes a session sends at most
#define BUSY_TURNS 25   // every VBL for this many VBLs (500 ms) after a turn that moved anything (a transfer's lulls)
// A session's frame work stops after this (64 us ticks), so its Disable() stays short: ~2 ms of knock wait, this, and
// the close (bench 2026-11-30: 60-90 ms with interrupts off, 8 DOWNs waited for one by one). What it leaves goes in
// the next turn, MORE_US later (the others run meanwhile).
#define SESSION_TICKS 86   // 5.5 ms
#define WHY_VBL 1
#define WHY_WRITE 2
#define WHY_READ 4
#define WHY_STREAM 8
#ifndef RN_BUILD_ID
#define RN_BUILD_ID 0   // build.sh: the first 32 bits of a SHA-256 of the driver's sources
#endif
#define MORE_US 1000   // (bench 2026-11-30: 4 ms left the cadence VBL-bound)

struct opener {   // one per OpenDevice: the stack's buffer functions
    struct MinNode node;
    APTR copy_to, copy_from;
};

struct rnbase {
    struct Device dev;
    BPTR seglist;
    struct MinList reads, writes, events, orphans;
    struct Task *task;
    APTR stack;
    BYTE sig_work, sig_quit;
    volatile UBYTE stop, busy, online;
    UWORD vbl_count;
    struct Interrupt vbl;
    rn_client_t c;
    BOOL have_overlay;
    rnl_t link;         // whether sessions get anywhere, and when the next may be tried (rn_link.h)
    ULONG none_at;      // the last full look for a wifirom found none: when, in system seconds (0: not so; board_there)
    struct Task *closer;    // who waits in stop_task (SIGF_SINGLE) for the tasks to leave
    BOOL closing;           // the last close is at it
    BOOL more;          // the last turn left work (writes not tried, the budget spent): the next comes on the timer
    volatile BOOL hot;  // the last turn moved a frame or left work: the VBL turns stay every frame (the VBL server)
    ULONG ses_lines, ses_bytes;   // since the last INFO: lines with a session open (interrupts off), bytes it moved
    // INFO 17-22 from the last window (16 turns) that moved 1 KB or more (bench 634a5cda: `rom xfer stats` after a copy
    // showed the idle after it: 97% idle, and no CPU per KB at all, as that window moved nothing)
    ULONG acc[12];          // busy_w's sums over the transfer (the windows that moved 1 KB or more), and its idle mark
    UWORD acc_idle;
    BOOL acc_full;
    uint16_t busy_w[12];   // (6-11: the cost breakdown, the same window: rn_client.h t_*, the file channel's copies)
    ULONG st_lines;        // the file channel's copies outside the sessions (frames into its buffer, its buffer into
                           // Transfer's reads), lines since the last INFO
    uint32_t last_rom, last_soon, last_place, last_pieces, last_sessions;
    UWORD n_rxdrop, n_txfail;   // datagrams the stack refused (CopyToBuff failed), had no reader for, or fell behind on
                                // (a full queue's oldest half), all lost after the board was told they
                                // came, as TCP sees it); writes tried that failed (an UP lost)
    UBYTE open_fails;   // sessions in a row that didn't open after a knock with interrupts on (3: knock under Disable)
    struct timerequest *kreq;   // the knock's wait (timer.device, its own port): the task sleeps through it
    volatile UBYTE why; // what woke the task since its last turn: WHY_* (the VBL server, BeginIO)
    // How it runs, for the board (INFO every 16th session; `rom xfer stats`): turns by what woke them, sessions the
    // budget cut with work left, the most datagrams waiting for a read.
    UWORD n_vbl, n_timer, n_write, n_read, n_cut, rx_wait_max, n_turns, n_arms;
    volatile UWORD n_idle;   // busy -> idle (every fifth VBL) transitions (the VBL server; INFO)
    // Where the 68000's time goes (bench 2026-11-30; INFO 16-19): the wake latency (the first signal since the last turn,
    // or the follow-on timer's due time, to the turn's start: beam lines), and an idle task's loops a frame.
    volatile ULONG frames;          // VBLs (the VBL server)
    volatile ULONG lines_base;      // 312 a VBL (the VBL server adds it: no multiply)
    volatile ULONG t_sig;           // the first wake's time since the last turn (lines: frames x 312 + line), 0 none
    ULONG t_due;                    // the follow-on timer's due time (lines)
    ULONG lat_sum, lat_n, lat_max;
    volatile ULONG idle_loops;      // the idle task's count
    ULONG idle_at, idle_frames;
    struct Task *idle_task;
    APTR idle_stack;
    uint16_t info[RN_INFO_WORDS];
    UBYTE rx[RX_MAX][RN_MTU] __attribute__((aligned(4)));   // datagrams come down, waiting for the stack's reads:
                                                           // rx[0..nrx_wait-1] (aligned: rnc_down puts words in)
    uint16_t rx_len[RX_MAX];
    int nrx_wait;
    UWORD n_ip;   // the stack's openers of unit 0 (Roadshow): none, and a datagram that comes down has no reader
    UBYTE tx[TX_MAX][RN_MTU];
    struct IOSana2Req *tx_ior[TX_MAX];   // (NULL: a file-channel frame, no write behind it)
    uint16_t txl[TX_MAX];
    // The file channel (option c, rn_stream.h; unit 1): its endpoint and buffers (allocated at the first LISTEN),
    // Transfer's commands waiting for the task, and those waiting for data, a connection or room.
    struct rnstream *st;
    struct MinList scmds, sreads, saccepts, swrites;
    BOOL st_told;          // the open connection was told to an ACCEPT
    ULONG st_listen_at;    // (frames) LISTEN said last
    struct Sana2DeviceStats stats;
    ULONG dropped;
};

static struct rnbase *RB;   // (the one device base: the task and the interrupt find it here)

// The file channel's state (allocated once, at the first LISTEN: not in the device base, which every opener of a
// network interface pays for)
struct rnstream { rns_t s; UBYTE tbuf[4096], rbuf[16384]; };

// ---- the stack's buffer functions: called with to in a0, from in a1, n in d0 (SANA-II)
static BOOL call_copy(APTR fn, APTR to, APTR from, ULONG n) {
    register APTR a0 __asm("a0") = to;
    register APTR a1 __asm("a1") = from;
    register ULONG d0 __asm("d0") = n;
    register APTR a2 __asm("a2") = fn;
    __asm volatile("jsr (%4)" : "+r"(d0), "+r"(a0), "+r"(a1) : "0"(d0), "a"(a2) : "d1", "cc", "memory");
    return (BOOL)(d0 != 0);
}

// ---- the session's ROM reads, clock and hot loops (no ROM code: all here, in RAM)
#define ROM ((volatile UWORD *)0xF80000)
static uint16_t c_rd(rn_client_t *c, uint32_t idx) { (void)c; return ROM[idx]; }
// The beam's line, 0-311 (PAL): V8 from VPOSR, V7-V0 from VHPOSR, read again until VPOSR agrees on both sides (the line
// may turn over between the two words). now_lines: lines since the device started (the VBL server's frames x 312).
static unsigned c_line(rn_client_t *c) {
    (void)c;
    volatile UWORD *v = (volatile UWORD *)0xDFF004;
    UWORD a, h, b;
    do { a = v[0]; h = v[1]; b = v[0]; } while ((a ^ b) & 1);
    return (unsigned)((a & 1u) << 8 | h >> 8);
}
// (No 32-bit multiply or divide anywhere in this device, sessions or not: libnix does them through utility.library, which
// nothing opens in a -nostartfiles device; bench 2026-11-30, 945b55d8: frames x 312 here crashed the Amiga, 8000 0003.)
static ULONG now_lines(void) { return RB->lines_base + c_line(NULL); }
static void woke(void) { if (!RB->t_sig) RB->t_sig = now_lines() | 1; }   // (interrupts or BeginIO: the first only)

static uint32_t c_up(rn_client_t *c, const uint16_t *src, unsigned n, uint32_t s) {   // 52 cycles a word
    (void)c;
    if (!n) return s;
    register const uint16_t *a1 __asm("a1") = src;
    register volatile UWORD *a0 __asm("a0") = ROM + RN_WIN;
    register ULONG d2 __asm("d2") = s & 0xffff, d3 __asm("d3") = s >> 16;
    register ULONG d7 __asm("d7") = (ULONG)n - 1;
    __asm volatile(
        "1: moveq #0,%%d0\n"
        "   move.w (%0)+,%%d0\n"
        "   add.w %%d0,%2\n"
        "   add.w %2,%3\n"
        "   add.l %%d0,%%d0\n"
        "   tst.w 0(%1,%%d0.l)\n"
        "   dbf %4,1b\n"
        : "+a"(a1), "+a"(a0), "+d"(d2), "+d"(d3), "+d"(d7) : : "d0", "cc", "memory");
    return (d3 & 0xffff) << 16 | (d2 & 0xffff);
}
static uint32_t c_down(rn_client_t *c, uint32_t idx, uint16_t *dst, unsigned n, uint32_t s) {   // rn_copy68k.h
    (void)c;
    return rn_down_words68k(ROM + idx, dst, n, s);
}

static BOOL rom_is_256(void) {
    for (ULONG i = 0x80; i < 0x480; i++) if (ROM[i] != ROM[i + 0x20000]) return FALSE;
    return TRUE;
}

// exec's lists (NewList is amiga.lib's: inline here)
static void new_list(struct List *l) {
    l->lh_Head = (struct Node *)&l->lh_Tail;
    l->lh_Tail = NULL;
    l->lh_TailPred = (struct Node *)&l->lh_Head;
}

// ---- requests
static void reply(struct IOSana2Req *ior, BYTE err, ULONG werr) {
    ior->ios2_Error = err;
    ior->ios2_WireError = werr;
    if (!(ior->ios2_Req.io_Flags & IOF_QUICK)) ReplyMsg(&ior->ios2_Req.io_Message);
}

static void abort_list(struct MinList *l, BYTE err, ULONG werr) {
    struct IOSana2Req *ior;
    Disable();
    while ((ior = (struct IOSana2Req *)RemHead((struct List *)l))) { Enable(); reply(ior, err, werr); Disable(); }
    Enable();
}

// A request the task took off its list and can't finish now: back in a list (at its head or its tail), unless it was
// aborted meanwhile (dev_abortio marks it), then it ends here. FALSE: it ended.
static BOOL put_back(struct MinList *l, struct IOSana2Req *ior, BOOL head) {
    Disable();
    if (ior->ios2_Error == IOERR_ABORTED) { Enable(); reply(ior, IOERR_ABORTED, 0); return FALSE; }
    if (head) AddHead((struct List *)l, (struct Node *)ior); else AddTail((struct List *)l, (struct Node *)ior);
    Enable();
    return TRUE;
}

static void event(ULONG ev) {   // the S2_ONEVENTs waiting for one of these
    Disable();
    struct IOSana2Req *ior = (struct IOSana2Req *)RB->events.mlh_Head, *next;
    while ((next = (struct IOSana2Req *)ior->ios2_Req.io_Message.mn_Node.ln_Succ)) {
        if (ior->ios2_WireError & ev) {
            Remove((struct Node *)ior);
            ior->ios2_WireError = ev;
            ior->ios2_Error = 0;
            ReplyMsg(&ior->ios2_Req.io_Message);
        }
        ior = next;
    }
    Enable();
}

// ---- the unit task

void vbl_c(void);
__attribute__((used)) void vbl_c(void) {
    if (!RB || !RB->task) return;
    // busy counts VBLs down, not turns (bench 2026-11-30: counted by turns, 25 empty turns between a transfer's bursts
    // took well under 500 ms, and the next came at the idle pace)
    RB->frames++;
    RB->lines_base += 312;
    if (RB->busy && !--RB->busy) RB->n_idle++;
    // Busy: every VBL only while turns move frames or more is coming (RB->hot); else every fourth while busy, every fifth
    // idle (bench 2026-11-30, 7751ee62: 1321 VBL turns, most of them empty sessions, each paid with interrupts off on a
    // 68000 with none to spare)
    UWORD every = RB->busy ? (RB->hot ? 1 : 4) : 5;
    if (++RB->vbl_count >= every) { RB->vbl_count = 0; RB->why |= WHY_VBL; woke(); Signal(RB->task, 1UL << RB->sig_work); }
}
// The interrupt server: registers kept, Z set (the chain goes on).
extern void vbl_server(void);
__asm(".text\n.even\n_vbl_server:\n movem.l d2-d7/a2-a4,-(sp)\n jsr _vbl_c\n movem.l (sp)+,d2-d7/a2-a4\n moveq #0,d0\n rts\n");

// One turn: the writes in, one session, the results out.
// One session: the writes UP, the waiting datagrams DOWN (up to RX_MAX). Called under Disable(): nothing it reaches may be
// in ROM (no library call, no libnix 32-bit multiply or divide helper); build.sh checks the code. Returns how many came.
static __attribute__((noinline)) int ses_turn(struct rnbase *b, int ntx, BOOL *sent, int *ntried) {
    bool ok[TX_MAX];   // (b->txl as it is: a loop copying it compiles to memcpy, exec's CopyMem: ROM)
    // Down only as many as there is room for beside those still waiting for a read (each one taken is acknowledged to
    // the main board: one with nowhere to go would be lost, and TCP waits out a retransmission for it).
    int nrx = rnc_turn(&b->c, b->tx, b->txl, ntx, ok, b->rx + b->nrx_wait, b->rx_len + b->nrx_wait, RX_MAX - b->nrx_wait,
                       SESSION_TICKS, ntried);
    if (nrx < 0 && b->open_fails < 255) b->open_fails++;   // (counted for INFO only)
    for (int i = 0; i < ntx; i++) sent[i] = ok[i];
    return nrx < 0 ? 0 : nrx;
}

// The datagrams that came down, to the stack's reads, oldest first; those with no read yet wait (rx[], in order) for
// the next ones: a CMD_READ arriving wakes the task for them (bench 2026-11-30: Roadshow posts a few reads; a session
// takes up to RX_MAX datagrams, and those beyond the reads were dropped, after the main board had been told they
// arrived: TCP crawled at ~14 KB/s on retransmissions).
static void deliver(struct rnbase *b) {
    int i = 0;
    for (; i < b->nrx_wait; i++) {
        Disable();
        struct IOSana2Req *ior = (struct IOSana2Req *)RemHead((struct List *)&b->reads);
        if (!ior) ior = (struct IOSana2Req *)RemHead((struct List *)&b->orphans);
        Enable();
        if (!ior) break;
        struct opener *o = ior->ios2_BufferManagement;
        ior->ios2_PacketType = 2048;
        ior->ios2_DataLength = b->rx_len[i];
        memset(ior->ios2_SrcAddr, 0, sizeof ior->ios2_SrcAddr);
        memset(ior->ios2_DstAddr, 0, sizeof ior->ios2_DstAddr);
        if (call_copy(o->copy_to, ior->ios2_Data, b->rx[i], b->rx_len[i])) { b->stats.PacketsReceived++; reply(ior, 0, 0); }
        else { if (b->n_rxdrop != 0xffff) b->n_rxdrop++; reply(ior, S2ERR_NO_RESOURCES, S2WERR_BUFF_ERROR); }
    }
    if (!i) return;
    for (int j = i; j < b->nrx_wait; j++) { memcpy(b->rx[j - i], b->rx[j], b->rx_len[j]); b->rx_len[j - i] = b->rx_len[j]; }
    b->nrx_wait -= i;
}

static BOOL board_there(struct rnbase *b);

// ---- the file channel (unit 1: Transfer's commands, rn_stream_dev.h)

static void st_reply(struct IOStdReq *io, BYTE err) {
    io->io_Error = err;
    if (!(io->io_Flags & IOF_QUICK)) ReplyMsg(&io->io_Message);
}
static struct IOStdReq *st_take(struct MinList *l) {
    Disable();
    struct IOStdReq *io = (struct IOStdReq *)RemHead((struct List *)l);
    Enable();
    return io;
}
static void st_abort(struct MinList *l, BYTE err) { for (struct IOStdReq *io; (io = st_take(l));) st_reply(io, err); }

// The connection's news to Transfer's requests: data to READs, the connection to an ACCEPT, room to WRITEs; a READ
// once the connection is over (and all of it read) ends with RNS_ERR_CLOSED.
static void st_serve(struct rnbase *b) {
    struct rnstream *st = b->st;
    if (!st) return;
    rns_t *s = &st->s;
    if (s->state == RNS_OPEN && !b->st_told) {
        struct IOStdReq *io = st_take(&b->saccepts);
        if (io) { io->io_Actual = s->conn; b->st_told = TRUE; st_reply(io, 0); }
    }
    // (off the list while it is worked on, or an AbortIO meanwhile would end it under our hands: put_back)
    for (struct IOStdReq *io; (io = st_take(&b->swrites));) {
        if (s->state != RNS_OPEN || !b->st_told) { st_reply(io, RNS_ERR_CLOSED); continue; }
        io->io_Actual += rns_write(s, (const uint8_t *)io->io_Data + io->io_Actual, io->io_Length - io->io_Actual);
        if (io->io_Actual >= io->io_Length) { st_reply(io, 0); continue; }
        if (put_back(&b->swrites, (struct IOSana2Req *)io, TRUE)) break;
    }
    for (struct IOStdReq *io; (io = st_take(&b->sreads));) {
        ULONG k = b->st_told ? rns_read(s, io->io_Data, io->io_Length) : 0;
        if (k) { io->io_Actual = k; st_reply(io, 0); continue; }
        if (b->st_told && (s->state != RNS_OPEN || s->fin_rcvd)) { io->io_Actual = 0; st_reply(io, RNS_ERR_CLOSED); continue; }
        if (put_back(&b->sreads, (struct IOSana2Req *)io, TRUE)) break;
    }
    if (s->state != RNS_OPEN && b->st_told && !b->sreads.mlh_Head->mln_Succ) b->st_told = FALSE;   // (told it ended: next)
}

// Transfer's commands, in the task (BeginIO queued them): LISTEN allocates the channel; the rest wait in their lists.
static void st_commands(struct rnbase *b) {
    for (struct IOStdReq *io; (io = st_take(&b->scmds));) {
        switch (io->io_Command) {
        case RNS_CMD_LISTEN:
            if (!b->have_overlay) { st_reply(io, RNS_ERR_NOLINK); break; }
            if (!board_there(b)) { st_reply(io, RNS_ERR_NOBOARD); break; }
            if (!b->st) {
                b->st = AllocMem(sizeof *b->st, MEMF_PUBLIC | MEMF_CLEAR);
                if (!b->st) { st_reply(io, IOERR_OPENFAIL); break; }
                rns_init(&b->st->s, b->st->tbuf, sizeof b->st->tbuf, b->st->rbuf, sizeof b->st->rbuf, 25);   // (rto: VBLs)
                b->st->s.lazy_ack = TRUE;   // (every UP costs the 68000: the window's updates acknowledge)
            }
            rns_listen(&b->st->s);
            b->st_listen_at = b->frames;
            st_reply(io, 0);
            break;
        case RNS_CMD_UNLISTEN:
            if (b->st) { rns_unlisten(&b->st->s); rns_reset(&b->st->s); }
            b->st_told = FALSE;
            st_abort(&b->sreads, IOERR_ABORTED); st_abort(&b->saccepts, IOERR_ABORTED); st_abort(&b->swrites, IOERR_ABORTED);
            st_reply(io, 0);
            break;
        case RNS_CMD_CLOSE:
            if (b->st) rns_close(&b->st->s);
            st_reply(io, 0);
            break;
        case RNS_CMD_ACCEPT: io->io_Actual = 0; put_back(&b->saccepts, (struct IOSana2Req *)io, FALSE); break;
        case RNS_CMD_READ: io->io_Actual = 0; put_back(&b->sreads, (struct IOSana2Req *)io, FALSE); break;
        case RNS_CMD_WRITE: io->io_Actual = 0; put_back(&b->swrites, (struct IOSana2Req *)io, FALSE); break;
        default: st_reply(io, IOERR_NOCMD); break;
        }
    }
    if (b->st && b->st->s.listening && b->st->s.state != RNS_OPEN && b->frames - b->st_listen_at >= 500) {   // (every 10 s)
        rns_listen(&b->st->s);
        b->st_listen_at = b->frames;
    }
    st_serve(b);
}

// The file channel's frames that came down, out of rx[] (the datagrams stay, in order): to the endpoint.
static int st_input(struct rnbase *b, int first, int n) {
    int k = first;
    for (int i = first; i < first + n; i++) {
        if (b->rx_len[i] >= RN_STR_HDR && b->rx[i][0] == RN_STR_TAG) {
            if (b->st) {
                int ev = rns_input(&b->st->s, b->rx[i], b->rx_len[i], b->frames);
                if (ev & RNS_EV_RESET) {   // the old connection is gone: its reads end (a new one may follow at once)
                    for (struct IOStdReq *io; (io = st_take(&b->sreads));) { io->io_Actual = 0; st_reply(io, RNS_ERR_CLOSED); }
                    st_abort(&b->swrites, RNS_ERR_CLOSED);
                    b->st_told = FALSE;
                }
            }
            continue;
        }
        if (k != i) { memcpy(b->rx[k], b->rx[i], b->rx_len[i]); b->rx_len[k] = b->rx_len[i]; }
        k++;
    }
    return k - first;
}

// Is there a wifirom in the socket? A session that opens and closes says so (the adapter answers it alone, the main board
// need not run). Asked before the first real use: with none there, romnet0 doesn't come up and Transfer uses TCP only
// (bench 2026-12-27: "romnet0: up" on an Amiga without one). A few tries: a read of the OS's can spoil one.
// Two tries, five times over a second: the adapter hears a knock only in its main loop, which a flash erase (an image
// being uploaded) holds up for tens of ms and more.
#define PROBE_ROUNDS 5
#define PROBE_TRIES  2
#define PROBE_GAP_US 250000
// None there: remembered this long, and an open meanwhile looks for one round only (no sleep). One AddNetInterface opens
// us up to 5 times (its spellings of our name), and exec's OpenDevice asks some twice: 8 s on the A500 (2026-12-27).
#define PROBE_NONE_SECS 10
static __attribute__((noinline)) BOOL ses_probe(struct rnbase *b) {
    bool none[1];
    int ntried;
    return rnc_turn(&b->c, b->tx, b->txl, 0, none, b->rx, b->rx_len, 0, SESSION_TICKS, &ntried) >= 0;
}
// One timer.device command on the calling task (an opener's, or the driver's own). False: no timer.
static BOOL timer_do(UWORD cmd, struct timeval *tv) {
    struct MsgPort *p = CreateMsgPort();
    struct timerequest *r = p ? (struct timerequest *)CreateIORequest(p, sizeof *r) : NULL;
    BOOL ok = r && OpenDevice((STRPTR)TIMERNAME, UNIT_VBLANK, (struct IORequest *)r, 0) == 0;
    if (ok) {
        r->tr_node.io_Command = cmd;
        r->tr_time = *tv;
        DoIO((struct IORequest *)r);
        *tv = r->tr_time;
        CloseDevice((struct IORequest *)r);
    }
    if (r) DeleteIORequest((struct IORequest *)r);
    if (p) DeleteMsgPort(p);
    return ok;
}
static BOOL nap(ULONG us) {
    struct timeval tv;
    tv.tv_secs = 0; tv.tv_micro = us;
    return timer_do(TR_ADDREQUEST, &tv);
}
// The system's seconds (0: unknown). Set by the user or a clock program at any time: only a small step forward counts.
static ULONG now_secs(void) {
    struct timeval tv;
    tv.tv_secs = tv.tv_micro = 0;
    return timer_do(TR_GETSYSTIME, &tv) ? tv.tv_secs : 0;
}
// It sleeps between its rounds, which breaks exec's Forbid() around an open: dev_open holds the device open meanwhile.
static BOOL board_there(struct rnbase *b) {
    if (!b->have_overlay) return FALSE;
    if (b->link.heard) return TRUE;
    ULONG now = b->none_at ? now_secs() : 0;
    int rounds = now && now - b->none_at < PROBE_NONE_SECS ? 1 : PROBE_ROUNDS;   // (unsigned: a clock set back is not "recent")
    for (int r = 0; r < rounds && !b->link.heard; r++) {
        if (r && !nap(PROBE_GAP_US)) break;
        for (int i = 0; i < PROBE_TRIES && !b->link.heard; i++) {
            Disable();
            // (a session was had already, by the task or another opener: no probe into its knock's wait)
            if (b->c.sessions || ses_probe(b)) b->link.heard = true;
            Enable();
        }
    }
    if (b->link.heard) b->none_at = 0;
    else if (rounds > 1) b->none_at = now_secs();   // (from the last full look: quick ones don't extend it)
    return b->link.heard;
}

static void turn(void) {
    struct rnbase *b = RB;
    int ntx = 0, nrx = 0, nip;
    st_commands(b);
    // Sessions got nowhere lately: none until the next is due (rn_link.h), and no follow-on turn (every VBL turn looks).
    if (b->online && b->have_overlay && !rnl_due(&b->link, b->frames)) {
        b->more = b->hot = FALSE;
        if (b->link.down) abort_list(&b->writes, S2ERR_TX_FAILURE, S2WERR_TOO_MANY_RETRIES);
        deliver(b);
        return;
    }
    // The writes: their data copied in here, outside the session (CopyFromBuff is the stack's code).
    Disable();
    while (ntx < TX_MAX) {
        struct IOSana2Req *ior = (struct IOSana2Req *)RemHead((struct List *)&b->writes);
        if (!ior) break;
        Enable();
        struct opener *o = ior->ios2_BufferManagement;
        if (ior->ios2_PacketType != 2048 || ior->ios2_DataLength > RN_MTU) {
            reply(ior, S2ERR_MTU_EXCEEDED, S2WERR_GENERIC_ERROR);
        } else if (!call_copy(o->copy_from, b->tx[ntx], ior->ios2_Data, ior->ios2_DataLength)) {
            if (b->n_txfail != 0xffff) b->n_txfail++;
            reply(ior, S2ERR_NO_RESOURCES, S2WERR_BUFF_ERROR);
        } else {
            b->txl[ntx] = (uint16_t)ior->ios2_DataLength;
            b->tx_ior[ntx++] = ior;
        }
        Disable();
    }
    Enable();
    nip = ntx;
    if (!b->online || !b->have_overlay) {
        for (int i = 0; i < ntx; i++) reply(b->tx_ior[i], S2ERR_OUTOFSERVICE, S2WERR_UNIT_OFFLINE);
        b->more = b->hot = FALSE;   // (left set, the timer would turn every millisecond for nothing)
        return;
    }
    // The file channel's frames after the datagrams, in the slots left (none if it has nothing to say)
    if (b->st)
        for (size_t n; ntx < TX_MAX && (n = rns_frame(&b->st->s, b->tx[ntx], b->frames)) != 0; ntx++) {
            b->txl[ntx] = (uint16_t)n;
            b->tx_ior[ntx] = NULL;
        }
    BOOL sent[TX_MAX] = {0};
    deliver(b);   // what waits, to reads posted since (a CMD_READ woke this turn, perhaps)
    // No room to take more down, nothing to send: no session, and no follow-on turn either: the next read posted wakes
    // the task (WHY_READ). (Bench c6d75a5a: `more` kept from the last turn re-armed the timer every turn, ~400 empty
    // turns a second, the 68000 0% idle, and Roadshow, starved, never posted the reads that would have emptied it.)
    // The stack behind (its reads not posted): the oldest half dropped, as a NIC's full ring drops, so sessions go on
    // and the file channel's frames still come down (IP's own resends cover the loss)
    if (b->nrx_wait == RX_MAX) {
        int k = RX_MAX / 2;
        for (int j = k; j < RX_MAX; j++) { memcpy(b->rx[j - k], b->rx[j], b->rx_len[j]); b->rx_len[j - k] = b->rx_len[j]; }
        b->nrx_wait -= k;
        b->n_rxdrop = b->n_rxdrop < 0xffff - k ? b->n_rxdrop + k : 0xffff;
    }
    // The knock, then its wait with interrupts on (the adapter lets the OS's reads by until the unlock; bench 2026-11-30:
    // under Disable() the 2 ms were part of every session's interrupts-off time). The two knock reads go together
    // (interrupts off just for them: the knock is a pair in a row). An adapter that closes on the OS's reads (before
    // romnet phase 5's) never says so: with it, or until the first OPEN says so (RN_ST_OPEN_KT), the wait is under
    // Disable() as before (bench 2026-11-30: inferring the old adapter from failed opens misfired).
    if (b->c.adapter_kt) {
        Disable();
        rnc_knock(&b->c);
        Enable();
        if (b->kreq) {   // asleep: Roadshow and Transfer run meanwhile (a busy wait would spend them 2 ms a turn)
            b->kreq->tr_node.io_Command = TR_ADDREQUEST;
            b->kreq->tr_time.tv_secs = 0;
            b->kreq->tr_time.tv_micro = RN_KNOCK_WAIT_US;
            DoIO((struct IORequest *)b->kreq);
        } else {
            for (unsigned l = c_line(&b->c), n = (RN_KNOCK_WAIT_US + 63) / 64; n;) { unsigned m = c_line(&b->c); if (m != l) { l = m; n--; } }
        }
        b->c.knocked = TRUE;
    }
    // The session: nothing in ROM from here to the Enable() (ses_turn; build.sh checks it).
    Disable();
    int ntried = 0, room = RX_MAX - b->nrx_wait;
    unsigned s0 = c_line(&b->c);   // (the session's interrupts-off time, for INFO's CPU per KB: the beam, < a frame)
    uint32_t opened = b->c.sessions, pieces = b->c.pieces;
    nrx = ses_turn(b, ntx, sent, &ntried);
    b->c.knocked = FALSE;
    { unsigned e = c_line(&b->c); b->ses_lines += e >= s0 ? e - s0 : e + 312 - s0; }   // (the frame turned over: +312)
    for (int i = 0; i < ntried; i++) if (sent[i]) b->ses_bytes += b->txl[i];
    for (int i = 0; i < nrx; i++) b->ses_bytes += b->rx_len[b->nrx_wait + i];
    Enable();
    // The file channel's frames that didn't go (untried, or not taken): owed again (rn_stream.c rns_unsent)
    for (int i = nip; i < ntx; i++) if (i >= ntried || !sent[i]) rns_unsent(&b->st->s, b->tx[i]);
    // Writes the budget left untried: back at the head of the queue, in order, for the next turn (not failed).
    for (int i = (ntried < nip ? nip : ntried) - 1; i >= ntried; i--) put_back(&b->writes, b->tx_ior[i], TRUE);
    // (writes left, DOWNs still coming, or UPs sent: their replies come soon, a ping's within a ms or two)
    b->more = ntried < ntx || (room > 0 && nrx == room) || b->c.more_down || ntried > 0;
    int nsent = ntried < nip ? ntried : nip;
    // The results: the writes replied to, the datagrams to the reads waiting.
    for (int i = 0; i < nsent; i++) {
        if (sent[i]) { b->stats.PacketsSent++; reply(b->tx_ior[i], 0, 0); }
        else { if (b->n_txfail != 0xffff) b->n_txfail++; reply(b->tx_ior[i], S2ERR_TX_FAILURE, S2WERR_TOO_MANY_RETRIES); }
    }
    int moved = nrx;
    unsigned c0 = c_line(&b->c);
    nrx = st_input(b, b->nrx_wait, nrx);   // (the file channel's frames out; the datagrams stay)
    // No stack on unit 0 (Transfer alone, romnet0 not configured): its datagrams have no reader, dropped as a NIC
    // would (bench eff11f9d: they filled the queue, no session opened for 26 min, the file channel stalled with them)
    if (!b->n_ip && nrx) { if (b->n_rxdrop < 0xffff - nrx) b->n_rxdrop += (UWORD)nrx; else b->n_rxdrop = 0xffff; nrx = 0; }
    b->nrx_wait += nrx;
    deliver(b);
    st_serve(b);
    { unsigned e = c_line(&b->c); b->st_lines += e >= c0 ? e - c0 : e + 312 - c0; }   // (deliver's datagrams too)
    if (b->st && rns_pending(&b->st->s)) b->more = TRUE;
    // Got anywhere? (A DOWN read in part counts: its pieces.) If not for some turns, the next session waits.
    BOOL went = moved > 0 || b->c.pieces != pieces || (!ntx && !b->c.more_down);
    for (int i = 0; i < ntried; i++) if (sent[i]) went = TRUE;
    if (!rnl_session(&b->link, b->frames, b->c.sessions != opened, went)) {
        b->more = FALSE;
        moved = 0; ntx = ntried = 0;   // (neither busy nor hot)
    }
    // Every frame for 25 turns (500 ms) after traffic, so a reply from the Internet (tens of ms) is taken on the VBL
    // after it comes, not up to 100 ms later; then every fifth.
    if (ntx || moved || b->more) b->busy = BUSY_TURNS;   // (the VBL server counts it down)
    b->hot = ntried > 0 || moved > 0 || b->more;
}

static void task_main(void) {
    struct rnbase *b = RB;
    b->sig_work = AllocSignal(-1);
    b->sig_quit = AllocSignal(-1);
    b->vbl.is_Node.ln_Type = NT_INTERRUPT;
    b->vbl.is_Node.ln_Pri = -60;
    b->vbl.is_Node.ln_Name = NAME;
    b->vbl.is_Code = (void (*)(void))vbl_server;
    AddIntServer(INTB_VERTB, &b->vbl);
    // The short wait between turns while work is left (b->more): timer.device's microsecond unit. Without it, every VBL.
    struct MsgPort *tport = CreateMsgPort();
    struct timerequest *treq = tport ? (struct timerequest *)CreateIORequest(tport, sizeof *treq) : NULL;
    BOOL timer = treq && OpenDevice((STRPTR)TIMERNAME, UNIT_MICROHZ, (struct IORequest *)treq, 0) == 0, tpending = FALSE;
    ULONG tsig = timer ? 1UL << tport->mp_SigBit : 0;
    // A second request, on a port of its own, for the knock's wait (DoIO in turn())
    struct MsgPort *kport = timer ? CreateMsgPort() : NULL;
    b->kreq = kport ? (struct timerequest *)CreateIORequest(kport, sizeof *treq) : NULL;
    if (b->kreq) { b->kreq->tr_node.io_Device = treq->tr_node.io_Device; b->kreq->tr_node.io_Unit = treq->tr_node.io_Unit; }
    while (!b->stop) {   // (told to stop before it had a signal to be told with: stop_task)
        ULONG got = Wait((1UL << b->sig_work) | (1UL << b->sig_quit) | tsig);
        if (b->stop || (got & (1UL << b->sig_quit))) break;
        BOOL timer_turn = FALSE;
        if (tpending && (got & tsig) && CheckIO((struct IORequest *)treq)) { WaitIO((struct IORequest *)treq); tpending = FALSE; timer_turn = TRUE; }
        Disable();
        UBYTE why = b->why;
        b->why = 0;
        ULONG t_sig = b->t_sig;
        b->t_sig = 0;
        Enable();
        {   // the wake latency: from the first signal, or the follow-on's due time, to now (lines)
            ULONG now = now_lines(), from = timer_turn ? b->t_due : t_sig;
            if (timer_turn && t_sig && (LONG)(t_sig - from) < 0) from = t_sig;
            if (from) {
                ULONG lat = (LONG)(now - from) > 0 ? now - from : 0;
                b->lat_sum += lat; b->lat_n++;
                if (lat > b->lat_max) b->lat_max = lat;
            }
        }
        if (timer_turn) b->n_timer++;
        if (why & WHY_VBL) b->n_vbl++;
        if (why & WHY_WRITE) b->n_write++;
        if (why & WHY_READ) b->n_read++;
        if (!(b->n_turns++ & 15)) {   // INFO with the next session (rnc_turn)
            uint16_t *w = b->info;
            w[0] = (uint16_t)((ULONG)RN_BUILD_ID >> 16); w[1] = (uint16_t)RN_BUILD_ID;
            w[2] = b->n_vbl; w[3] = b->n_timer; w[4] = b->n_write; w[5] = b->n_read; w[6] = b->n_cut; w[7] = b->n_idle;
            w[8] = b->n_arms; w[9] = b->c.down_cost;   // (fired = w[3]; a DOWN's measured cost, ticks)
            for (int k = 0; k < 5; k++) w[10 + k] = b->c.worst[k];
            w[15] = (uint16_t)(b->c.up_cost | (!b->c.adapter_kt ? 0x8000u : 0));   // (an UP's cost; bit 15: knock under Disable)
            // wake latency (lines: longest, and the sum and count since the last INFO) and the idle task's loops (/16)
            // and the frames since the last INFO: raw, the main board divides (no divide here: see now_lines)
            ULONG f = b->frames, il = b->idle_loops, dl = (il - b->idle_at) >> 4, df = f - b->idle_frames;
            b->idle_at = il; b->idle_frames = f;
            w[16] = (uint16_t)(b->lat_max > 65535 ? 65535 : b->lat_max);
            // 17-22: this window's, if it moved 1 KB or more (or none has yet), else the last that did: the copy's, not
            // the idle after it (bench 634a5cda)
            // the session's cost by step (rn_client.h t_*), this window's
            uint32_t d_rom = b->c.t_rom - b->last_rom, d_soon = b->c.t_soon - b->last_soon, d_place = b->c.t_place - b->last_place;
            uint32_t d_pieces = b->c.pieces - b->last_pieces, d_ses = b->c.sessions - b->last_sessions;
            b->last_rom = b->c.t_rom; b->last_soon = b->c.t_soon; b->last_place = b->c.t_place;
            b->last_pieces = b->c.pieces; b->last_sessions = b->c.sessions;
            // Summed over the transfer (bench 731bba27: the last window alone was the copy's tail, 16 sessions for 1.3 KB,
            // and misread its cost): every window that moved 1 KB or more since the driver last went idle, until a sum
            // would pass 16 bits (then kept as it is: the ratios stay one stretch's)
            if (b->ses_bytes >= 1024 || !b->busy_w[5]) {
                ULONG v[12];
                v[0] = b->lat_sum; v[1] = b->lat_n; v[2] = dl; v[3] = df; v[4] = b->ses_lines; v[5] = b->ses_bytes >> 6;
                v[6] = d_rom; v[7] = d_soon; v[8] = d_place; v[9] = b->st_lines; v[10] = d_pieces; v[11] = d_ses;
                if (b->acc_idle != b->n_idle) {   // (a new transfer: the driver went idle since the sums began)
                    b->acc_idle = b->n_idle;
                    for (int k = 0; k < 12; k++) b->acc[k] = 0;
                    b->acc_full = FALSE;
                }
                BOOL fits = !b->acc_full;
                for (int k = 0; fits && k < 12; k++) if (b->acc[k] + v[k] > 65535) fits = FALSE;
                if (fits) for (int k = 0; k < 12; k++) b->acc[k] += v[k];
                else b->acc_full = TRUE;
                if (!b->acc[5]) for (int k = 0; k < 12; k++) b->acc[k] = v[k] > 65535 ? 65535 : v[k];   // (one window too big)
                for (int k = 0; k < 12; k++) b->busy_w[k] = (uint16_t)b->acc[k];
            }
            for (int k = 0; k < 6; k++) w[17 + k] = b->busy_w[k];
            w[23] = b->n_rxdrop; w[24] = b->n_txfail; w[25] = b->c.piece_late;
            w[26] = (uint16_t)(dl > 65535 ? 65535 : dl);   // (this window's idle loops and frames: the baseline when idle)
            w[27] = (uint16_t)(df > 65535 ? 65535 : df);
            for (int k = 0; k < 6; k++) w[28 + k] = b->busy_w[6 + k];   // the cost breakdown (romnet_proto.h)
            b->st_lines = 0;
            b->ses_lines = b->ses_bytes = 0;
            b->lat_sum = b->lat_n = 0;
            b->c.info = w;
        }
        turn();
        if (b->more) b->n_cut++;
        if (b->nrx_wait > b->rx_wait_max) b->rx_wait_max = (UWORD)b->nrx_wait;
        // Work left: the next turn MORE_US from now, every time (bench 2026-11-30: armed only when none was pending,
        // a request left from before a VBL's turn meant none for this turn's work, 309 cut, 178 follow-on).
        if (timer && b->more) {
            if (tpending) { AbortIO((struct IORequest *)treq); WaitIO((struct IORequest *)treq); }
            SetSignal(0, tsig);   // (the aborted request's signal: not a turn)
            treq->tr_node.io_Command = TR_ADDREQUEST;
            treq->tr_time.tv_secs = 0;
            treq->tr_time.tv_micro = MORE_US;
            SendIO((struct IORequest *)treq);
            tpending = TRUE;
            b->n_arms++;
            b->t_due = now_lines() + MORE_US / 64;
        }
    }
    if (tpending) { AbortIO((struct IORequest *)treq); WaitIO((struct IORequest *)treq); }
    if (b->kreq) { DeleteIORequest((struct IORequest *)b->kreq); b->kreq = NULL; }
    if (kport) DeleteMsgPort(kport);
    if (timer) CloseDevice((struct IORequest *)treq);
    if (treq) DeleteIORequest((struct IORequest *)treq);
    if (tport) DeleteMsgPort(tport);
    RemIntServer(INTB_VERTB, &b->vbl);
    Forbid();
    b->task = NULL;   // (the closer waits for this; Forbid until the task is gone)
    Signal(b->closer, SIGF_SINGLE);
}

// The idle task (lowest priority): counts while nothing else runs. Its loops a frame against their most say what share
// of the 68000 is left (INFO 18-19).
static void idle_main(void) {
    struct rnbase *b = RB;
    while (!b->stop) b->idle_loops++;
    Forbid();
    b->idle_task = NULL;   // (the stopper waits for this; Forbid until the task is gone)
    Signal(b->closer, SIGF_SINGLE);
}

static BOOL start_task(void) {
    struct rnbase *b = RB;
    struct Task *t = AllocMem(sizeof *t, MEMF_PUBLIC | MEMF_CLEAR);
    b->stack = AllocMem(8192, MEMF_PUBLIC);
    if (!t || !b->stack) { if (t) FreeMem(t, sizeof *t); if (b->stack) FreeMem(b->stack, 8192); return FALSE; }
    t->tc_Node.ln_Type = NT_TASK;
    t->tc_Node.ln_Pri = 5;
    t->tc_Node.ln_Name = NAME;
    t->tc_SPLower = b->stack;
    t->tc_SPUpper = (UBYTE *)b->stack + 8192;
    t->tc_SPReg = t->tc_SPUpper;
    new_list(&t->tc_MemEntry);
    b->stop = 0;
    // The pace starts over (b->frames stood still while the device was closed); what was heard stays heard.
    b->link.down = b->link.shut = false;
    b->link.tries = 0;
    b->link.wait = 0;
    b->task = t;
    AddTask(t, (APTR)task_main, NULL);
    struct Task *it = AllocMem(sizeof *it, MEMF_PUBLIC | MEMF_CLEAR);
    b->idle_stack = AllocMem(1024, MEMF_PUBLIC);
    if (it && b->idle_stack) {
        it->tc_Node.ln_Type = NT_TASK;
        it->tc_Node.ln_Pri = -127;
        it->tc_Node.ln_Name = (char *)"romnet.device idle";
        it->tc_SPLower = b->idle_stack;
        it->tc_SPUpper = (UBYTE *)b->idle_stack + 1024;
        it->tc_SPReg = it->tc_SPUpper;
        new_list(&it->tc_MemEntry);
        b->idle_task = it;
        AddTask(it, (APTR)idle_main, NULL);
    } else {
        if (it) FreeMem(it, sizeof *it);
        if (b->idle_stack) { FreeMem(b->idle_stack, 1024); b->idle_stack = NULL; }
    }
    return TRUE;
}

// It must Wait(), not spin: exec calls a device's Close under Forbid(), which only a Wait() breaks. Spinning, the tasks
// never ran to leave, and the last close hung the Amiga (review 2026-12-27).
static void stop_task(void) {
    struct rnbase *b = RB;
    struct Task *t = b->task;
    if (!t) return;
    struct Task *it = b->idle_task;   // (read before the first Wait: it may leave during that one, and is ours to free)
    b->closer = FindTask(NULL);
    Forbid();
    b->stop = 1;   // (a task that hasn't run yet has no signal bits: it sees this before its first Wait)
    Signal(t, 1UL << b->sig_quit);
    while (b->task) Wait(SIGF_SINGLE);   // (Wait breaks the Forbid while it sleeps; the task leaves under its own)
    Permit();
    FreeMem(t, sizeof *t);
    FreeMem(b->stack, 8192);
    if (it) {   // (b->stop is set: it leaves at its next loop once it runs, which at -127 it wouldn't while we wait here)
        Forbid();
        if (b->idle_task) SetTaskPri(it, 127);
        while (b->idle_task) Wait(SIGF_SINGLE);
        Permit();
        FreeMem(it, sizeof *it);
    }
    if (b->idle_stack) { FreeMem(b->idle_stack, 1024); b->idle_stack = NULL; }
}

// ---- the device's functions (a6: the device)

static struct rnbase *dev_init(register struct rnbase *b __asm("d0"), register BPTR seg __asm("a0"),
                               register struct ExecBase *sys __asm("a6")) {
    SysBase = sys;
    RB = b;
    b->seglist = seg;
    b->dev.dd_Library.lib_Node.ln_Type = NT_DEVICE;
    b->dev.dd_Library.lib_Node.ln_Name = (char *)NAME;
    b->dev.dd_Library.lib_Flags = LIBF_SUMUSED | LIBF_CHANGED;
    b->dev.dd_Library.lib_Version = VERSION;
    b->dev.dd_Library.lib_Revision = REVISION;
    b->dev.dd_Library.lib_IdString = (APTR)IDSTRING;
    new_list((struct List *)&b->reads);
    new_list((struct List *)&b->writes);
    new_list((struct List *)&b->events);
    new_list((struct List *)&b->orphans);
    new_list((struct List *)&b->scmds);
    new_list((struct List *)&b->sreads);
    new_list((struct List *)&b->saccepts);
    new_list((struct List *)&b->swrites);
    b->c.rd = c_rd;
    b->c.line = c_line;
    b->c.up_words = c_up;
    b->c.down_words = c_down;
    b->have_overlay = rnc_init(&b->c, rom_is_256());
    b->online = 1;
    return b;
}

static ULONG get_tag(struct TagItem *t, ULONG tag) {   // (no utility.library: the tags walked here)
    while (t) {
        switch (t->ti_Tag) {
        case TAG_DONE: return 0;
        case TAG_IGNORE: t++; continue;
        case TAG_MORE: t = (struct TagItem *)t->ti_Data; continue;
        case TAG_SKIP: t += t->ti_Data + 1; continue;
        default: if (t->ti_Tag == tag) return t->ti_Data; t++;
        }
    }
    return 0;
}

static BPTR expunge(struct rnbase *b) {
    if (b->dev.dd_Library.lib_OpenCnt) { b->dev.dd_Library.lib_Flags |= LIBF_DELEXP; return 0; }
    BPTR seg = b->seglist;
    Remove(&b->dev.dd_Library.lib_Node);
    FreeMem((UBYTE *)b - b->dev.dd_Library.lib_NegSize, b->dev.dd_Library.lib_NegSize + b->dev.dd_Library.lib_PosSize);
    RB = NULL;
    return seg;
}

// One opener fewer: the last one stops the tasks and frees what they used.
static void dropped(struct rnbase *b) {
    if (b->dev.dd_Library.lib_OpenCnt == 1) {
        b->closing = TRUE;   // (stop_task sleeps: still open, so no expunge under it, and no new opener)
        stop_task();
        b->closing = FALSE;
        st_abort(&b->scmds, IOERR_ABORTED); st_abort(&b->sreads, IOERR_ABORTED);
        st_abort(&b->saccepts, IOERR_ABORTED); st_abort(&b->swrites, IOERR_ABORTED);
        if (b->st) { FreeMem(b->st, sizeof *b->st); b->st = NULL; }
        b->st_told = FALSE;
        abort_list(&b->reads, IOERR_ABORTED, 0);
        abort_list(&b->writes, IOERR_ABORTED, 0);
        abort_list(&b->events, IOERR_ABORTED, 0);
        abort_list(&b->orphans, IOERR_ABORTED, 0);
    }
    b->dev.dd_Library.lib_OpenCnt--;
}

static void dev_open(register struct IOSana2Req *ior __asm("a1"), register ULONG unit __asm("d0"),
                     register ULONG flags __asm("d1"), register struct rnbase *b __asm("a6")) {
    (void)flags;
    ior->ios2_Req.io_Error = IOERR_OPENFAIL;
    if (unit > RNS_UNIT || ior->ios2_Req.io_Message.mn_Length < sizeof *ior) return;
    if (b->closing) return;   // (the last close waits for the tasks to leave: too late for this one)
    if (unit == RNS_UNIT) {   // the file channel (Transfer): no buffer management, its commands only
        if (!b->task && !start_task()) return;
        ior->ios2_BufferManagement = NULL;
        ior->ios2_Req.io_Unit = (struct Unit *)b;
        ior->ios2_Req.io_Error = 0;
        b->dev.dd_Library.lib_OpenCnt++;
        b->dev.dd_Library.lib_Flags &= ~LIBF_DELEXP;
        return;
    }
    struct opener *o = AllocMem(sizeof *o, MEMF_PUBLIC | MEMF_CLEAR);
    if (!o) return;
    struct TagItem *tags = ior->ios2_BufferManagement;
    o->copy_to = (APTR)get_tag(tags, S2_CopyToBuff);
    o->copy_from = (APTR)get_tag(tags, S2_CopyFromBuff);
    if (!o->copy_to || !o->copy_from) { FreeMem(o, sizeof *o); return; }
    // No wifirom: the interface can't come up (the stack says so), instead of being up with nothing behind it
    b->dev.dd_Library.lib_OpenCnt++;   // (board_there sleeps: no expunge, and no last close, under it)
    if (!board_there(b) || (!b->task && !start_task())) { FreeMem(o, sizeof *o); dropped(b); return; }   // (never expunged in an open: exec still uses the base)
    ior->ios2_BufferManagement = o;
    ior->ios2_Req.io_Unit = (struct Unit *)b;
    ior->ios2_Req.io_Error = 0;
    b->n_ip++;
    b->dev.dd_Library.lib_Flags &= ~LIBF_DELEXP;
}

static BPTR dev_close(register struct IOSana2Req *ior __asm("a1"), register struct rnbase *b __asm("a6")) {
    struct opener *o = ior->ios2_BufferManagement;
    if (o) { FreeMem(o, sizeof *o); if (b->n_ip) b->n_ip--; }
    ior->ios2_Req.io_Device = (struct Device *)-1;
    ior->ios2_Req.io_Unit = (struct Unit *)-1;
    dropped(b);
    return b->dev.dd_Library.lib_OpenCnt == 0 && (b->dev.dd_Library.lib_Flags & LIBF_DELEXP) ? expunge(b) : 0;
}

static BPTR dev_expunge(register struct rnbase *b __asm("a6")) { return expunge(b); }
static ULONG dev_null(void) { return 0; }

static void queue(struct MinList *l, struct IOSana2Req *ior) {
    ior->ios2_Req.io_Flags &= ~IOF_QUICK;
    Disable();
    AddTail((struct List *)l, (struct Node *)ior);
    Enable();
}

static void dev_beginio(register struct IOSana2Req *ior __asm("a1"), register struct rnbase *b __asm("a6")) {
    ior->ios2_Req.io_Message.mn_Node.ln_Type = NT_MESSAGE;
    ior->ios2_Error = 0;
    ior->ios2_WireError = 0;
    switch (ior->ios2_Command) {
    case RNS_CMD_LISTEN: case RNS_CMD_ACCEPT: case RNS_CMD_READ: case RNS_CMD_WRITE: case RNS_CMD_CLOSE: case RNS_CMD_UNLISTEN:
        // the file channel's (rn_stream_dev.h): the task takes them (st_commands)
        queue(&b->scmds, ior);
        if (b->task) { b->why |= WHY_STREAM; woke(); Signal(b->task, 1UL << b->sig_work); }
        return;
    case CMD_READ:
        if (!b->online) { reply(ior, S2ERR_OUTOFSERVICE, S2WERR_UNIT_OFFLINE); return; }
        queue(&b->reads, ior);
        if (b->nrx_wait && b->task) { b->why |= WHY_READ; woke(); Signal(b->task, 1UL << b->sig_work); }   // datagrams wait for it: now, not at the VBL
        return;
    case CMD_WRITE:
        if (!b->online) { reply(ior, S2ERR_OUTOFSERVICE, S2WERR_UNIT_OFFLINE); return; }
        queue(&b->writes, ior);
        b->busy = BUSY_TURNS;   // (the whole busy period: a 1 here cut it to one VBL, bench 2026-11-30)
        if (b->task) { b->why |= WHY_WRITE; woke(); Signal(b->task, 1UL << b->sig_work); }
        return;
    case S2_READORPHAN:
        queue(&b->orphans, ior);
        return;
    case S2_ONEVENT: {
        ULONG ev = ior->ios2_WireError;
        if ((ev & S2EVENT_ONLINE) && b->online) { ior->ios2_WireError = S2EVENT_ONLINE; reply(ior, 0, S2EVENT_ONLINE); return; }
        if ((ev & S2EVENT_OFFLINE) && !b->online) { reply(ior, 0, S2EVENT_OFFLINE); return; }
        queue(&b->events, ior);
        return;
    }
    case S2_DEVICEQUERY: {
        struct Sana2DeviceQuery *q = ior->ios2_StatData;
        if (!q || q->SizeAvailable < sizeof *q) { reply(ior, S2ERR_BAD_ARGUMENT, S2WERR_NULL_POINTER); return; }
        q->SizeSupplied = sizeof *q;
        q->DevQueryFormat = 0;
        q->DeviceLevel = 0;
        q->AddrFieldSize = 0;
        q->MTU = RN_MTU;
        q->BPS = 800000;   // (~100 KB/s each way, the bench's)
        q->HardwareType = S2WireType_SLIP;
        reply(ior, 0, 0);
        return;
    }
    case S2_GETSTATIONADDRESS:
        memset(ior->ios2_SrcAddr, 0, sizeof ior->ios2_SrcAddr);
        memset(ior->ios2_DstAddr, 0, sizeof ior->ios2_DstAddr);
        reply(ior, 0, 0);
        return;
    case S2_CONFIGINTERFACE:
        b->stats.Reconfigurations++;
        reply(ior, 0, 0);
        return;
    case S2_ONLINE:
        if (!b->have_overlay) { reply(ior, S2ERR_OUTOFSERVICE, S2WERR_GENERIC_ERROR); return; }   // no session on this ROM
        b->online = 1;
        reply(ior, 0, 0);
        event(S2EVENT_ONLINE);
        return;
    case S2_OFFLINE:
        b->online = 0;
        abort_list(&b->reads, S2ERR_OUTOFSERVICE, S2WERR_UNIT_OFFLINE);
        abort_list(&b->writes, S2ERR_OUTOFSERVICE, S2WERR_UNIT_OFFLINE);
        reply(ior, 0, 0);
        event(S2EVENT_OFFLINE);
        return;
    case S2_GETGLOBALSTATS:
        if (!ior->ios2_StatData) { reply(ior, S2ERR_BAD_ARGUMENT, S2WERR_NULL_POINTER); return; }
        memcpy(ior->ios2_StatData, &b->stats, sizeof b->stats);
        reply(ior, 0, 0);
        return;
    case CMD_FLUSH:
        abort_list(&b->reads, IOERR_ABORTED, 0);
        abort_list(&b->writes, IOERR_ABORTED, 0);
        abort_list(&b->events, IOERR_ABORTED, 0);
        abort_list(&b->orphans, IOERR_ABORTED, 0);
        reply(ior, 0, 0);
        return;
    case S2_TRACKTYPE:
    case S2_UNTRACKTYPE:
        reply(ior, 0, 0);
        return;
    case S2_BROADCAST:
    case S2_MULTICAST:
    case S2_ADDMULTICASTADDRESS:
    case S2_DELMULTICASTADDRESS:
        reply(ior, S2ERR_NOT_SUPPORTED, S2WERR_GENERIC_ERROR);
        return;
    default:
        reply(ior, IOERR_NOCMD, S2WERR_GENERIC_ERROR);
        return;
    }
}

// Waiting in a list: off it, and ended. In the task's hands (it sleeps or copies with them off the lists; still
// NT_MESSAGE, which is no sign of being in one: 1.2 took them out a second time and ended them twice): only marked.
// The task ends it soon, or put_back does.
static ULONG dev_abortio(register struct IOSana2Req *ior __asm("a1"), register struct rnbase *b __asm("a6")) {
    struct MinList *const lists[] = {&b->reads, &b->writes, &b->events, &b->orphans,
                                     &b->scmds, &b->sreads, &b->saccepts, &b->swrites};
    Disable();
    if (ior->ios2_Req.io_Message.mn_Node.ln_Type != NT_MESSAGE || (ior->ios2_Req.io_Flags & IOF_QUICK)) {   // (done)
        Enable();
        return 0;
    }
    for (unsigned i = 0; i < sizeof lists / sizeof *lists; i++)
        for (struct MinNode *n = lists[i]->mlh_Head; n->mln_Succ; n = n->mln_Succ)
            if (n == (struct MinNode *)ior) {
                Remove((struct Node *)ior);
                Enable();
                ior->ios2_Error = IOERR_ABORTED;
                ReplyMsg(&ior->ios2_Req.io_Message);
                return 0;
            }
    ior->ios2_Error = IOERR_ABORTED;
    Enable();
    return 0;
}

static const APTR functions[] = {(APTR)dev_open, (APTR)dev_close, (APTR)dev_expunge, (APTR)dev_null,
                                 (APTR)dev_beginio, (APTR)dev_abortio, (APTR)-1};
static const ULONG inittab[] = {sizeof(struct rnbase), (ULONG)functions, 0, (ULONG)dev_init};
const struct Resident romtag = {RTC_MATCHWORD, (struct Resident *)&romtag, (APTR)(&romtag + 1), RTF_AUTOINIT, VERSION,
                                NT_DEVICE, 0, (char *)NAME, (char *)IDSTRING, (APTR)inittab};
