/*
 * romnettest: romnet phase 3's bench program (docs/superpowers/specs/2026-11-30-romnet-design.md, "Phase 3"). Sends N
 * frames through the ROM socket to the main board, which (with `rom netecho on`) sends each one back, and checks every
 * echo. The transport is the one a SANA-II driver will use (../adapter/src/romnet_proto.h): each frame in a session of
 * its own, under Disable(), from this program's code in RAM.
 *
 *   romnettest [frames]      (default 100)
 *
 * Prints a line per failure and a summary, and tells the adapter the result (it lands in `rom log`).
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

#define ROM ((volatile UWORD *)0xF80000)
#define VHPOSR (*(volatile UBYTE *)0xDFF006)   // the raster line's low 8 bits: one more every 64 us

static UWORD rd(ULONG idx) { return ROM[idx]; }

// n raster lines (64 us each, whatever the CPU): no ROM reads, as everything here between the knock and the lock.
static void lines(ULONG n) {
    UBYTE l = VHPOSR;
    while (n) { UBYTE m = VHPOSR; if (m != l) { l = m; n--; } }
}

// ---- CRC-32 (IEEE, zlib's), table in RAM
static ULONG crctab[256];
static void crc_init(void) {
    for (ULONG i = 0; i < 256; i++) {
        ULONG c = i;
        for (int k = 0; k < 8; k++) c = c & 1 ? (c >> 1) ^ 0xEDB88320UL : c >> 1;
        crctab[i] = c;
    }
}
static ULONG crc(ULONG c, const UBYTE *p, ULONG n) {
    c = ~c;
    while (n--) c = crctab[(c ^ *p++) & 0xff] ^ (c >> 8);
    return ~c;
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
        if (s == want || s == want2) return s;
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
    return poll_for(RN_ST_OPEN, RN_ST_OPEN, 100) == RN_ST_OPEN;   // (100 lines: 6 ms)
}

static void lock(void) {
    rd(RN_SAY + RN_SAY_LOCK);
    poll_for(ov_image0, ov_image0, 50);
}

// UP: 0 taken, 1 refused (send again), 2 no answer, 3 busy (the last one isn't out yet)
static int up(UBYTE seq, const UBYTE *d, UWORD len) {
    rd(RN_SAY + RN_SAY_UPREQ);
    UWORD s = poll_for(RN_ST_UPGO, RN_ST_BUSY, 100);
    if (s == RN_ST_BUSY) return 3;
    if (s != RN_ST_UPGO) return 2;
    ULONG c = crc(crc(0, &seq, 1), d, len);
    rd(RN_WIN + seq);
    rd(RN_WIN + len);
    for (ULONG i = 0; i < (len + 1u) / 2; i++) rd(RN_WIN + (UWORD)(d[2 * i] << 8 | (2 * i + 1 < len ? d[2 * i + 1] : 0)));
    rd(RN_WIN + (c >> 16));
    rd(RN_WIN + (c & 0xffff));
    rd(RN_SAY + RN_SAY_UPEND);
    s = poll_for((UWORD)(RN_ST_UPOK | seq), (UWORD)(RN_ST_UPBAD | seq), 100);
    return s == (RN_ST_UPOK | seq) ? 0 : s == (RN_ST_UPBAD | seq) ? 1 : 2;
}

// DOWN: the frame's length into *len and its data into out; 0 ok, 1 none came, 2 its CRC failed, 3 lost mid-way
static UWORD w[2 + RN_MTU / 2 + 2 + RN_OV_MAX];
static int down(UBYTE *out, UBYTE *seq, UWORD *len) {
    rd(RN_SAY + RN_SAY_DOWNREQ);
    UWORD s = poll_for(RN_ST_DOWN, RN_ST_NODOWN, (RN_DOWN_WAIT_US + 20000) / 64);
    if (s != RN_ST_DOWN) return 1;
    ULONG n = 0, total = 0xffffffffUL;
    for (UBYTE p = 0;; p++) {
        if (p && poll_for((UWORD)(RN_ST_DOWN | p), 0xffff, 50) != (UWORD)(RN_ST_DOWN | p)) return 3;
        UWORD c = rd(OV + RN_OV_COUNT);
        for (UWORD i = 0; i < c && n < sizeof w / 2; i++) w[n++] = rd(OV + RN_OV_DATA + i);
        if (n >= 2) total = 2 + (w[1] + 1u) / 2 + 2;
        if (n >= total || w[1] > RN_MTU) break;
        rd(RN_SAY + RN_SAY_NEXT0 + (p & 1));
    }
    if (w[1] > RN_MTU) { rd(RN_SAY + RN_SAY_DOWNBAD); return 2; }
    *len = w[1];
    *seq = (UBYTE)w[0];
    for (ULONG i = 0; i < *len; i++) out[i] = (UBYTE)(i & 1 ? w[2 + i / 2] : w[2 + i / 2] >> 8);
    ULONG got = (ULONG)w[2 + (*len + 1) / 2] << 16 | w[2 + (*len + 1) / 2 + 1];
    int ok = crc(crc(0, seq, 1), out, *len) == got;
    rd(RN_SAY + (ok ? RN_SAY_DOWNOK : RN_SAY_DOWNBAD));
    poll_for(RN_ST_OPEN, RN_ST_OPEN, 20);
    return ok ? 0 : 2;
}

// ---- the test

enum { R_OK, R_NOSESSION, R_UP, R_DOWN, R_WRONG };
static const char *const WHAT[] = {"ok", "no session (is the adapter's firmware 0.3+ with romnet?)", "the UP frame wasn't taken",
                                   "no echo came back (is `rom netecho on`?)", "the echo differs"};
static UBYTE sendbuf[RN_MTU], recvbuf[RN_MTU];
static UBYTE useq, last_dseq = 0xff;

static int echo_once(ULONG k, UWORD len) {
    for (UWORD i = 0; i < len; i++) sendbuf[i] = (UBYTE)(k * 31 + i * 7 + (i >> 5));
    int r = R_OK;
    Disable();
    if (!unlock()) { r = R_NOSESSION; goto out_noLock; }
    int u = 3;
    for (int t = 0; t < 40 && (u == 3 || u == 1); t++) { u = up(useq, sendbuf, len); if (u == 3) lines(8); }
    if (u != 0) { r = R_UP; goto out; }
    useq++;
    UBYTE dseq;
    UWORD dlen = 0;
    int d = 1;
    for (int t = 0; t < 4 && d != 0; t++) {
        d = down(recvbuf, &dseq, &dlen);
        if (d == 0 && dseq == last_dseq) d = 1;   // an echo had before (its DOWNOK lost): wait for the next
    }
    if (d != 0) { r = R_DOWN; goto out; }
    last_dseq = dseq;
    if (dlen != len || memcmp(recvbuf, sendbuf, len)) r = R_WRONG;
out:
    lock();
out_noLock:
    Enable();
    return r;
}

static void tell(ULONG frames, ULONG ok, ULONG bad) {
    Disable();
    if (unlock()) {
        rd(RN_SAY + RN_SAY_RESULT);
        rd(RN_WIN + (frames > 65535 ? 65535 : frames));
        rd(RN_WIN + (ok > 65535 ? 65535 : ok));
        rd(RN_WIN + (bad > 65535 ? 65535 : bad));
        lock();
    }
    Enable();
}

int main(int argc, char **argv) {
    ULONG n = argc > 1 ? (ULONG)atol(argv[1]) : 100;
    crc_init();
    int is256 = rom_is_256();
    OV = rn_overlay(rom_word, NULL, is256, &OVN);
    printf("romnettest: %lu frames through the ROM socket and back (romnet phase 3)\n", (unsigned long)n);
    printf("romnettest: Kickstart %s KB, overlay %s", is256 ? "256" : "512", OV ? "" : "none\n");
    if (!OV) {
        printf("romnettest: this Kickstart has no padding before its checksum for romnet's overlay: it can't run here\n");
        return 20;
    }
    printf("at $%06lx, %u words\n", (unsigned long)(0xF80000UL + 2 * OV), OVN);
    ov_image0 = rd(OV + RN_OV_STATUS);
    ULONG ok = 0, bad = 0, why[5] = {0}, bytes = 0;
    struct DateStamp t0, t1;
    DateStamp(&t0);
    for (ULONG k = 0; k < n; k++) {
        UWORD len = (UWORD)(1 + (k * 97) % RN_MTU);
        int r = echo_once(k, len);
        why[r]++;
        if (r == R_OK) { ok++; bytes += len; }
        else { bad++; if (bad <= 10) printf("romnettest: frame %lu (%u bytes): %s\n", (unsigned long)k, len, WHAT[r]); }
        if (r == R_NOSESSION && why[R_NOSESSION] >= 5 && ok == 0) { printf("romnettest: giving up\n"); break; }
    }
    DateStamp(&t1);
    ULONG ticks = (ULONG)((t1.ds_Days - t0.ds_Days) * 24 * 60 * 3000 + (t1.ds_Minute - t0.ds_Minute) * 3000 +
                          (t1.ds_Tick - t0.ds_Tick));
    ULONG ms = ticks * 20;
    printf("romnettest: %lu of %lu frames echoed right, %lu wrong (no session %lu, UP %lu, no echo %lu, differs %lu)\n",
           (unsigned long)ok, (unsigned long)n, (unsigned long)bad, (unsigned long)why[R_NOSESSION], (unsigned long)why[R_UP],
           (unsigned long)why[R_DOWN], (unsigned long)why[R_WRONG]);
    if (ms) printf("romnettest: %lu ms, %lu bytes each way, %lu bytes/s each way\n", (unsigned long)ms, (unsigned long)bytes,
                   (unsigned long)(bytes * 1000 / ms));
    tell(ok + bad, ok, bad);
    printf("romnettest: %s\n", bad ? "FAIL" : "PASS");
    return bad ? 10 : 0;
}
