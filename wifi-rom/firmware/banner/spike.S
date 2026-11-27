/*
 * SPIKE (boot menu phase 1, throwaway): back up 32 KB of chip RAM into the adapter, overwrite it with a
 * pattern shown on screen for 2 s, restore it from the adapter's copy (read as ROM), verify, report, and
 * hand back to the running image the way the banner does (FINAL loop, MAGIC, RESET + JMP $F80002).
 * Protocol and layout: ../adapter/src/spike_layout.h. No stack, no RAM except the region (once confirmed).
 *
 * Colours (COLOR00), one per phase, so a hang shows where it stopped:
 *   blue $008      backing up (streaming to the adapter)
 *   green $0A0     confirmed, RAM overwritten: the pattern shows for 2 s
 *   yellow $CC0    restore asked ('R') and copying back from the adapter's copy
 *   orange $F60    verifying
 *   purple $80F    sending the report
 *   then, held 1 s and on through the FINAL loop until the adapter hands over:
 *   white $FFF     PASS        red $F00   FAIL        magenta $F0F   not confirmed, RAM untouched
 *
 * Registers: a6 custom, a5 params (ACK...), a4 channel, a3 pointer, a2 return address of send,
 * a1 where send goes on a timeout (0: carry on), a0/d0-d2 send; d3 temp, d4 retries, d5 bytes sent,
 * d6 checksum of the region, d7 loop counter.
 */
#include "../adapter/src/banner_layout.h"
#include "../adapter/src/spike_layout.h"

#define R(off) (BANNER_ROM_BASE + (off))
#define TIMEOUT 0xffff   /* polls of ACK per byte: about 0.4 s at 7 MHz */

| send the byte in d0 (see send)
.macro SEND
    lea     .Lr\@(%pc),%a2
    bra     send
.Lr\@:
.endm

| wait for the start of the next frame (raster line 16)
.macro WAITFRAME
.Lw1\@:
    move.l  4(%a6),%d1              | VPOSR:VHPOSR, V8 in bit 16, V7-V0 in bits 15-8
    and.l   #0x1ff00,%d1
    cmp.l   #0x1000,%d1
    beq.s   .Lw1\@
.Lw2\@:
    move.l  4(%a6),%d1
    and.l   #0x1ff00,%d1
    cmp.l   #0x1000,%d1
    bne.s   .Lw2\@
.endm

    .text
    .org 0
    .word 0x1114                    | SSP high word (unused: no stack)
    .word 0x4ef9                    | $F80002: jmp entry
    .long R(BANNER_BLOCK)           | reset PC

    .org BANNER_BLOCK
entry:
    move.w  #0x2700,%sr
    lea     0xdff000,%a6
    move.w  #0x7fff,0x9a(%a6)       | INTENA: all off
    move.w  #0x7fff,0x9c(%a6)       | INTREQ: clear
    move.w  #0x7fff,0x96(%a6)       | DMACON: all off
    | The RESET that brought us here reset CIA-A, so OVL is set again and ROM hides chip RAM at $0:
    | clear it, as Kickstart does, so the region is RAM (reads and writes). The next image's own boot sets it.
    move.b  #3,0xbfe201             | DDRA: OVL and LED are outputs
    move.b  #2,0xbfe001             | OVL = 0, LED off
    move.w  #0x0200,0x100(%a6)      | BPLCON0: no bitplanes, colour burst
    move.w  #0x0000,0x102(%a6)
    move.w  #0x0000,0x104(%a6)
    move.w  #0x0c00,0x106(%a6)      | BPLCON3 (ECS/AGA)
    move.w  #0x0011,0x10c(%a6)      | BPLCON4 (AGA)
    move.w  #0,0x1fc(%a6)           | FMODE (AGA)
    move.w  #0x0008,0x180(%a6)      | blue: backing up

    lea     R(BANNER_PARAMS),%a5
    lea     R(SPIKE_CHAN),%a4
    lea     handback(%pc),%a1       | until the backup is confirmed, a timeout means: hand straight back
    moveq   #0,%d4
    moveq   #0,%d5
    moveq   #0,%d6

    | Started again by a reset after the backup was confirmed: the adapter still has it. Restore only.
    cmp.w   #SPIKE_RESTORE,SK_STATUS(%a5)
    bne.s   backup
    move.l  SK_SUM(%a5),%d6
    move.w  SK_ACK(%a5),%d5         | the byte count the adapter is at
    suba.l  %a1,%a1
    bra     show_done

backup:
    | TEST ONLY (RESTART 0xfd, SPIKE_FLAG_FILL): overwrite the region with a known pattern first, so the
    | channel carries every byte value (destroys what was there: never in the real menu).
    btst    #0,SK_FLAGS+1(%a5)
    beq.s   20f
    lea     SPIKE_REGION,%a3
    move.w  #SPIKE_FILL_SEED,%d0
    move.w  #SPIKE_LEN/2-1,%d7
21: move.w  %d0,(%a3)+
    add.w   #SPIKE_FILL_STEP,%d0
    dbf     %d7,21b
20: lea     SPIKE_REGION,%a3
    move.w  #SPIKE_LEN/2-1,%d7
1:  move.w  (%a3)+,%d3
    rol.l   #1,%d6                  | checksum: rotl 1, add the word
    moveq   #0,%d1
    move.w  %d3,%d1
    add.l   %d1,%d6
    move.w  %d3,%d0
    lsr.w   #8,%d0
    SEND
    move.w  %d3,%d0
    SEND
    dbf     %d7,1b

    move.l  %d6,%d3                 | the checksum, big-endian
    moveq   #3,%d7
2:  rol.l   #8,%d3
    move.b  %d3,%d0
    SEND
    dbf     %d7,2b

    | The adapter set these before acking the last byte. Anything but a full, matching copy: RAM untouched.
    cmp.w   #SPIKE_OK,SK_STATUS(%a5)
    bne     handback
    cmp.l   #SPIKE_LEN,SK_CNT(%a5)
    bne     handback
    cmp.l   SK_SUM(%a5),%d6
    bne     handback
    suba.l  %a1,%a1                 | from here on RAM has to be put back whatever the channel does

    | Overwrite the region, as a screen would, and show it: one lowres bitplane from the region.
    move.w  #0x00a0,0x180(%a6)      | green
    move.w  #0x0fff,0x182(%a6)
    lea     SPIKE_REGION,%a3
    move.l  #0xf0f0f0f0,%d0
    move.w  #SPIKE_LEN/4-1,%d7
3:  move.l  %d0,(%a3)+
    rol.l   #1,%d0
    dbf     %d7,3b
    move.w  #0x2c81,0x8e(%a6)       | DIWSTRT
    move.w  #0x2cc1,0x90(%a6)       | DIWSTOP
    move.w  #0x0038,0x92(%a6)       | DDFSTRT
    move.w  #0x00d0,0x94(%a6)       | DDFSTOP
    move.w  #0,0x108(%a6)           | BPL1MOD
    move.w  #0x1200,0x100(%a6)      | BPLCON0: 1 bitplane
    move.w  #0x8300,0x96(%a6)       | DMACON: DMAEN | BPLEN
    move.w  #100-1,%d7              | 2 s (PAL)
4:  WAITFRAME
    move.l  #SPIKE_REGION,0xe0(%a6) | BPL1PT, each frame (no copper)
    dbf     %d7,4b
    move.w  #0x7fff,0x96(%a6)
    move.w  #0x0200,0x100(%a6)

show_done:
    move.w  #0x0cc0,0x180(%a6)      | yellow: restore asked, copying back
    moveq   #'R',%d0
    SEND
    lea     R(SPIKE_BUF),%a0
    lea     SPIKE_REGION,%a3
    move.w  #SPIKE_LEN/4-1,%d7
5:  move.l  (%a0)+,(%a3)+           | a plain copy from ROM
    dbf     %d7,5b

    | Verify against the checksum taken during the backup, and word by word against the adapter's copy.
    move.w  #0x0f60,0x180(%a6)      | orange: verifying
    lea     R(SPIKE_BUF),%a0
    lea     SPIKE_REGION,%a3
    moveq   #0,%d3
    moveq   #0,%d2
    move.w  #SPIKE_LEN/2-1,%d7
6:  moveq   #0,%d0
    move.w  (%a3)+,%d0
    cmp.w   (%a0)+,%d0
    beq.s   7f
    addq.l  #1,%d2
7:  rol.l   #1,%d3
    add.l   %d0,%d3
    dbf     %d7,6b
    | TEST ONLY: with SPIKE_FLAG_FILL the restored region must also be the pattern written at the start.
    btst    #0,SK_FLAGS+1(%a5)
    beq.s   22f
    lea     SPIKE_REGION,%a3
    move.w  #SPIKE_FILL_SEED,%d1
    move.w  #SPIKE_LEN/2-1,%d7
23: cmp.w   (%a3)+,%d1
    beq.s   24f
    addq.l  #1,%d2
24: add.w   #SPIKE_FILL_STEP,%d1
    dbf     %d7,23b
22: move.l  %d2,%a3                 | mismatched words (with FILL: plus words that aren't the pattern)
    move.w  #0x080f,0x180(%a6)      | purple: sending the report
    move.w  #0x0fff,%d7             | PASS: white
    moveq   #'P',%d0
    cmp.l   %d6,%d3
    bne.s   8f
    tst.l   %d2
    beq.s   9f
8:  move.w  #0x0f00,%d7             | FAIL: red
    moveq   #'F',%d0
9:  move.w  %d7,%d6                 | the result's colour (the checksum isn't needed any more)
    SEND                            | the result
    move.l  %d4,%d3                 | retries so far
    moveq   #3,%d7
10: rol.l   #8,%d3
    move.b  %d3,%d0
    SEND
    dbf     %d7,10b
    move.l  %a3,%d3
    move.w  %d3,%d0
    lsr.w   #8,%d0
    SEND
    move.w  %d3,%d0
    SEND
    move.w  %d6,0x180(%a6)          | the result: white PASS / red FAIL, until the hand-over
    move.w  #50-1,%d7               | 1 s of the result colour
11: WAITFRAME
    dbf     %d7,11b
    bra.s   leave

handback:
    move.w  #0x0f0f,0x180(%a6)      | magenta: not confirmed, RAM untouched (until the hand-over)
leave:
    move.w  #0x7fff,0x96(%a6)
    lea     0xf80002,%a0            | the image's own reboot entry
    jmp     R(BANNER_FINAL)

| Sends byte d0 as byte number d5 (see spike_layout.h), then d5 += 1. Returns through a2; on a timeout
| goes to a1, or returns as well if a1 is 0. Uses d0-d2, a0; counts extra polls in d4.
send:
    moveq   #0,%d1
    move.b  %d0,%d1
    btst    #0,%d5
    beq.s   1f
    bset    #8,%d1
1:  add.w   %d1,%d1
    lea     0(%a4,%d1.w),%a0
    addq.l  #1,%d5
    move.w  #TIMEOUT,%d2
2:  tst.w   (%a0)                   | the channel read
    cmp.w   SK_ACK(%a5),%d5         | acked?
    beq.s   3f
    addq.l  #1,%d4
    dbf     %d2,2b
    move.l  %a1,%d1
    beq.s   3f
    jmp     (%a1)
3:  jmp     (%a2)

    .org BANNER_PARAMS
    .word 0, 0, 0, 0, 0, 0, 0       | ACK, STATUS, CNT, SUM, FLAGS: the adapter writes them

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
