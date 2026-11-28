/*
 * wifirom start-up check (68000, no OS, no RAM). Layout and the adapter's side: ../adapter/src/banner_layout.h
 * ("The start-up check"), romswitch.c.
 *
 * Run once at a power-on or reset, before the image: the adapter has caught the CPU at the image's reset PC and sent
 * it here. PK_TRIGGER says what opens the boot menu (bit 0 the right mouse button, bit 1 Help, bit 2 the left mouse
 * button, bit 3 Del), PK_KEYS which of F1-F10 boot a ROM once (bit n: F(n+1)). The buttons are read first (~1 ms);
 * then, if a key is watched (Help, Del, or any ROM key), the keyboard's power-up stream and a grace after its end. A
 * menu input held: it reads PEEK_SAY + 2 * PEEK_SAY_RMB / _HELP / _LMB / _DEL until the adapter acks (PK_ACK), and the
 * adapter puts the boot menu in at the MAGIC read. A ROM key held (the first seen, and only once the wait is over, so
 * the menu wins if both are held): PEEK_SAY_ROMKEY + n the same way, and the adapter puts that image in at MAGIC.
 * Either way it ends in the FINAL loop as the banner does, and the CPU leaves through RESET + JMP $F80002: into the
 * image (booting as from the reset), the ROM key's image, or the menu.
 *
 * It writes no RAM at all: no stack (macros only, no bsr), no variables. Only POTGO (the right button's pin, only if
 * the right button is a trigger, set back to inputs before it leaves) and CIA-A's CRA (the keyboard handshake). Every
 * loop is bounded: the settle (16 lines, twice if a button reads down: a button counts only if down at both looks,
 * also during the key wait), the key wait (PK_LINES raster lines, then the grace; a second look's lines count towards
 * it), the handshake (3 lines), the ack (PEEK_ASK_POLLS), so it always gets to FINAL.
 * Times are counted in raster lines (each change of VHPOSR's line byte counts one: no wrap to watch for), so they hold
 * whatever the CPU's speed.
 *
 * Registers: a6 custom, a5 params, a4 PEEK_SAY, a2 the ROM key's PEEK_SAY code (0: none yet), a0 the reboot address;
 * d7 the trigger (bit 15: the stream has ended), d4 the ROM keys, d6 lines left, d5 the line last seen, d0-d3 scratch.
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

| The buttons the trigger names (d7 bits 0, 2) that read down now (d2 bits 0, 2), and those again
| PEEK_RMB_SETTLE_LINES (~1 ms) later: down at both looks, held (to rmb / lmb). Else it falls through, d2 not 0 if one
| read down at the first look (and the second look was waited for). Uses d0-d2.
.macro LOOK
    moveq   #0,%d2
    btst    #0,%d7
    beq.s   .La\@
    RMB_DOWN
    bne.s   .La\@
    bset    #0,%d2
.La\@:
    btst    #2,%d7
    beq.s   .Lb\@
    LMB_DOWN
    bne.s   .Lb\@
    bset    #2,%d2
.Lb\@:
    tst.b   %d2
    beq.s   .Le\@                  | none down
    WAITLINES PEEK_RMB_SETTLE_LINES | down: a second look ~1 ms later must agree
    btst    #0,%d2
    beq.s   .Lc\@
    RMB_DOWN
    beq     rmb
.Lc\@:
    btst    #2,%d2
    beq.s   .Le\@
    LMB_DOWN
    beq     lmb
.Le\@:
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
    move.w  PK_TRIGGER(%a5),%d7     | bit 0: the right button, 1: Help, 2: the left button, 3: Del
    move.w  PK_KEYS(%a5),%d4        | bit n: F(n+1) boots a ROM
    suba.l  %a2,%a2                 | no ROM key seen
    moveq   #PEEK_TRIG_RMB+PEEK_TRIG_LMB,%d0
    and.w   %d7,%d0
    beq.s   keys                    | no button to read
    btst    #0,%d7
    beq.s   1f                      | (the left button alone: the pot pins are left alone)
    RMB_SETUP
1:  WAITLINES PEEK_RMB_SETTLE_LINES | the pin settles: 16 lines, ~1 ms (a line still charging reads as pressed)
    LOOK

keys:
    moveq   #PEEK_TRIG_KEYS,%d0
    and.w   %d7,%d0
    or.w    %d4,%d0
    beq     boot                    | no key watched: no keyboard wait at all
    | the keyboard's power-up stream ($FD, the keys held, $FE), each byte answered as Kickstart would, until $FE
    | or PK_LINES raster lines; then the grace
    move.w  PK_LINES(%a5),%d6
    move.b  6(%a6),%d5
kloop:
    LOOK                            | the buttons count while it waits, too (two looks, as above)
    tst.b   %d2
    beq.s   1f
    cmp.w   #PEEK_RMB_SETTLE_LINES,%d6  | (a second look that didn't agree: its lines count towards the wait,
    bls.s   1f                      | so a button that flickers can't stretch it)
    sub.w   #PEEK_RMB_SETTLE_LINES,%d6
1:  move.b  0xbfed01,%d0            | ICR (reading clears it): a byte in the serial port?
    btst    #3,%d0
    beq.s   2f
    move.b  0xbfec01,%d2            | SDR: the key, inverted and rotated
    bset    #6,0xbfee01             | handshake: SPMODE output pulls KDAT low...
    WAITLINES 3                     | ...for three lines (192 us, at least 85 needed)
    bclr    #6,0xbfee01
    not.b   %d2
    ror.b   #1,%d2                  | the raw code, bit 7 set = released
    cmp.b   #BANNER_KEY_HELP,%d2    | Help down: the boot menu, if a trigger
    bne.s   5f
    btst    #1,%d7
    bne     help
5:  cmp.b   #PEEK_KEY_DEL,%d2       | Del down: the same
    bne.s   6f
    btst    #3,%d7
    bne     del
6:  moveq   #0,%d0                  | F1-F10 down ($50-$59): a ROM key, if it has one, and the first seen
    move.b  %d2,%d0
    sub.w   #PEEK_KEY_F1,%d0
    cmp.w   #PEEK_KEY_COUNT-1,%d0
    bhi.s   7f
    btst    %d0,%d4
    beq.s   2f
    cmpa.w  #0,%a2
    bne.s   2f
    add.w   #PEEK_SAY_ROMKEY+1,%d0
    movea.w %d0,%a2                 | (told once the wait is over: Help, Del or a button meanwhile still wins)
    bra.s   2f
7:  cmp.b   #0xfe,%d2               | the end of the stream: nothing that opens the menu in it...
    bne.s   2f
    bset    #15,%d7                 | ...but a USB keyboard converter (PiKVM's too) sends no held keys in it, only
    bne.s   2f                      | ordinary presses after: a key a little after the end counts too
    move.w  #PEEK_HELP_GRACE_LINES,%d6
2:  move.b  6(%a6),%d0              | a line gone by: one fewer to wait
    cmp.b   %d0,%d5
    beq     kloop
    move.b  %d0,%d5
    subq.w  #1,%d6
    bne     kloop
    move.w  %a2,%d2                 | a ROM key held: its image, once
    bne.s   ask2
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
lmb:
    moveq   #PEEK_SAY_LMB,%d2
    bra.s   ask
del:
    moveq   #PEEK_SAY_DEL,%d2
    bra.s   ask
help:
    moveq   #PEEK_SAY_HELP,%d2
ask:
    | the boot menu (or ask2: a ROM key): read the word until the adapter acks it (it then puts the menu, or that ROM,
    | in at the MAGIC read). Unacked after PEEK_ASK_POLLS: FINAL all the same, and the image boots.
ask2:
    add.w   %d2,%d2
    move.l  #PEEK_ASK_POLLS,%d3
4:  tst.w   0(%a4,%d2.w)
    tst.w   PK_ACK(%a5)
    bne.s   boot
    subq.l  #1,%d3
    bne.s   4b

boot:
    btst    #0,%d7
    beq.s   1f
    move.w  #0,0x34(%a6)            | POTGO: the pot pins back to inputs (only if the right button drove them)
1:
    lea     0xf80002,%a0            | the image's own reboot entry (jmp to its reset code), or the menu's
    jmp     R(BANNER_FINAL)
code_end:

    .org PEEK_PARAMS
    .word 0                         | PK_TRIGGER
    .word 0                         | PK_LINES
    .word 0                         | PK_ACK
    .word 0                         | PK_KEYS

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
