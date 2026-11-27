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

// Parameters (all 16-bit words, at BANNER_PARAMS + offset)
#define BP_COLOR_BG       0x00      // COLOR00
#define BP_COLOR_TEXT     0x02      // sprite colour 1 (COLOR17/21/25/29)
#define BP_FRAMES         0x04      // how long to show it, in frames, minus one
#define BP_YSTART         0x06      // first raster line of the text (64-200)
#define BP_ROWS           0x08      // bitmap rows, minus one
#define BP_SPRPOS         0x10      // 8 x SPRxPOS
#define BP_SPRCTL         0x20      // 8 x SPRxCTL
