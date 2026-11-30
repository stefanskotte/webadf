/*
 * romnet phase 1, the transport spike (68000, no OS, no RAM). Layout, protocol and the adapter's side:
 * ../adapter/src/netspike.h, netspike.c, romswitch.c (romswitch_netspike).
 *
 * Reached as the boot menu is, from the trap (RESET + JMP entry). Says HELLO until the adapter logs every read, sends
 * NS_SBLK x NS_UNROLL words of the pattern as the addresses it reads (a read at NS_WIN + 2v carries v), then reads
 * NS_CHUNKS chunks of the receive pattern out of NS_RX and checks each, tells the result (PASS, or FAIL and where) and
 * leaves through FINAL as the banner does: the adapter puts the running image back and it boots again.
 *
 * It writes no RAM at all: registers only, no stack (no bsr), no variables. Only the custom chips (interrupts and DMA
 * off, COLOR00). Every wait is bounded (NS_POLLS), so it always gets to FINAL.
 *
 * Cycles (68000, the ROM is never slowed by chip DMA): a send word is move.w (d8,a0,d0.l) 14, lsr.l #2 12, bcc.s 10
 * taken or 8 + eor.w 4, add.l 8: 45 on average, 7 bus reads of which one is the data. A receive word is move.w (a0)+
 * 8, eor.w 4, or.w 4, lsr.w #1 8, bcc/eor 11: 35. Per word, at 7.09 MHz: some 157 K words/s sent, 203 K received.
 *
 * Registers: a6 custom, a5 params, a4 NS_SAY, a0 the window, a1 the request word, a2 the chunk's first expected word;
 * d0 the send's 2v (a long: v is 16 bits, so 2v is 17), d1 the word read, d2 the receive's expected word, d3 the taps,
 * d4 the chunk's differences ORed / the failing word, d5 the chunk, d6 the chunks, d7 counters.
 */
#include "../adapter/src/netspike.h"

#define R(off) (BANNER_ROM_BASE + (off))
#define SAYW(code) (2 * (code))(%a4)

#define COL_WAIT 0x0444
#define COL_SEND 0x00a0
#define COL_RECV 0x000a
#define COL_PASS 0x00f0
#define COL_FAIL 0x0f00

| one send word: the read at window + d0 (= 2v), then the next v, as 2v again (lsr.l #2 leaves v >> 1, the carry v's
| low bit; the taps go on v >> 1; add doubles it)
.macro SENDW
    move.w  (%a0,%d0.l),%d1
    lsr.l   #2,%d0
    bcc.s   .Ls\@
    eor.w   %d3,%d0
.Ls\@:
    add.l   %d0,%d0
.endm

| one receive word: its difference from the expected one ORed into d4, then the next expected word
.macro RECVW
    move.w  (%a0)+,%d1
    eor.w   %d2,%d1
    or.w    %d1,%d4
    lsr.w   #1,%d2
    bcc.s   .Lr\@
    eor.w   %d3,%d2
.Lr\@:
.endm

| d2 = the next pattern word after d2 (uses nothing else)
.macro STEP
    lsr.w   #1,%d2
    bcc.s   .Lt\@
    eor.w   %d3,%d2
.Lt\@:
.endm

    .text
    .org 0
    .word 0x1114                    | SSP high word (unused)
    .word 0x4ef9                    | $F80002: jmp entry
    .long R(BANNER_BLOCK)           | reset PC (a reset while it runs starts it again here: no ACK then, it leaves)

    .org BANNER_BLOCK
entry:
    move.w  #0x2700,%sr
    lea     0xdff000,%a6
    move.w  #0x7fff,0x9a(%a6)       | INTENA: all off
    move.w  #0x7fff,0x9c(%a6)       | INTREQ: clear
    move.w  #0x7fff,0x96(%a6)       | DMACON: all off
    move.w  #0x0200,0x100(%a6)      | BPLCON0: no bitplanes, colour burst: the screen is COLOR00
    move.w  #COL_WAIT,0x180(%a6)
    lea     R(NS_PARAMS),%a5
    lea     R(NS_SAY),%a4
    move.w  #NS_LFSR_TAPS,%d3

    | HELLO until the adapter logs every read
    move.l  #NS_POLLS,%d7
1:  tst.w   SAYW(NS_SAY_HELLO)
    tst.w   NS_ACK(%a5)
    bne.s   send
    subq.l  #1,%d7
    bne.s   1b
    bra     out                     | no ACK: nothing done

send:
    move.w  #COL_SEND,0x180(%a6)
    lea     R(NS_WIN),%a0
    move.l  #(2 * NS_SEED_TX),%d0
    move.w  NS_SBLK(%a5),%d7
    beq     sent
    subq.w  #1,%d7
    tst.w   SAYW(NS_SAY_START)
2:
    .rept NS_UNROLL
    SENDW
    .endr
    dbf     %d7,2b
    tst.w   SAYW(NS_SAY_END)
sent:

    | RECEIVE: chunk d5 of d6, asked for by its parity, then read and checked
    move.w  #COL_RECV,0x180(%a6)
    move.w  #NS_SEED_RX,%d2
    moveq   #0,%d5
    move.w  NS_CHUNKS(%a5),%d6
    beq     pass
ask:
    lea     SAYW(NS_SAY_REQ),%a1
    btst    #0,%d5
    beq.s   3f
    addq.l  #2,%a1                  | NS_SAY_REQ + 1 for an odd chunk
3:  move.w  %d5,%d4
    addq.w  #1,%d4                  | NS_SEQ once it is in
    move.l  #NS_POLLS,%d7
4:  tst.w   (%a1)
    cmp.w   NS_SEQ(%a5),%d4
    beq.s   chunk
    subq.l  #1,%d7
    bne.s   4b
    bra     out                     | no chunk: no result
chunk:
    lea     R(NS_RX),%a0
    move.l  %d2,%a2                 | the chunk's first expected word, for a second look
    moveq   #0,%d4
    move.w  #(NS_RX_WORDS / NS_RX_UNROLL - 1),%d7
5:
    .rept NS_RX_UNROLL
    RECVW
    .endr
    dbf     %d7,5b
    tst.w   %d4
    bne.s   bad
    addq.w  #1,%d5
    cmp.w   %d6,%d5
    bne     ask

pass:
    move.w  #COL_PASS,0x180(%a6)
    move.l  #NS_POLLS,%d7
6:  tst.w   SAYW(NS_SAY_PASS)
    tst.w   NS_DONE(%a5)
    bne.s   out
    subq.l  #1,%d7
    bne.s   6b
    bra.s   out

    | a chunk didn't match: the first word that doesn't, read again (d4: its index; d1 got, d2 want), then FAIL
bad:
    move.w  #COL_FAIL,0x180(%a6)
    move.l  %a2,%d2
    lea     R(NS_RX),%a0
    moveq   #0,%d4
7:  move.w  (%a0)+,%d1
    cmp.w   %d2,%d1
    bne.s   8f
    STEP
    addq.w  #1,%d4
    cmp.w   #NS_RX_WORDS,%d4
    bne.s   7b
    move.w  %d2,%d1                 | (a word wrong once, right at the second look: index NS_RX_WORDS, got = want)
8:  | the four values as window offsets 2x (longs: 2x is 17 bits)
    and.l   #0xffff,%d5
    add.l   %d5,%d5
    and.l   #0xffff,%d4
    add.l   %d4,%d4
    and.l   #0xffff,%d1
    add.l   %d1,%d1
    and.l   #0xffff,%d2
    add.l   %d2,%d2
    lea     R(NS_WIN),%a0
    move.l  #NS_POLLS,%d7
9:  tst.w   SAYW(NS_SAY_FAIL)
    tst.w   (%a0,%d5.l)
    tst.w   (%a0,%d4.l)
    tst.w   (%a0,%d1.l)
    tst.w   (%a0,%d2.l)
    tst.w   NS_DONE(%a5)
    bne.s   out
    subq.l  #1,%d7
    bne.s   9b

out:
    lea     0xf80002,%a0            | the image's own reboot entry, once the adapter has put it back
    jmp     R(BANNER_FINAL)
code_end:

    .org NS_PARAMS
    .word 0                         | NS_ACK
    .word 0                         | NS_SEQ
    .word 0                         | NS_DONE
    .word 0                         | NS_SBLK
    .word 0                         | NS_CHUNKS

    .org BANNER_FINAL
final:
    cmp.w   #BANNER_MARKER,R(BANNER_MAGIC)
    beq.s   final
    .balignw 4,0x4e71               | RESET and the JMP after it must share a longword (prefetch)
    reset
    jmp     (%a0)

    .org BANNER_MAGIC
    .word BANNER_MARKER

    .org 0x80000
