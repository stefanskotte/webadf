#pragma once
/*
 * The DOWN read's hot loop on the 68000 (romnet.device's c_down; option c, optimisation 2): n words from the ROM window
 * at src into dst, the rn_sum (romnet_proto.h rn_sum_step: s1 += w, s2 += s1, 16 bits each; s = s2 << 16 | s1) carried
 * in s. Ten words at a time by movem.l (two instruction words for ten reads, two for ten writes: on an A500 the code is
 * fetched from chip RAM against the display's DMA, and the old loop's five instructions a word were most of a piece's
 * 1024 us), the sum taken from the registers (swap, two adds a word); the rest a word at a time. dst need only be
 * 2-byte aligned (a 68000's long access at an even address). Tested under vamos as a 68000, with a memory trace (no
 * odd access): test/copytest.c.
 */
#include <stdint.h>

static inline uint32_t rn_down_words68k(const volatile uint16_t *src, uint16_t *dst, unsigned n, uint32_t s) {
    if (!n) return s;
    register const volatile uint16_t *a0 __asm("a0") = src;
    register uint16_t *a1 __asm("a1") = dst;
    register uint32_t d2 __asm("d2") = s & 0xffff, d3 __asm("d3") = s >> 16;
    register uint32_t d7 __asm("d7") = n;
#define RN_SUM2(r) "   swap " r "\n   add.w " r ",%2\n   add.w %2,%3\n   swap " r "\n   add.w " r ",%2\n   add.w %2,%3\n"
    __asm volatile(
        "   cmp.l #10,%4\n"
        "   blt.s 2f\n"
        "1: movem.l (%0)+,%%d0/%%d1/%%d4/%%d5/%%d6\n"
        "   movem.l %%d0/%%d1/%%d4/%%d5/%%d6,(%1)\n"
        "   lea 20(%1),%1\n"
        RN_SUM2("%%d0") RN_SUM2("%%d1") RN_SUM2("%%d4") RN_SUM2("%%d5") RN_SUM2("%%d6")
        "   sub.l #10,%4\n"
        "   cmp.l #10,%4\n"
        "   bge.s 1b\n"
        "2: tst.l %4\n"
        "   beq.s 4f\n"
        "   subq.l #1,%4\n"
        "3: move.w (%0)+,%%d0\n"
        "   move.w %%d0,(%1)+\n"
        "   add.w %%d0,%2\n"
        "   add.w %2,%3\n"
        "   dbf %4,3b\n"
        "4:\n"
        : "+a"(a0), "+a"(a1), "+d"(d2), "+d"(d3), "+d"(d7) : : "d0", "d1", "d4", "d5", "d6", "cc", "memory");
#undef RN_SUM2
    return (d3 & 0xffff) << 16 | (d2 & 0xffff);
}
