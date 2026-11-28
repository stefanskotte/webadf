/*
 * wifirom start-up check (68000, no OS, no RAM). Layout and the adapter's side: ../adapter/src/banner_layout.h
 * ("The start-up check"), romswitch.c.
 *
 * Run once at a power-on or reset, before the image: the adapter has caught the CPU at the image's reset PC and sent
 * it here. Is the right mouse button held (PK_TRIGGER bit 0), or Help in the keyboard's power-up stream (bit 1)? If
 * so, it reads PEEK_SAY + 2 * PEEK_SAY_RMB / _HELP until the adapter acks (PK_ACK), and the adapter puts the boot
 * menu in at the MAGIC read. Either way it ends in the FINAL loop as the banner does, and the CPU leaves through
 * RESET + JMP $F80002: into the image (booting as from the reset) or into the menu.
 *
 * It writes no RAM at all: no stack (macros only, no bsr), no variables. Only POTGO (the right button's pin, set back
 * to inputs before it leaves) and CIA-A's CRA (the keyboard handshake). Every loop is bounded: the settle (16 lines, twice if the button reads down),
 * the key wait (PK_LINES raster lines), the handshake (3 lines), the ack (PEEK_ASK_POLLS), so it always gets to FINAL.
 * Times are counted in raster lines (each change of VHPOSR's line byte counts one: no wrap to watch for), so they hold
 * whatever the CPU's speed.
 *
 * Registers: a6 custom, a5 params, a4 PEEK_SAY, a0 the reboot address; d7 the trigger, d6 lines left, d5 the line
 * last seen, d0-d3 scratch.
 */
#include "../adapter/src/banner_layout.h"
#include "rmb.i"

#define R(off) (BANNER_ROM_BASE + (off))

| wait for \n raster lines to go by. Uses d0, d1.
.macro WAITLINES n
    moveq   #\n,%d0
.Lw\@:
    move.b  6(%a6),%d1              | VHPOSR high byte: the line (low 8 bits)
.Lx\@:
    cmp.b   6(%a6),%d1
    beq.s   .Lx\@
    subq.w  #1,%d0
    bne.s   .Lw\@
.endm

    .text
    .org 0
    | (not served: the CPU takes the image's own vectors and comes here from its reset PC)
    .word 0x1114
    .word 0x4ef9
    .long R(BANNER_BLOCK)

    .org BANNER_BLOCK
entry:
    lea     0xdff000,%a6
    lea     R(PEEK_PARAMS),%a5
    lea     R(PEEK_SAY),%a4
    move.w  PK_TRIGGER(%a5),%d7     | bit 0: the right button, bit 1: Help
    btst    #0,%d7
    beq.s   keys
    RMB_SETUP
    WAITLINES PEEK_RMB_SETTLE_LINES | the pin settles: 16 lines, ~1 ms (a line still charging reads as pressed)
    RMB_DOWN
    bne.s   keys                    | up: not held
    WAITLINES PEEK_RMB_SETTLE_LINES | down: a second look ~1 ms later must agree
    RMB_DOWN
    beq     rmb

keys:
    btst    #1,%d7
    beq     boot
    | Help: the keyboard's power-up stream ($FD, the keys held, $FE), each byte answered as Kickstart would, until $FE
    | or PK_LINES raster lines
    move.w  PK_LINES(%a5),%d6
    move.b  6(%a6),%d5
kloop:
    btst    #0,%d7                  | either: the right button counts while it waits, too
    beq.s   1f
    RMB_DOWN
    beq     rmb
1:  move.b  0xbfed01,%d0            | ICR (reading clears it): a byte in the serial port?
    btst    #3,%d0
    beq.s   2f
    move.b  0xbfec01,%d2            | SDR: the key, inverted and rotated
    bset    #6,0xbfee01             | handshake: SPMODE output pulls KDAT low...
    WAITLINES 3                     | ...for three lines (192 us, at least 85 needed)
    bclr    #6,0xbfee01
    not.b   %d2
    ror.b   #1,%d2                  | the raw code, bit 7 set = released
    cmp.b   #BANNER_KEY_HELP,%d2    | Help down: the boot menu
    beq.s   help
    cmp.b   #0xfe,%d2               | the end of the stream: Help isn't in it...
    bne.s   2f
    bset    #15,%d7                 | ...but a USB keyboard converter (PiKVM's too) sends no held keys in it, only
    bne.s   2f                      | ordinary presses after: Help a little after the end counts too
    move.w  #PEEK_HELP_GRACE_LINES,%d6
2:  move.b  6(%a6),%d0              | a line gone by: one fewer to wait
    cmp.b   %d0,%d5
    beq.s   kloop
    move.b  %d0,%d5
    subq.w  #1,%d6
    bne.s   kloop
    btst    #15,%d7
    bne.s   kend                    | (the grace after the end ran out)
    moveq   #PEEK_SAY_KEYS_TIMEOUT,%d2
    bra.s   tell
kend:
    moveq   #PEEK_SAY_KEYS_END,%d2
tell:
    | for the adapter's log: read the word long enough that a gap in its sampling can't hide it
    add.w   %d2,%d2
    move.w  #BANNER_KEY_READS-1,%d3
3:  tst.w   0(%a4,%d2.w)
    dbf     %d3,3b
    bra.s   boot

rmb:
    moveq   #PEEK_SAY_RMB,%d2
    bra.s   ask
help:
    moveq   #PEEK_SAY_HELP,%d2
ask:
    | the boot menu: read the word until the adapter acks it (it then puts the menu in at the MAGIC read). Unacked
    | after PEEK_ASK_POLLS: FINAL all the same, and the image boots.
    add.w   %d2,%d2
    move.l  #PEEK_ASK_POLLS,%d3
4:  tst.w   0(%a4,%d2.w)
    tst.w   PK_ACK(%a5)
    bne.s   boot
    subq.l  #1,%d3
    bne.s   4b

boot:
    move.w  #0,0x34(%a6)            | POTGO: the pot pins back to inputs
    lea     0xf80002,%a0            | the image's own reboot entry (jmp to its reset code), or the menu's
    jmp     R(BANNER_FINAL)
code_end:

    .org PEEK_PARAMS
    .word 0                         | PK_TRIGGER
    .word 0                         | PK_LINES
    .word 0                         | PK_ACK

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
