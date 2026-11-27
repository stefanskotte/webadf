/*
 * wifirom switch banner (68000, no OS, no RAM).
 *
 * Served for one boot after a long Ctrl+Amiga+Amiga. Shows a coloured screen with a few lines of
 * text the adapter has rendered into BANNER_BITMAP, for BP_FRAMES frames, then polls BANNER_MAGIC from
 * ROM. That read tells the adapter to load the chosen image around this loop; when MAGIC stops reading
 * BANNER_MARKER the new image is in place, and the CPU reboots into it the way exec's ColdReboot()
 * does: RESET (boards and chips reset) then a jump through the new ROM's $F80002.
 *
 * Text is drawn with all 8 sprites in manual mode (DMA off), the CPU writing each raster line's data
 * as the beam reaches it, so nothing is ever written to chip or fast RAM.
 *
 * Keys: once a frame the banner checks CIA-A for a key from the keyboard (doing the handshake itself),
 * and reads the word at BANNER_KEYS + 2 * raw key code (BANNER_KEY_READS times): the adapter sees that read and acts on it
 * (step, pick a number), redrawing the text in the table. Every key restarts the countdown; Return,
 * Enter and Esc end it at once (for Esc the adapter has put the current image back as the choice).
 *
 * Help, or a press of the right mouse button (read each frame, rmb.i; reported as BANNER_KEY_RMB), asks for the
 * boot menu: the banner reads that key word for a few ms (so the adapter's sampling can't miss it) and goes to its
 * last loop, where the adapter puts the menu program in instead of an image.
 */
#include "../adapter/src/banner_layout.h"
#include "rmb.i"

#define R(off) (BANNER_ROM_BASE + (off))

    .text
    .org 0
    .word 0x1114                    | SSP high word (unused: no stack)
    .word 0x4ef9                    | $F80002: jmp entry (the ColdReboot path jumps here)
    .long R(BANNER_BLOCK)           | reset PC

    .org BANNER_BLOCK
entry:
    move.w  #0x2700,%sr
    lea     0xdff000,%a6
    move.w  #0x7fff,0x9a(%a6)       | INTENA: all off
    move.w  #0x7fff,0x9c(%a6)       | INTREQ: clear
    move.w  #0x7fff,0x96(%a6)       | DMACON: all off (sprites run in manual mode)
    | Sprites only show inside the display window, which needs at least one bitplane (OCS), or
    | BRDSPRT on ECS/AGA. So: one bitplane with its DMA off and BPL1DAT held at 0 (plain COLOR00, no RAM
    | read or written), ECSENA so ECS/AGA Denise honours BPLCON3, and BRDSPRT as well.
    move.w  #0x1201,0x100(%a6)      | BPLCON0: 1 bitplane, colour burst, ECSENA
    move.w  #0,0x102(%a6)
    move.w  #0x0024,0x104(%a6)
    move.w  #0x0c02,0x106(%a6)      | BPLCON3: BRDSPRT (ECS/AGA; OCS has no BPLCON3)
    move.w  #0,0x110(%a6)           | BPL1DAT = 0
    move.w  #0x0011,0x10c(%a6)      | BPLCON4 (AGA)
    move.w  #0,0x1fc(%a6)           | FMODE (AGA)
    move.w  #0x2c81,0x8e(%a6)       | DIWSTRT
    move.w  #0x2cc1,0x90(%a6)       | DIWSTOP
    RMB_SETUP
    st      %d4                     | right button "down" until seen up: one held from before isn't a press

    lea     R(BANNER_PARAMS),%a5
    move.w  BP_COLOR_BG(%a5),0x180(%a6)
    move.w  BP_COLOR_TEXT(%a5),%d0
    move.w  %d0,0x1a2(%a6)          | COLOR17, 21, 25, 29: colour 1 of each sprite pair
    move.w  %d0,0x1aa(%a6)
    move.w  %d0,0x1b2(%a6)
    move.w  %d0,0x1ba(%a6)

    lea     0x140(%a6),%a1          | SPR0POS
    lea     BP_SPRPOS(%a5),%a2
    lea     BP_SPRCTL(%a5),%a3
    moveq   #7,%d1
1:  move.w  (%a3)+,2(%a1)           | SPRxCTL (disarms)
    move.w  (%a2)+,(%a1)            | SPRxPOS
    addq.l  #8,%a1
    dbf     %d1,1b

    lea     R(BANNER_KEYS),%a4
    moveq   #0,%d5
    move.w  BP_FRAMES(%a5),%d7
frame:
    move.w  BP_YSTART(%a5),%d1
2:  cmp.b   6(%a6),%d1              | VHPOSR high byte = line (low 8 bits)
    beq.s   2b                      | leave the start line if we are on it
3:  cmp.b   6(%a6),%d1
    bne.s   3b                      | then wait for it to come round
    lea     R(BANNER_BITMAP),%a0
    move.w  BP_ROWS(%a5),%d6
    move.w  #0x0058,0x180(%a6)      | a lighter band behind the text rows
row:
    move.l  (%a0)+,0x144(%a6)       | SPRxDATA then SPRxDATB (DATA arms the sprite)
    move.l  (%a0)+,0x14c(%a6)
    move.l  (%a0)+,0x154(%a6)
    move.l  (%a0)+,0x15c(%a6)
    move.l  (%a0)+,0x164(%a6)
    move.l  (%a0)+,0x16c(%a6)
    move.l  (%a0)+,0x174(%a6)
    move.l  (%a0)+,0x17c(%a6)
    | BPL1DAT = 0, inside the display window and before the beam reaches the text (about colour clock
    | 100 of 112): a line without bitplane data counts as border, where OCS/ECS Denise hides sprites.
    move.w  %d5,0x110(%a6)
    addq.b  #1,%d1
4:  cmp.b   6(%a6),%d1
    bne.s   4b
    dbf     %d6,row
    move.w  BP_COLOR_BG(%a5),0x180(%a6)   | end of the band
    moveq   #0,%d0                  | below the text: blank
    move.l  %d0,0x144(%a6)
    move.l  %d0,0x14c(%a6)
    move.l  %d0,0x154(%a6)
    move.l  %d0,0x15c(%a6)
    move.l  %d0,0x164(%a6)
    move.l  %d0,0x16c(%a6)
    move.l  %d0,0x174(%a6)
    move.l  %d0,0x17c(%a6)
    | keyboard: a byte in CIA-A's serial port (ICR bit 3; reading ICR clears it)
    move.b  0xbfed01,%d0
    btst    #3,%d0
    beq.s   nokey
    move.b  0xbfec01,%d2            | SDR: the key, inverted and rotated
    bset    #6,0xbfee01             | handshake: SPMODE output pulls KDAT low...
    move.b  6(%a6),%d3
    addq.b  #3,%d3
5:  cmp.b   6(%a6),%d3              | ...for about three raster lines (192 us, at least 85 needed)
    bne.s   5b
    bclr    #6,0xbfee01
    not.b   %d2
    ror.b   #1,%d2                  | d2 = key code, bit 7 set = released
    bmi.s   nokey
    andi.w  #0x7f,%d2
    cmp.b   #BANNER_KEY_HELP,%d2    | Help: the boot menu
    beq.s   menu
    move.w  %d2,%d3
    add.w   %d3,%d3
    move.w  #BANNER_KEY_READS-1,%d0 | tell the adapter: it samples the bus, and may be away for a link frame meanwhile
6:  tst.w   0(%a4,%d3.w)            | (it acts once per press)
    dbf     %d0,6b
    move.w  BP_FRAMES(%a5),%d7      | restart the countdown
    cmp.b   #0x44,%d2               | Return
    beq.s   go
    cmp.b   #0x43,%d2               | keypad Enter
    beq.s   go
    cmp.b   #0x45,%d2               | Esc (the adapter has made the current image the choice)
    beq.s   go
nokey:
    | the right mouse button: a press (down now, up the frame before) asks for the boot menu too
    move.b  %d4,%d3                 | the frame before
    RMB_DOWN
    seq     %d4                     | $ff = down now
    bne.s   2f                      | up
    tst.b   %d3
    bne.s   2f                      | down the frame before too: held, not a press
    moveq   #BANNER_KEY_RMB,%d2
    bra.s   menu
2:  dbf     %d7,frame
    bra.s   go
menu:
    | Help or the right button: read its key word for about 3 ms, so no gap in the adapter's sampling can hide it
    add.w   %d2,%d2
    move.w  #BANNER_MENU_READS-1,%d3
3:  tst.w   0(%a4,%d2.w)
    dbf     %d3,3b
go:
    lea     0xf80002,%a0            | the new ROM's own reboot entry (jmp to its start code)
    jmp     R(BANNER_FINAL)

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
