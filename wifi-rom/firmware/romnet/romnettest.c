/*
 * romnettest: romnet's bench program (docs/superpowers/specs/2026-11-30-romnet-design.md, "Phase 3" and "Phase 3b").
 * Sends frames through the ROM socket to the main board, which (with `rom netecho on`) sends each one back, and checks
 * every echo. The transport is the one a SANA-II driver will use (../adapter/src/romnet_proto.h), under Disable(), from
 * this program's code in RAM.
 *
 *   romnettest [frames]            each frame in a session of its own, sizes 1..576 (phase 3)
 *   romnettest [frames] stream     576-byte frames, many a session (up to 0.5 s), UP and DOWN interleaved: the rate
 *   romnettest ping a.b.c.d [n]    n ICMP echoes (default 4) through the main board's router (`rom net on`), with no
 *                                  TCP/IP stack at all: 10.42.0.1 is answered by the router, anything else goes out
 *                                  on the Wi-Fi (romnet phase 4; the session code is rn_client.c, romnet.device's)
 *
 * Prints a line per failure (the first ten) and a summary, and tells the adapter the result (it lands in `rom log`).
 * AmigaOS 1.3 and up, any 68k. Built by build.sh with the m68k-amigaos toolchain the repo pins.
 */
#include <exec/types.h>
#include <dos/dos.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "romnet_proto.h"
#include "rn_client.h"

#define ROM ((volatile UWORD *)0xF80000)
#define VHPOSR (*(volatile UBYTE *)0xDFF006)   // the raster line's low 8 bits: one more every 64 us

static UWORD rd(ULONG idx) { return ROM[idx]; }

// n raster lines (64 us each, whatever the CPU): no ROM reads, as everything here between the knock and the lock.
static void lines(ULONG n) {
    UBYTE l = VHPOSR;
    while (n) { UBYTE m = VHPOSR; if (m != l) { l = m; n--; } }
}

// ---- the hot loops (68000 cycles in the comments: the rate rests on them)

// UP: n words from src as send-window reads, rn_sum carried in s. 52 cycles a word.
static ULONG up_words(const UWORD *src, UWORD n, ULONG s) {
    if (!n) return s;
    register const UWORD *a1 __asm("a1") = src;
    register volatile UWORD *a0 __asm("a0") = ROM + RN_WIN;
    register ULONG d2 __asm("d2") = s & 0xffff, d3 __asm("d3") = s >> 16;
    register ULONG d7 __asm("d7") = (ULONG)n - 1;
    __asm volatile(
        "1: moveq #0,%%d0\n"          //  4
        "   move.w (%0)+,%%d0\n"      //  8  the word
        "   add.w %%d0,%2\n"          //  4  a += w
        "   add.w %2,%3\n"            //  4  b += a
        "   add.l %%d0,%%d0\n"        //  8  2w (17 bits)
        "   tst.w 0(%1,%%d0.l)\n"     // 14  the read that carries it
        "   dbf %4,1b\n"              // 10
        : "+a"(a1), "+a"(a0), "+d"(d2), "+d"(d3), "+d"(d7) : : "d0", "cc", "memory");
    return (d3 & 0xffff) << 16 | (d2 & 0xffff);
}

// DOWN: n words from the overlay at src into dst, rn_sum carried in s. 34 cycles a word.
static ULONG down_words(volatile UWORD *src, UWORD *dst, UWORD n, ULONG s) {
    if (!n) return s;
    register volatile UWORD *a0 __asm("a0") = src;
    register UWORD *a1 __asm("a1") = dst;
    register ULONG d2 __asm("d2") = s & 0xffff, d3 __asm("d3") = s >> 16;
    register ULONG d7 __asm("d7") = (ULONG)n - 1;
    __asm volatile(
        "1: move.w (%0)+,%%d0\n"      //  8
        "   move.w %%d0,(%1)+\n"      //  8
        "   add.w %%d0,%2\n"          //  4
        "   add.w %2,%3\n"            //  4
        "   dbf %4,1b\n"              // 10
        : "+a"(a0), "+a"(a1), "+d"(d2), "+d"(d3), "+d"(d7) : : "d0", "cc", "memory");
    return (d3 & 0xffff) << 16 | (d2 & 0xffff);
}

// ---- the overlay, found as the adapter finds it
static ULONG OV;
static unsigned OVN;
static UWORD ov_image0;
static unsigned rom_word(void *ctx, unsigned long i) { (void)ctx; return rd(i); }
static int rom_is_256(void) {   // a 256 KB Kickstart is in the 512 KB space twice
    for (ULONG i = 0x80; i < 0x480; i++) if (rd(i) != rd(i + 0x20000)) return 0;
    return 1;
}

// ---- a session (all of it under Disable(), no ROM code: no library call in here)

static UWORD status(void) {
    UWORD s = rd(OV + RN_OV_STATUS), c = rd(OV + RN_OV_CHECK);
    return (UWORD)~c == s ? s : 0;
}
// Polls STATUS for want or want2, for up to n raster lines. Returns what it read last.
static UWORD poll_for(UWORD want, UWORD want2, ULONG n) {
    UBYTE l = VHPOSR;
    UWORD s = 0;
    for (;;) {
        s = status();
        if (s == want || s == want2 || (want2 == RN_ST_NODOWN && s == RN_ST_DOWNSOON)) return s;   // (soon: none yet)
        if (want == RN_ST_UPCLEAR && s == RN_ST_UPCLEAR_DOWN) return RN_ST_UPCLEAR;   // (and a DOWN coming)
        UBYTE m = VHPOSR;
        if (m != l) { l = m; if (!n--) return s; }
    }
}

static const ULONG KEYS[8] = {RN_K0, RN_K1, RN_K2, RN_K3, RN_K4, RN_K5, RN_K6, RN_K7};

static int unlock(void) {
    rd(KEYS[0]);
    rd(KEYS[1]);
    lines((RN_KNOCK_WAIT_US + 63) / 64);
    for (int i = 2; i < 8; i++) rd(KEYS[i]);
    UWORD s = poll_for(RN_ST_OPEN, RN_ST_OPEN_KT, 100);   // (100 lines: 6 ms; OPEN_KT from a phase 5 adapter)
    return s == RN_ST_OPEN || s == RN_ST_OPEN_KT;
}

static void lock(void) {
    rd(RN_SAY + RN_SAY_LOCK);
    // the image's own word back (raw: status() takes it for no status, and poll_for ran its whole 50 lines, 3 ms)
    UBYTE l = VHPOSR;
    for (ULONG n = 50; rd(OV + RN_OV_STATUS) != ov_image0;) {
        UBYTE m = VHPOSR;
        if (m != l) { l = m; if (!n--) break; }
    }
}

// rn_sum arithmetic, so the stream needn't sum a frame twice: a word w first of n changes a by w and b by n * w; the
// last two words t1, t2 changed a by t1 + t2 and b by 2 a' + 2 t1 + t2 (a' the a before them). All mod 2^16.
static ULONG sum_first_zero(ULONG s, UWORD w0, ULONG n) {
    UWORD a = (UWORD)(s - w0), b = (UWORD)((s >> 16) - n * w0);
    return (ULONG)b << 16 | a;
}
static ULONG sum_drop_last2(ULONG s, UWORD t1, UWORD t2) {
    UWORD a = (UWORD)(s - t1 - t2), b = (UWORD)((s >> 16) - 2u * a - 2u * t1 - t2);
    return (ULONG)b << 16 | a;
}

// UP: the frame w[0..] = useq, len, data words (the caller fills them). 0 taken, 1 refused (send again), 2 no answer,
// 3 busy (the last one isn't out on the link yet). *dsum: the frame's rn_sum with useq taken as 0 (its echo's, with
// dseq taken as 0, must be the same).
static int up(UWORD *w, ULONG *dsum) {
    UBYTE seq = (UBYTE)w[0];
    UWORD len = w[1], n = 2 + (len + 1) / 2;
    rd(RN_SAY + RN_SAY_UPREQ);
    UWORD s = poll_for(RN_ST_UPGO, RN_ST_BUSY, 100);
    if (s == RN_ST_BUSY) return 3;
    if (s != RN_ST_UPGO) return 2;
    ULONG sum = up_words(w, n, 0);
    if (dsum) *dsum = sum_first_zero(sum, seq, n);
    rd(RN_WIN + (sum >> 16));
    rd(RN_WIN + (sum & 0xffff));
    rd(RN_SAY + RN_SAY_UPEND);
    s = poll_for((UWORD)(RN_ST_UPOK | seq), (UWORD)(RN_ST_UPBAD | seq), 100);
    return s == (RN_ST_UPOK | seq) ? 0 : s == (RN_ST_UPBAD | seq) ? 1 : 2;
}

// DOWN (DOWNREQ, or DOWNPOLL when nowait): its words into w (dseq, dlen, data); 0 ok, 1 none, 2 its sum failed, 3
// lost mid-way.
static UWORD w_down[2 + RN_MTU / 2 + 2 + RN_OV_MAX];
static ULONG down_dsum;   // the DOWN frame's rn_sum with dseq taken as 0
static int down(int nowait) {
    rd(RN_SAY + (nowait ? RN_SAY_DOWNPOLL : RN_SAY_DOWNREQ));
    UWORD s = poll_for(RN_ST_DOWN, RN_ST_NODOWN, nowait ? 20 : (RN_DOWN_WAIT_US + 20000) / 64);
    if (s != RN_ST_DOWN) return 1;
    ULONG n = 0, total = 0xffffffffUL, sum = 0;
    for (UBYTE p = 0;; p++) {
        if (p && poll_for((UWORD)(RN_ST_DOWN | p), 0xffff, 50) != (UWORD)(RN_ST_DOWN | p)) return 3;
        UWORD c = rd(OV + RN_OV_COUNT);
        if (n + c > sizeof w_down / 2) return 3;
        sum = down_words(ROM + OV + RN_OV_DATA, w_down + n, c, sum);
        n += c;
        if (n >= 2) total = 2 + (w_down[1] + 1u) / 2 + 2;
        if (n >= total || w_down[1] > RN_MTU) break;
        rd(RN_SAY + RN_SAY_NEXT0 + (p & 1));
    }
    if (w_down[1] > RN_MTU || n < total) { rd(RN_SAY + RN_SAY_DOWNBAD); return 2; }
    ULONG D = (w_down[1] + 1u) / 2;
    if (n != total) { rd(RN_SAY + RN_SAY_DOWNBAD); return 2; }
    sum = sum_drop_last2(sum, w_down[2 + D], w_down[3 + D]);   // (the words before the sum's own)
    int ok = sum == ((ULONG)w_down[2 + D] << 16 | w_down[3 + D]);
    down_dsum = sum_first_zero(sum, w_down[0], 2 + D);
    rd(RN_SAY + (ok ? RN_SAY_DOWNOK : RN_SAY_DOWNBAD));
    return ok ? 0 : 2;
}

// ---- echo mode: a session a frame, sizes 1..576 (phase 3)

enum { R_OK, R_NOSESSION, R_UP, R_DOWN, R_WRONG };
static const char *const WHAT[] = {"ok", "no session (is the adapter's firmware 0.3+ with romnet?)", "the UP frame wasn't taken",
                                   "no echo came back (is `rom netecho on`?)", "the echo differs"};
static UWORD w_up[2 + RN_MTU / 2];
static UBYTE useq, last_dseq = 0xff;

static void make_frame(ULONG k, UWORD len) {
    UBYTE *d = (UBYTE *)(w_up + 2);
    for (UWORD i = 0; i < len; i++) d[i] = (UBYTE)(k * 31 + i * 7 + (i >> 5));
    if (len & 1) d[len] = 0;
    w_up[1] = len;
}

// Each session's body is a function of its own, ses_*, called between the Disable() and the Enable(): build.sh checks that
// nothing they reach (nor the rn_client callbacks, pc_*) calls a library or a libnix helper (all ROM code; see hsync()).
#define SESSION __attribute__((noinline))

static SESSION int ses_echo(UWORD len) {
    int r = R_OK;
    if (!unlock()) return R_NOSESSION;
    int u = 3;
    for (int t = 0; t < 40 && (u == 3 || u == 1); t++) { w_up[0] = useq; u = up(w_up, NULL); if (u == 3) lines(8); }
    if (u != 0) { r = R_UP; goto out; }
    useq++;
    int d = 1;
    for (int t = 0; t < 4 && d != 0; t++) {
        d = down(0);
        if (d == 0 && (UBYTE)w_down[0] == last_dseq) d = 1;   // an echo had before (its DOWNOK lost): the next
    }
    if (d != 0) { r = R_DOWN; goto out; }
    last_dseq = (UBYTE)w_down[0];
    if (w_down[1] != len || memcmp(w_down + 2, w_up + 2, len)) r = R_WRONG;
out:
    lock();
    return r;
}

static int echo_once(ULONG k, UWORD len) {
    make_frame(k, len);
    Disable();
    int r = ses_echo(len);
    Enable();
    return r;
}

// ---- stream mode: 576-byte frames, many a session, UP and DOWN interleaved (phase 3b)

// The clocks (romnet_proto.h rn_tod_ms): CIA-B's time of day counts horizontal syncs (64 us), good only under Disable()
// (the OS sets it back while it runs); CIA-A's counts vertical syncs (20 ms), for a whole run. Each read high byte
// first (that latches the count until the low byte is read).
static ULONG tod(ULONG base) {
    volatile UBYTE *cia = (volatile UBYTE *)base;
    ULONG hi = cia[0xA00];
    ULONG mid = cia[0x900];
    ULONG lo = cia[0x800];
    return hi << 16 | mid << 8 | lo;
}
static ULONG hsync(void) { return tod(0xBFD000); }
static ULONG vsync(void) { return tod(0xBFE001); }
static ULONG session_ticks;   // the time inside the stream's sessions, summed, in CIA-B ticks (each one under Disable())
// NOTHING INSIDE A SESSION MAY DIVIDE OR MULTIPLY 32-BIT NUMBERS: the 68000 has no instruction for it, and libnix's
// helpers (__udivsi3, __umodsi3, __mulsi3) call utility.library, in ROM: a read outside the session's words, which ends
// it (bench 2026-11-30: every ping's session closed ~1 ms in). Ticks are compared and added inside; ms come after the
// Enable(). build.sh checks the code for it.

#define WIN 4
#define MAXN 8192
static UBYTE done[MAXN];
static struct { UWORD k; ULONG sum; } fl[WIN];
static UWORD resend[WIN];

// Frames 0..n-1 up and their echoes down, in sessions of up to 0.5 s. Each echo is matched by the frame number in its
// first word and checked by its sum: a duplicate (an echo the main board sent again, its "delivered" answer lost) is
// ignored; a frame whose echo its session ended without goes again in the next. Before its LOCK the driver waits for
// its last UP to be taken (UPWAIT). Returns the frames echoed right; *wrong, *again, *sessions.
static ULONG got, next, n_want, wrong_n, again_n;
static int nfl, nres;

static SESSION int ses_stream(void) {
    if (!unlock()) return 0;
    ULONG n = n_want;
    ULONG t0 = hsync();
    for (;;) {
        ULONG t = (hsync() - t0) & 0xFFFFFF;
        int sending = t < 7800 && (nres || next < n);   // (7800 lines: 0.5 s)
        if ((!sending && nfl == 0) || t > 11000) break;  // (well inside the session's 1 s)
        if (sending && nfl < WIN) {
            UWORD k = nres ? resend[0] : (UWORD)next;
            w_up[0] = useq;
            w_up[2] = k;   // (the frame's number in its first word: its echo is found by it)
            ULONG ds;
            if (up(w_up, &ds) == 0) {
                fl[nfl].k = k;
                fl[nfl].sum = ds;
                nfl++;
                if (nres) { for (int i = 1; i < nres; i++) resend[i - 1] = resend[i]; nres--; } else next++;
                useq++;
            }
        }
        if (down(1) == 0) {
            UWORD k = w_down[2];
            int i = 0;
            while (i < nfl && fl[i].k != k) i++;
            if (i < nfl) {
                if (w_down[1] == RN_MTU && down_dsum == fl[i].sum) { got++; done[k] = 1; } else wrong_n++;
                fl[i] = fl[--nfl];
            } else {
                again_n++;   // a duplicate, or an echo of a frame since sent again: its number says
            }
        }
    }
    session_ticks += (hsync() - t0) & 0xFFFFFFul;
    for (int i = 0; i < 19; i++) {   // the last UP taken before the LOCK (else dropped): UPWAIT's answer is the
        rd(RN_SAY + RN_SAY_UPWAIT);   // adapter's when said (not updated by the ack), so said again each ms
        if (poll_for(RN_ST_UPCLEAR, RN_ST_UPCLEAR, 16) == RN_ST_UPCLEAR) break;
    }
    lock();
    return 1;
}

static ULONG stream(ULONG n, ULONG *wrong, ULONG *again, ULONG *sessions) {
    got = next = wrong_n = again_n = 0;
    nfl = nres = 0;
    if (n > MAXN) n = MAXN;
    n_want = n;
    for (ULONG z = 0; got < n && z < n / 8 + 40; z++) {
        Disable();
        int open = ses_stream();
        Enable();
        if (!open) { lines(50); continue; }
        (*sessions)++;
        for (int i = 0; i < nfl; i++) if (!done[fl[i].k] && nres < WIN) resend[nres++] = fl[i].k;   // again, next session
        nfl = 0;
    }
    *wrong = wrong_n;
    *again = again_n;
    return got;
}

static SESSION void ses_tell(ULONG frames, ULONG ok, ULONG bad) {
    if (unlock()) {
        rd(RN_SAY + RN_SAY_RESULT);
        rd(RN_WIN + (frames > 65535 ? 65535 : frames));
        rd(RN_WIN + (ok > 65535 ? 65535 : ok));
        rd(RN_WIN + (bad > 65535 ? 65535 : bad));
        lock();
    }
}

static void tell(ULONG frames, ULONG ok, ULONG bad) {
    Disable();
    ses_tell(frames, ok, bad);
    Enable();
}

// ---- ping (phase 4): rn_client.c, as romnet.device uses it

static uint16_t pc_rd(rn_client_t *c, uint32_t idx) { (void)c; return ROM[idx]; }
static unsigned pc_line(rn_client_t *c) {   // the beam's line, all 9 bits (rn_client.h)
    (void)c;
    volatile UWORD *v = (volatile UWORD *)0xDFF004;
    UWORD a, h, b;
    do { a = v[0]; h = v[1]; b = v[0]; } while ((a ^ b) & 1);
    return (unsigned)((a & 1u) << 8 | h >> 8);
}
static uint32_t pc_up(rn_client_t *c, const uint16_t *w, unsigned n, uint32_t s) { (void)c; return up_words(w, (UWORD)n, s); }
static uint32_t pc_down(rn_client_t *c, uint32_t idx, uint16_t *d, unsigned n, uint32_t s) {
    (void)c;
    return down_words(ROM + idx, d, (UWORD)n, s);
}

static UWORD ip_sum(const UBYTE *b, ULONG n) {
    ULONG s = 0;
    for (ULONG i = 0; i + 1 < n; i += 2) s += (ULONG)b[i] << 8 | b[i + 1];
    if (n & 1) s += (ULONG)b[n - 1] << 8;
    while (s >> 16) s = (s & 0xffff) + (s >> 16);
    return (UWORD)~s;
}

static rn_client_t pc;
static UBYTE p[RN_MTU], in[RN_MTU] __attribute__((aligned(4)));   // (in: rnc_down puts words in it)

// One echo request up and its reply waited for, up to 900 ms: *t0, *t1 the CIA-B ticks it began and ended at (0: no session).
static SESSION int ses_ping(ULONG k, ULONG *t0, ULONG *t1) {
    int got = 0;
    if (!rnc_open(&pc)) return 0;
    *t0 = hsync();
    int u = RNC_BUSY;
    for (int t = 0; t < 50 && (u == RNC_BUSY || u == RNC_BAD); t++) u = rnc_up(&pc, p, 60);
    while (u == RNC_OK && !got && ((hsync() - *t0) & 0xFFFFFFul) < 14063) {   // (900 ms in 64 us ticks: no division)
        unsigned len;
        if (rnc_down(&pc, in, &len, FALSE) == RNC_OK && len >= 28 && in[9] == 1 && in[20] == 0 && in[24] == 0x52 &&
            in[25] == 0x4E && in[26] == (UBYTE)(k >> 8) && in[27] == (UBYTE)k)
            got = 1;
    }
    *t1 = hsync();
    rnc_close(&pc);
    if (!*t0) *t0 = 1;   // (0 means no session)
    return got;
}

static int ping(const char *host, ULONG count) {
    unsigned a[4];
    if (sscanf(host, "%u.%u.%u.%u", &a[0], &a[1], &a[2], &a[3]) != 4 || a[0] > 255 || a[1] > 255 || a[2] > 255 || a[3] > 255) {
        printf("romnettest: ping a.b.c.d [count]\n");
        return 20;
    }
    ULONG dst = (ULONG)a[0] << 24 | (ULONG)a[1] << 16 | (ULONG)a[2] << 8 | a[3];
    rn_client_t *c = &pc;
    memset(c, 0, sizeof *c);
    c->rd = pc_rd;
    c->line = pc_line;
    c->up_words = pc_up;
    c->down_words = pc_down;
    if (!rnc_init(c, rom_is_256())) { printf("romnettest: this Kickstart has no overlay for romnet: it can't run here\n"); return 20; }
    printf("romnettest: PING %s from 10.42.0.2 over romnet (the main board's router: rom net on)\n", host);
    ULONG ok = 0;
    for (ULONG k = 0; k < count; k++) {
        memset(p, 0, 60);
        p[0] = 0x45; p[3] = 60; p[8] = 64; p[9] = 1;
        p[12] = 10; p[13] = 42; p[14] = 0; p[15] = 2;
        p[16] = (UBYTE)(dst >> 24); p[17] = (UBYTE)(dst >> 16); p[18] = (UBYTE)(dst >> 8); p[19] = (UBYTE)dst;
        UWORD h = ip_sum(p, 20); p[10] = (UBYTE)(h >> 8); p[11] = (UBYTE)h;
        p[20] = 8; p[24] = 0x52; p[25] = 0x4E; p[26] = (UBYTE)(k >> 8); p[27] = (UBYTE)k;
        for (int i = 28; i < 60; i++) p[i] = (UBYTE)('a' + i % 26);
        UWORD ic = ip_sum(p + 20, 40); p[22] = (UBYTE)(ic >> 8); p[23] = (UBYTE)ic;
        ULONG t0 = 0, t1 = 0;
        Disable();
        int got = ses_ping(k, &t0, &t1);
        Enable();
        ULONG ms = rn_hsync_ms(t0, t1);   // (outside the session: it divides)
        if (got) { ok++; printf("romnettest: reply from %s: seq %lu, %lu ms (inside the session)\n", host, (unsigned long)k, (unsigned long)ms); }
        else printf("romnettest: seq %lu: %s\n", (unsigned long)k, t0 ? "no reply" : "no session (is the adapter's firmware romnet's?)");
        lines(15625);   // (a second apart: 15625 lines of 64 us)
    }
    printf("romnettest: %lu of %lu answered: %s\n", (unsigned long)ok, (unsigned long)count, ok == count ? "PASS" : "FAIL");
    return ok == count ? 0 : 10;
}

int main(int argc, char **argv) {
    if (argc > 2 && !strcmp(argv[1], "ping")) return ping(argv[2], argc > 3 ? (ULONG)atol(argv[3]) : 4);
    ULONG n = argc > 1 ? (ULONG)atol(argv[1]) : 100;
    int streaming = argc > 2 && !strcmp(argv[2], "stream");
    int is256 = rom_is_256();
    OV = rn_overlay(rom_word, NULL, is256, &OVN);
    printf("romnettest: %lu frames through the ROM socket and back (romnet phase 3%s)\n", (unsigned long)n,
           streaming ? "b, streaming 576-byte frames" : "");
    printf("romnettest: Kickstart %s KB, overlay %s", is256 ? "256" : "512", OV ? "" : "none\n");
    if (!OV) {
        printf("romnettest: this Kickstart has no padding before its checksum for romnet's overlay: it can't run here\n");
        return 20;
    }
    printf("at $%06lx, %u words\n", (unsigned long)(0xF80000UL + 2 * OV), OVN);
    ov_image0 = rd(OV + RN_OV_STATUS);
    ULONG ok = 0, bad = 0, why[5] = {0}, bytes = 0, sessions = 0, again = 0;
    ULONG t0 = vsync();
    if (streaming) {
        make_frame(0, RN_MTU);
        ok = stream(n, &bad, &again, &sessions);
        bytes = ok * RN_MTU;
    } else {
        for (ULONG k = 0; k < n; k++) {
            UWORD len = (UWORD)(1 + (k * 97) % RN_MTU);
            int r = echo_once(k, len);
            why[r]++;
            if (r == R_OK) { ok++; bytes += len; }
            else { bad++; if (bad <= 10) printf("romnettest: frame %lu (%u bytes): %s\n", (unsigned long)k, len, WHAT[r]); }
            if (r == R_NOSESSION && why[R_NOSESSION] >= 5 && ok == 0) { printf("romnettest: giving up\n"); break; }
        }
    }
    int clock_ok;
    ULONG ms = rn_tod_ms(t0, vsync(), 20000, &clock_ok);   // (the whole run: CIA-A's VSYNC count, not DateStamp)
    if (streaming)
        printf("romnettest: %lu of %lu frames echoed right, %lu wrong, %lu duplicates ignored, in %lu sessions\n",
               (unsigned long)ok, (unsigned long)n, (unsigned long)bad, (unsigned long)again, (unsigned long)sessions);
    else
        printf("romnettest: %lu of %lu frames echoed right, %lu wrong (no session %lu, UP %lu, no echo %lu, differs %lu)\n",
               (unsigned long)ok, (unsigned long)n, (unsigned long)bad, (unsigned long)why[R_NOSESSION],
               (unsigned long)why[R_UP], (unsigned long)why[R_DOWN], (unsigned long)why[R_WRONG]);
    if (!clock_ok) printf("romnettest: CIA-A's time-of-day counter went backwards: no time for the run\n");
    else if (!ms) printf("romnettest: CIA-A's time-of-day counter didn't move: no time for the run\n");
    int sum_ok;
    ULONG session_ms = rn_tod_ms(0, session_ticks & 0xFFFFFF, 64, &sum_ok);   // (a sum of spans: never backwards)
    if (streaming && session_ms)
        printf("romnettest: inside the sessions %lu ms, %lu bytes/s each way\n", (unsigned long)session_ms,
               (unsigned long)(bytes / session_ms * 1000 + bytes % session_ms * 1000 / session_ms));
    if (ms) printf("romnettest: %lu ms, %lu bytes each way, %lu bytes/s each way\n", (unsigned long)ms,
                   (unsigned long)bytes, (unsigned long)(bytes / ms * 1000 + bytes % ms * 1000 / ms));
    tell(ok + bad, ok, bad);
    printf("romnettest: %s\n", bad || ok < n ? "FAIL" : "PASS");
    return bad || ok < n ? 10 : 0;
}
