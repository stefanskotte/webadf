/* rn_copy68k.h's loop against the C reference (rn_client.c's down_c, romnet_proto.h's rn_sum_step), on a 68000 under
   vamos: every length 0-300 at two destination alignments (4 and 2 bytes), random words. Prints RESULT: PASS|FAIL. */
#include <stdio.h>
#include <string.h>
#include "romnet_proto.h"
#include "rn_copy68k.h"

static uint16_t src[320], ref[320], got[330];
static unsigned long seed = 12345;
static uint16_t rnd(void) { seed = seed * 1103515245UL + 12345UL; return (uint16_t)(seed >> 16); }

int main(void) {
    int bad = 0;
    for (unsigned i = 0; i < 320; i++) src[i] = rnd();
    for (unsigned off = 0; off < 2; off++)
        for (unsigned n = 0; n <= 300; n++) {
            uint32_t s0 = rnd() | (uint32_t)rnd() << 16, sref = s0;
            for (unsigned i = 0; i < n; i++) { ref[i] = src[i]; sref = rn_sum_step(sref, src[i]); }
            memset(got, 0xAA, sizeof got);
            uint32_t s = rn_down_words68k(src, got + off, n, s0);
            if (s != sref || memcmp(got + off, ref, n * 2) || got[off + n] != 0xAAAA) {
                if (bad++ < 5) printf("copytest: n %u off %u: sum %08lx want %08lx\n", n, off, (unsigned long)s, (unsigned long)sref);
            }
        }
    printf("copytest: 602 runs, %d bad\nRESULT: %s\n", bad, bad ? "FAIL" : "PASS");
    return bad ? 10 : 0;
}
