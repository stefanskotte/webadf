#pragma once
/*
 * Layout of the switch banner: a tiny ROM the adapter serves for one boot after a long
 * Ctrl+Amiga+Amiga, to show which image comes next (see romswitch.c and banner/banner.S).
 * Shared by the 68000 code and the adapter. Offsets are bytes into the 512 KB ROM space,
 * which the 68000 sees at $F80000.
 *
 * The banner writes no RAM at all: it draws with the sprites in manual mode, the CPU racing the
 * beam, so anything kept in chip or fast RAM across a reset (RAD:, resident modules, other
 * products' boot hooks) is left exactly as it was.
 */
#define BANNER_ROM_BASE   0xF80000
#define BANNER_BLOCK      0x7E000   // code + data live here; only words 0-3 are outside it
#define BANNER_BLOCK_SIZE 0x2000

#define BANNER_PARAMS     0x7EC00   // filled in by the adapter, see below
#define BANNER_FINAL      0x7EE00   // the last loop: must stay in place until the CPU leaves it
#define BANNER_FINAL_SIZE 0x40
#define BANNER_MAGIC      0x7EF00   // the word the last loop polls; reading it tells the adapter to swap
#define BANNER_MARKER     0x5157    // MAGIC holds this until the new image is in place
#define BANNER_BITMAP     0x7F000   // sprite rows: 8 sprites x (DATA, DATB) = 32 bytes per row
#define BANNER_MAX_ROWS   ((BANNER_KEYS - BANNER_BITMAP) / 32)
#define BANNER_KEYS       0x7FC00   // key window: the banner reads word (raw key code) here when a key is pressed;
                                    // the adapter sees which (128 words; the banner ROM has no other way to talk)
#define BANNER_KEY_HELP   0x5F      // Help: the boot menu (the banner goes to its last loop; the adapter puts the menu in)
#define BANNER_KEY_RMB    0x7F      // not a key: the right mouse button was pressed (also the boot menu)
#define BANNER_MENU_READS 1000      // Help / the right button: the banner reads the key word this often (~3 ms)

#define BANNER_KEY_READS  128       // any other key: read this often (~0.4 ms), longer than the adapter is ever away
                                    // from the bus (a link frame): it can't miss it, and acts once per press

#ifndef __ASSEMBLER__
#include <stdbool.h>
#include <stdint.h>
// The table words the banner's (and the menu's) last loop runs on, word index: the FINAL loop and the MAGIC it polls.
// They stay in place while a 68000 sits in that loop.
static inline bool banner_in_hold(uint32_t w) {
    return (w >= BANNER_FINAL / 2 && w < (BANNER_FINAL + BANNER_FINAL_SIZE) / 2) || w == BANNER_MAGIC / 2;
}
#endif

/*
 * The start-up check (banner/peek.S; romswitch.c), served at a power-on or reset when the boot menu's config asks for
 * it (menu_config.h: the trigger, or any ROM's start-up key), to see whether a button or key that opens the menu
 * (the right or left mouse button, Help, Del), or a ROM's key (F1-F10), is held as the Amiga starts. It is not
 * served in place of the image: the table keeps the image, and the CPU comes to the check from the image's own reset
 * vector. While the machine is quiet (held in reset; or a program running from RAM, which must find the ROM as it left
 * it) the adapter only watches the bus. If the first read after the quiet is the reset's vector fetch (words 0-3), it
 * parks the CPU at the image's reset PC (bra.s * there, before the CPU fetches it), puts the check into the block and
 * sends the CPU to it (jmp BANNER_BLOCK beside the loop, then the loop branched to that). Any other first read: the
 * table is never touched.
 * The check reads the buttons (rmb.i) and, if any key is watched, the keyboard's power-up stream ($FD, the keys held,
 * $FE: answered byte by byte, as Kickstart would) and a grace after it, tells the adapter what it found by reading
 * PEEK_SAY + 2 * code, and goes to the FINAL loop: the adapter puts the image back around it (or the boot menu, if it
 * was asked for: its own backup runs first; or a ROM key's image, booted once: the default stays) and releases MAGIC;
 * RESET + JMP $F80002 and the image boots as from the reset. The menu wins over a ROM key: the check only tells the
 * key once its wait is over, with nothing that opens the menu seen. With only buttons watched there is no keyboard
 * wait at all (~1 ms). It writes no RAM at all (no
 * stack: no bsr), only POTGO and CIA-A's serial-port handshake, and every loop in it is bounded.
 */
#define PEEK_PARAMS       BANNER_PARAMS   // the words below, written by the adapter
#define PK_TRIGGER        0x00      // MENU_TRIGGER_* (menu_config.h): PEEK_TRIG_* below
#define PK_LINES          0x02      // keys: how long to wait for the stream's end, in raster lines (64 us each)
#define PK_ACK            0x04      // not 0 once the adapter has taken a "menu" (or ROM key) answer
#define PK_KEYS           0x06      // the ROM keys: bit n set, F(n+1) boots a ROM (one on the board: romswitch.c)
#define PEEK_TRIG_RMB     1         // = MENU_TRIGGER_RMB ...: the right mouse button
#define PEEK_TRIG_HELP    2         // Help
#define PEEK_TRIG_LMB     4         // the left mouse button (CIA-A PRA bit 6)
#define PEEK_TRIG_DEL     8         // Del
#define PEEK_TRIG_KEYS    (PEEK_TRIG_HELP + PEEK_TRIG_DEL)   // the ones that need the keyboard (+: | is a comment to gas)
#define PEEK_KEY_DEL      0x46      // raw key codes: Del
#define PEEK_KEY_F1       0x50      // F1; F1-F10 are $50-$59
#define PEEK_KEY_COUNT    10
#define PEEK_SAY          BANNER_KEYS   // the check reads PEEK_SAY + 2 * PEEK_SAY_*: what it found
#define PEEK_SAY_RMB      1         // the right button is held: the boot menu (read until PK_ACK, at most
                                    // PEEK_ASK_POLLS times)
#define PEEK_SAY_HELP     2         // Help is held (key down in the stream): the boot menu (the same)
#define PEEK_SAY_KEYS_END 3         // the stream ended ($FE) without Help (read BANNER_KEY_READS times: for the log)
#define PEEK_SAY_KEYS_TIMEOUT 4     // no end of the stream within PK_LINES (the same)
#define PEEK_SAY_LMB      5         // the left button is held: the boot menu (read until PK_ACK, as RMB)
#define PEEK_SAY_DEL      6         // Del is held: the boot menu (the same)
#define PEEK_SAY_ROMKEY   16        // + n (1-10): F(n) is held, and boots its ROM once (read until PK_ACK, as RMB; the
                                    // adapter acks it whether or not that ROM is there: not there, the image boots)
#define PEEK_RMB_SETTLE_LINES 16    // the right button: read after POTGO has had 16 raster lines (~1 ms) to settle the pin,
                                    // and only "held" if a second read 16 lines later agrees (a pot line still charging
                                    // reads as pressed: every reset of every board runs this, the trigger's default)
#define PEEK_ASK_POLLS    30000     // a "menu" answer is read until the ACK at most this often (about 220 ms on a 7 MHz
                                    // 68000; unacked, the check goes to FINAL anyway and the image boots)
#define PEEK_HELP_GRACE_LINES 7800 // keys: after the stream's end, ~0.5 s more for a press of any watched key (a USB converter
                                    // sends held keys as presses after its stream; measured: PiKVM's ends at 862 ms)
#define PEEK_KEY_WAIT_MS  1500      // the longest wait for the stream's end (any key watched). A first guess: the
                                    // A500+ keyboard's real time from the reset to $FE is to be measured (the adapter
                                    // logs it: "keyboard: end of its power-up stream after N ms")

// Parameters (all 16-bit words, at BANNER_PARAMS + offset)
#define BP_COLOR_BG       0x00      // COLOR00
#define BP_COLOR_TEXT     0x02      // sprite colour 1 (COLOR17/21/25/29)
#define BP_FRAMES         0x04      // how long to show it, in frames, minus one
#define BP_YSTART         0x06      // first raster line of the text (64-200)
#define BP_ROWS           0x08      // bitmap rows, minus one
#define BP_SPRPOS         0x10      // 8 x SPRxPOS
#define BP_SPRCTL         0x20      // 8 x SPRxCTL
