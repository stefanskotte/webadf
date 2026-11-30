/*
 * wifirom boot menu and quick-switch banner (68000, no OS). Protocol and layout: ../adapter/src/menu_layout.h; the
 * adapter's side is menu_run.c. MP_MODE says which: the menu (below), or the banner (BANNER MODE in menu_layout.h: the
 * same program on a smaller region, MP_LEN bytes, one plane of a 72-line strip, keys and the right button, no
 * pointer). In short: back up MP_LEN bytes of chip RAM at $40000 (the menu: 32 KB) into the adapter over the channel,
 * and only once the adapter has confirmed it (count + CRC-32) use that RAM for a 640x200 hires screen the adapter draws in the ROM
 * table; send keys, clicks and ticks, copy the lines the adapter redraws, and on its answer (STATUS DONE) put the
 * RAM back from the adapter's copy, check it, and leave through the FINAL loop as the banner does (the adapter then
 * puts the chosen image in place: RESET + JMP $F80002).
 *
 * No RAM is written before the confirm (no stack, no variables: registers only). After it, everything the program
 * writes (planes, copper list, pointer sprite, its variables and its stack) lies inside the backed-up region, and
 * the restore is straight-line code that needs none of it.
 *
 * Started again by a reset, it does what the adapter left in MP_STATUS: RESTORE (restore only) or LEAVE (RAM never
 * written: straight to FINAL). A chip reset under it (CIA-A's DDRA cleared) is caught too: menu_layout.h.
 *
 * COLOR00 shows where it is if it hangs: grey $AAA backing up (then the menu's own, MP_COL0; the banner: its blue $036), magenta
 * $F0F not confirmed (RAM untouched), black $000 restoring.
 *
 * Registers: a6 custom, a5 params, a4 channel, a3 RAM pointer (backup) / variables (menu), a2 return address of
 * send, a1 where send goes on a timeout (0: carry on), a0 scratch; d0-d2 send and scratch, d3/d4 pointer x/y
 * (menu), d5 bytes sent, d6 the region's CRC-32 (from the backup), d7 counter / scratch.
 */
#include "../adapter/src/menu_layout.h"
#include "rmb.i"

#define R(off) (BANNER_ROM_BASE + (off))

| the 68000's variables, at MENU_VARS (a3 in the menu loop)
#define V_SEQ   0           /* MP_SEQ last copied */
#define V_JOY   2           /* JOY0DAT last frame */
#define V_BTN   4           /* left button last frame (banner: the right one) (byte, $ff = down) */
#define V_TICK  6           /* frames to the next tick */

| send the byte in d0 (see send)
.macro SEND
    lea     .Lr\@(%pc),%a2
    bra     send
.Lr\@:
.endm

| send the byte in d0 as a control byte (R, P, F: never an event's argument; menu_layout.h)
.macro SENDC
    lea     .Lr\@(%pc),%a2
    bra     sendc
.Lr\@:
.endm

| answer the key byte in CIA-A's serial port (the keyboard waits for this before it sends the next): SPMODE output
| pulls KDAT low for about three raster lines (192 us, at least 85 needed). Uses d1.
.macro KEYACK
    bset    #6,0xbfee01
    move.b  6(%a6),%d1
    addq.b  #3,%d1
.Lk\@:
    cmp.b   6(%a6),%d1
    bne.s   .Lk\@
    bclr    #6,0xbfee01
.endm

| OVL off: chip RAM, not ROM, at $0 (CIA-A DDRA: OVL and LED are outputs; PRA: OVL = 0, LED off)
.macro OVLOFF
    move.b  #3,0xbfe201
    move.b  #2,0xbfe001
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

| a copper move pair setting the pointer register pair at \reg to \addr
.macro CPTR reg, addr
    move.w  #\reg,(%a0)+
    move.w  #((\addr) >> 16),(%a0)+
    move.w  #(\reg + 2),(%a0)+
    move.w  #((\addr) & 0xffff),(%a0)+
.endm

| one CRC-32 step over the byte at (a3)+: d6 = tab[(d6 ^ b) & 255] ^ (d6 >> 8), the table at a0. Uses d1, d2.
.macro CRCSTEP reg
    moveq   #0,%d1
    move.b  (%a3)+,%d1
    eor.b   \reg,%d1
    add.w   %d1,%d1
    add.w   %d1,%d1
    lsr.l   #8,\reg
    move.l  0(%a0,%d1.w),%d2
    eor.l   %d2,\reg
.endm

    .text
    .org 0
    .word 0x1114                    | SSP high word (unused)
    .word 0x4ef9                    | $F80002: jmp entry
    .long R(BANNER_BLOCK)           | reset PC (a reset while it runs starts it again here)

    .org BANNER_BLOCK
entry:
    move.w  #0x2700,%sr
    lea     0xdff000,%a6
    move.w  #0x7fff,0x9a(%a6)       | INTENA: all off
    move.w  #0x7fff,0x9c(%a6)       | INTREQ: clear
    move.w  #0x7fff,0x96(%a6)       | DMACON: all off (no DMA writes RAM)
    | The RESET that brought us here reset CIA-A: OVL is set again and ROM hides chip RAM at $0. Clear it, as
    | Kickstart does, so the region is RAM. The next image's boot sets it again. DDRA stays 3 from here on unless
    | the chips are reset under us (the main board's /RST): the program checks it (menu_layout.h, CHIP RESET).
    OVLOFF
    | A key byte waiting in CIA-A's serial port from before: take it and answer it, so the menu doesn't start with it.
    move.b  0xbfed01,%d0            | ICR (reading clears it)
    btst    #3,%d0
    beq.s   0f
    tst.b   0xbfec01                | SDR
    KEYACK
0:
    move.w  #0x0200,0x100(%a6)      | BPLCON0: no bitplanes, colour burst
    move.w  #0x0000,0x102(%a6)
    move.w  #0x0024,0x104(%a6)      | BPLCON2: sprites in front
    move.w  #0x0c00,0x106(%a6)      | BPLCON3 (ECS/AGA)
    move.w  #0x0011,0x10c(%a6)      | BPLCON4 (AGA)
    move.w  #0,0x1fc(%a6)           | FMODE (AGA)
    move.w  #0x0aaa,0x180(%a6)      | grey: backing up

    lea     R(MENU_PARAMS),%a5
    lea     R(MENU_CHAN),%a4
    lea     untouched(%pc),%a1      | until the confirm, a timeout means: leave, RAM untouched
    moveq   #0,%d5
    tst.w   MP_MODE(%a5)
    beq.s   1f
    RMB_SETUP                       | the banner: the right button (its pin settles during the backup)
    move.w  #BANNER_HR_BG,0x180(%a6)    | and its background while it backs up (not the menu's grey)
1:

    | Started again by a reset before the confirm: RAM was never written, leave (back to the running image).
    cmp.w   #MENU_ST_LEAVE,MP_STATUS(%a5)
    beq     leave
    | Started again by a reset after the backup was confirmed: RAM may hold the menu, the adapter still has
    | the copy. Restore only, against the adapter's CRC (ours is lost).
    cmp.w   #MENU_ST_RESTORE,MP_STATUS(%a5)
    beq.s   2f
    | A reset the adapter didn't see (shorter than ROMSWITCH_ARM_MS): bytes were taken already (MP_ACK not 0), but
    | the status is the old one. Confirmed (OK, DONE): restore as after a reset, its 'R' ends the menu as a Cancel.
    | Not confirmed: leave, RAM untouched.
    tst.w   MP_ACK(%a5)
    beq.s   backup
    cmp.w   #MENU_ST_OK,MP_STATUS(%a5)
    beq.s   2f
    cmp.w   #MENU_ST_DONE,MP_STATUS(%a5)
    bne     leave
2:  move.l  MP_CRC(%a5),%d6
    move.w  MP_ACK(%a5),%d5         | the byte count the adapter is at (parity and low 16 bits are all send needs)
    bra     restore

backup:
    move.w  MP_LEN(%a5),%d7         | the region's length: 4 to MENU_LEN, a multiple of 4, or RAM is left alone
    beq     untouched
    cmp.w   #MENU_LEN,%d7
    bhi     untouched
    moveq   #3,%d0
    and.w   %d7,%d0
    bne     untouched
    subq.w  #1,%d7
    lea     MENU_REGION,%a3
    lea     R(MENU_CRCTAB),%a0
    moveq   #-1,%d6                 | CRC-32, kept inverted until the end
1:  move.b  (%a3),%d0               | the byte (CRCSTEP takes it again, with the post-increment)
    CRCSTEP %d6
    SEND
    dbf     %d7,1b
    not.l   %d6
    cmp.b   #3,0xbfe201             | a chip reset during the backup (DDRA cleared, OVL on): it may hold ROM bytes
    bne     untouched

    move.l  %d6,%d3                 | the CRC, big-endian
    moveq   #3,%d7
2:  rol.l   #8,%d3
    move.b  %d3,%d0
    SEND
    dbf     %d7,2b

    | The adapter set these before acking the last byte. Anything but a full, matching copy: RAM untouched.
    cmp.w   #MENU_ST_OK,MP_STATUS(%a5)
    bne     untouched
    moveq   #0,%d0
    move.w  MP_LEN(%a5),%d0
    cmp.l   MP_CNT(%a5),%d0
    bne     untouched
    cmp.l   MP_CRC(%a5),%d6
    bne     untouched

    | ---- confirmed: from here on RAM has to be put back whatever happens
    tst.w   MP_MODE(%a5)
    bne     bshow
    lea     MENU_STACK,%sp
    lea     lost(%pc),%a1           | a timeout now: the adapter is lost, restore and leave
    lea     MENU_VARS,%a3

    lea     MENU_COPPER,%a0
    CPTR    0xe0, MENU_PLANE0       | BPL1PT
    CPTR    0xe4, MENU_PLANE1       | BPL2PT
    CPTR    0x120, MENU_SPRITE      | SPR0PT: the pointer
    CPTR    0x124, MENU_NULLSPR     | SPR1PT-SPR7PT: an empty sprite
    CPTR    0x128, MENU_NULLSPR
    CPTR    0x12c, MENU_NULLSPR
    CPTR    0x130, MENU_NULLSPR
    CPTR    0x134, MENU_NULLSPR
    CPTR    0x138, MENU_NULLSPR
    CPTR    0x13c, MENU_NULLSPR
    move.l  #0xfffffffe,(%a0)+      | end
    clr.l   MENU_NULLSPR
    lea     R(MENU_PTRIMG),%a0
    lea     MENU_SPRITE,%a2
    moveq   #13-1,%d7               | 52 bytes: POS, CTL, 11 lines, end
3:  move.l  (%a0)+,(%a2)+
    dbf     %d7,3b

    move.w  #320,%d3                | the pointer starts in the middle
    move.w  #100,%d4
    bsr     setptr
    clr.w   V_SEQ(%a3)
    move.w  0xa(%a6),V_JOY(%a3)     | JOY0DAT
    moveq   #0,%d0
    btst    #6,0xbfe001             | the left button (port 0: CIA-A PRA bit 6, low = down)
    seq     %d0
    move.b  %d0,V_BTN(%a3)          | held already: not a click
    move.w  #MENU_TICK_FRAMES-1,V_TICK(%a3)
    bsr     copy                    | the whole screen (SEQ 1, lines 0-199), before the display goes on

    move.w  #0x2c81,0x8e(%a6)       | DIWSTRT
    move.w  #0xf4c1,0x90(%a6)       | DIWSTOP: 200 lines
    move.w  #0x003c,0x92(%a6)       | DDFSTRT (hires)
    move.w  #0x00d4,0x94(%a6)       | DDFSTOP
    move.w  #0,0x108(%a6)           | BPL1MOD
    move.w  #0,0x10a(%a6)           | BPL2MOD
    move.w  MP_COL0(%a5),0x180(%a6) | the colours of the config's look (menu_render.h's roles), as the adapter wrote them
    move.w  MP_COL1(%a5),0x182(%a6)
    move.w  MP_COL2(%a5),0x184(%a6)
    move.w  MP_COL3(%a5),0x186(%a6)
    move.w  #0x0e44,0x1a2(%a6)      | the pointer's colours (COLOR17-19), as Kickstart 2.0+ has them
    move.w  #0x0000,0x1a4(%a6)
    move.w  #0x0eec,0x1a6(%a6)
    move.l  #MENU_COPPER,0x80(%a6)  | COP1LC
    move.w  %d0,0x88(%a6)           | COPJMP1
    move.w  #0xa200,0x100(%a6)      | BPLCON0: hires, 2 bitplanes, colour burst
    move.w  #0x83a0,0x96(%a6)       | DMACON: DMAEN, BPLEN, COPEN, SPREN

loop:
    WAITFRAME
    cmp.b   #3,0xbfe201             | DDRA cleared: a chip reset (display off, OVL on): restore and leave
    bne     lost
    tst.w   MP_MODE(%a5)
    bne     brmb                    | the banner: no pointer, the right button
    | ---- the mouse: JOY0DAT counters (Y high byte, X low byte), deltas since the last frame
    move.w  0xa(%a6),%d0
    move.w  V_JOY(%a3),%d1
    move.w  %d0,V_JOY(%a3)
    move.b  %d0,%d2
    sub.b   %d1,%d2
    ext.w   %d2
    add.w   %d2,%d2                 | a count = 2 hires pixels (1 lores), as tall as a line
    add.w   %d2,%d3
    bpl.s   1f
    moveq   #0,%d3
1:  cmp.w   #639,%d3
    ble.s   2f
    move.w  #639,%d3
2:  move.w  %d0,%d2
    lsr.w   #8,%d2
    lsr.w   #8,%d1
    sub.b   %d1,%d2
    ext.w   %d2
    add.w   %d2,%d4
    bpl.s   3f
    moveq   #0,%d4
3:  cmp.w   #199,%d4
    ble.s   4f
    move.w  #199,%d4
4:  bsr     setptr

    | ---- the left button: a press is a click at the pointer
    moveq   #0,%d0
    btst    #6,0xbfe001
    seq     %d0
    move.b  V_BTN(%a3),%d1
    move.b  %d0,V_BTN(%a3)
    tst.b   %d0
    beq.s   nobtn
    tst.b   %d1
    bne.s   nobtn
    moveq   #MENU_EV_MOUSE,%d0
    SEND
    move.w  %d3,%d0
    lsr.w   #8,%d0
    or.b    #MENU_M_LEFT,%d0
    SEND
    move.b  %d3,%d0
    SEND
    move.b  %d4,%d0
    SEND
    bsr     after
nobtn:
    | ---- the keyboard: a byte in CIA-A's serial port (ICR bit 3; reading ICR clears it)
    move.b  0xbfed01,%d0
    btst    #3,%d0
    beq.s   nokey
    move.b  0xbfec01,%d7            | SDR: the key, inverted and rotated
    KEYACK
    not.b   %d7
    ror.b   #1,%d7                  | the raw key code, bit 7 set = released
    moveq   #MENU_EV_KEY,%d0
    SEND
    move.b  %d7,%d0
    SEND
    bsr     after
nokey:
    | ---- the tick, every MENU_TICK_FRAMES frames: the countdown, and the heartbeat
    subq.w  #1,V_TICK(%a3)
    bpl     loop
    move.w  #MENU_TICK_FRAMES-1,V_TICK(%a3)
    moveq   #MENU_EV_TICK,%d0
    SEND
    bsr     after
    bra     loop

| ---- banner mode, confirmed: the strip (one hires plane) where the sprite banner had its text, in a band of its
| own colour; the rest of the screen the background (menu_layout.h, BANNER MODE). Then the menu's loop, which comes
| to brmb instead of the pointer and the left button.
bshow:
    lea     BANNER_HR_STACK,%sp
    lea     lost(%pc),%a1           | a timeout now: the adapter is lost, restore and leave
    lea     BANNER_HR_VARS,%a3
    lea     BANNER_HR_COPPER,%a0
    CPTR    0xe0, BANNER_HR_PLANE   | BPL1PT
    move.l  #0x01800000+BANNER_HR_BG,(%a0)+
    move.l  #((BANNER_HR_Y0 << 24) + 0x01fffe),(%a0)+   | wait for the strip's first line
    move.l  #0x01800000+BANNER_HR_BAND,(%a0)+
    move.l  #((BANNER_HR_Y1 << 24) + 0x01fffe),(%a0)+   | and for the line after it
    move.l  #0x01800000+BANNER_HR_BG,(%a0)+
    move.l  #0xfffffffe,(%a0)+      | end
    clr.w   V_SEQ(%a3)
    st      V_BTN(%a3)              | the right button "down" until seen up: one held from before isn't a press
    move.w  #MENU_TICK_FRAMES-1,V_TICK(%a3)
    bsr     copy                    | the whole strip (SEQ 1), before the display goes on
    lea     0x142(%a6),%a0          | SPR0CTL...: no sprite DMA, and none left armed from before
    moveq   #8-1,%d7
1:  clr.w   (%a0)
    addq.l  #8,%a0
    dbf     %d7,1b
    move.w  #((BANNER_HR_Y0 << 8) + 0x81),0x8e(%a6)  | DIWSTRT: the strip only
    move.w  #((BANNER_HR_Y1 << 8) + 0xc1),0x90(%a6)  | DIWSTOP
    move.w  #0x003c,0x92(%a6)       | DDFSTRT (hires)
    move.w  #0x00d4,0x94(%a6)       | DDFSTOP
    move.w  #0,0x108(%a6)           | BPL1MOD
    move.w  #BANNER_HR_BG,0x180(%a6)
    move.w  #BANNER_HR_TEXT,0x182(%a6)
    move.l  #BANNER_HR_COPPER,0x80(%a6)  | COP1LC
    move.w  %d0,0x88(%a6)           | COPJMP1
    move.w  #0x9200,0x100(%a6)      | BPLCON0: hires, 1 bitplane, colour burst
    move.w  #0x8380,0x96(%a6)       | DMACON: DMAEN, BPLEN, COPEN
    bra     loop

| the banner's right button: a press (down now, up the frame before) is 'M' with MENU_M_RIGHT at 0, 0
brmb:
    moveq   #0,%d0
    RMB_DOWN
    seq     %d0
    move.b  V_BTN(%a3),%d1
    move.b  %d0,V_BTN(%a3)
    tst.b   %d0
    beq     nobtn
    tst.b   %d1
    bne     nobtn
    moveq   #MENU_EV_MOUSE,%d0
    SEND
    moveq   #MENU_M_RIGHT,%d0
    SEND
    moveq   #0,%d0
    SEND
    moveq   #0,%d0
    SEND
    bsr     after
    bra     nobtn

| After an event: DONE ends it (never returns: the stack is given up), else copy a redraw.
after:
    cmp.w   #MENU_ST_DONE,MP_STATUS(%a5)
    beq     done
| Copies the lines MP_FIRST..MP_LAST of both planes from the table if MP_SEQ moved. Uses d0-d2, d7, a0, a2.
copy:
    move.w  MP_SEQ(%a5),%d0
    cmp.w   V_SEQ(%a3),%d0
    beq.s   9f
    move.w  %d0,V_SEQ(%a3)
    move.w  MP_FIRST(%a5),%d0
    move.w  MP_LAST(%a5),%d1
    move.w  #199,%d2                | the last line: the menu's 200, or the banner's strip
    tst.w   MP_MODE(%a5)
    beq.s   0f
    move.w  #BANNER_HR_LINES-1,%d2
0:  cmp.w   %d2,%d1
    bls.s   1f
    move.w  %d2,%d1
1:  cmp.w   %d1,%d0
    bhi.s   9f
    sub.w   %d0,%d1                 | lines - 1
    mulu    #80,%d0
    move.l  %d0,%d2                 | byte offset of the first line in a plane
    lea     R(MENU_SCREEN),%a0
    adda.l  %d2,%a0
    lea     MENU_PLANE0,%a2
    adda.l  %d2,%a2
    move.w  %d1,%d7
2:  moveq   #20-1,%d0               | 80 bytes a line
3:  move.l  (%a0)+,(%a2)+
    dbf     %d0,3b
    dbf     %d7,2b
    tst.w   MP_MODE(%a5)            | the banner: one plane
    bne.s   9f
    lea     R(MENU_SCREEN + 16000),%a0
    adda.l  %d2,%a0
    lea     MENU_PLANE1,%a2
    adda.l  %d2,%a2
    move.w  %d1,%d7
4:  moveq   #20-1,%d0
5:  move.l  (%a0)+,(%a2)+
    dbf     %d0,5b
    dbf     %d7,4b
9:  rts

| The pointer sprite's POS and CTL words for x = d3 (0-639 hires), y = d4 (0-199). Uses d0-d2.
setptr:
    move.w  %d3,%d0
    lsr.w   #1,%d0
    add.w   #0x80,%d0               | hstart, lores
    move.w  %d4,%d1
    add.w   #0x2c,%d1               | vstart (below 256)
    lsl.w   #8,%d1
    move.w  %d0,%d2
    lsr.w   #1,%d2
    or.w    %d2,%d1
    move.w  %d1,MENU_SPRITE         | SPRxPOS: vstart, hstart >> 1
    add.w   #0x0b00,%d1             | vstop = vstart + 11 lines (below 256)
    clr.b   %d1
    moveq   #1,%d2
    and.w   %d0,%d2
    or.w    %d2,%d1
    move.w  %d1,MENU_SPRITE+2       | SPRxCTL: vstop, hstart bit 0
    rts

| ---- the way out. DONE (an action chosen) and lost (the adapter stopped answering) restore RAM; so does a
| restart after a reset (STATUS RESTORE). None of this uses the stack or the variables: they are in the region.
lost:
done:
    move.w  #0x7fff,0x96(%a6)       | DMA off: the copper list and the planes are about to go
    move.w  #0x0200,0x100(%a6)
    move.w  MP_ACK(%a5),%d5         | lost: the byte that timed out may not have been taken; go on from the adapter's count
restore:
    move.w  #0x0000,0x180(%a6)      | black: restoring
    suba.l  %a1,%a1                 | timeouts now: carry on (RAM goes back whatever the channel does)
    moveq   #MENU_EV_RESTORE,%d0
    SENDC
again:
    OVLOFF                          | (again: a chip reset turns OVL on)
    lea     R(MENU_BUF),%a0
    lea     MENU_REGION,%a3
    move.w  MP_LEN(%a5),%d7         | (checked at the backup: confirmed, it is the region's length)
    lsr.w   #2,%d7
    subq.w  #1,%d7
1:  move.l  (%a0)+,(%a3)+           | a plain copy from ROM
    dbf     %d7,1b
    | Check: the restored region's CRC-32 must be the backup's (ours, or after a reset the adapter's).
    lea     MENU_REGION,%a3
    lea     R(MENU_CRCTAB),%a0
    moveq   #-1,%d3
    move.w  MP_LEN(%a5),%d7
    subq.w  #1,%d7
2:  CRCSTEP %d3
    dbf     %d7,2b
    not.l   %d3
    cmp.b   #3,0xbfe201             | a chip reset meanwhile: writes may be lost and reads were ROM. Once more.
    bne.s   again
    moveq   #MENU_RES_FAIL,%d0
    cmp.l   %d6,%d3
    bne.s   3f
    cmp.l   MP_CRC(%a5),%d3
    bne.s   3f
    moveq   #MENU_RES_PASS,%d0
3:  SENDC
    bra.s   leave

untouched:
    move.w  #0x0f0f,0x180(%a6)      | magenta: not confirmed, RAM untouched (until the hand-over)
leave:
    move.w  #0x7fff,0x96(%a6)
    lea     0xf80002,%a0            | the image's own reboot entry
    jmp     R(BANNER_FINAL)

| Sends byte d0 as byte number d5 (menu_layout.h), then d5 += 1. Returns through a2; on a timeout goes to a1, or
| returns as well if a1 is 0. Uses d1, d2. sendc: the same, as a control byte.
sendc:
    moveq   #0,%d1
    move.b  %d0,%d1
    bset    #9,%d1
    bra.s   0f
send:
    moveq   #0,%d1
    move.b  %d0,%d1
0:  btst    #0,%d5
    beq.s   1f
    bset    #8,%d1
1:  add.w   %d1,%d1
    addq.l  #1,%d5
    move.l  #MENU_POLLS,%d2
2:  tst.w   0(%a4,%d1.w)            | the channel read
    cmp.w   MP_ACK(%a5),%d5         | acked?
    beq.s   3f
    subq.l  #1,%d2
    bne.s   2b
    move.l  %a1,%d1
    beq.s   3f
    jmp     (%a1)
3:  jmp     (%a2)
code_end:

    .org BANNER_PARAMS
    .rept MP_WORDS
    .word 0                         | ACK, STATUS, CNT, CRC, SEQ, FIRST, LAST, TARGET, ..., COL0-3: the adapter writes them
    .endr

    .org BANNER_FINAL
final:
    cmp.w   #BANNER_MARKER,R(BANNER_MAGIC)
    beq.s   final
    .balignw 4,0x4e71               | RESET and the JMP after it must share a longword (prefetch)
    reset
    jmp     (%a0)

    .org BANNER_MAGIC
    .word BANNER_MARKER

    | CRC-32 (IEEE, reflected, polynomial $EDB88320): the table, worked out by the assembler (build.sh checks it
    | against zlib's).
    .org MENU_CRCTAB
    .set crcn, 0
    .rept 256
    .set crcv, crcn
    .rept 8
    .if crcv & 1
    .set crcv, (crcv >> 1) ^ 0xedb88320
    .else
    .set crcv, crcv >> 1
    .endif
    .endr
    .long crcv
    .set crcn, crcn + 1
    .endr

    | The Kickstart 2.0+ pointer (intuition's default, the same words as in the 3.1 ROMs): POS, CTL, 11 lines of
    | DATA/DATB, the end. setptr fills in POS and CTL.
    .org MENU_PTRIMG
    .word 0x0000, 0x0000
    .word 0xc000, 0x4000, 0x7000, 0xb000, 0x3c00, 0x4c00, 0x3f00, 0x4300
    .word 0x1fc0, 0x20c0, 0x1fc0, 0x2000, 0x0f00, 0x1100, 0x0d80, 0x1280
    .word 0x04c0, 0x0940, 0x0460, 0x08a0, 0x0020, 0x0040
    .word 0x0000, 0x0000

    .org 0x80000
