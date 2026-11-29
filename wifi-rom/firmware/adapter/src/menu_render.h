#pragma once
#include <stdint.h>
#include "menu_model.h"
#include "topaz.h"

/*
 * The boot menu's screen: 640x200 hires, 2 bitplanes, drawn into the rectangles of menu_geometry.h in the style of
 * Kickstart 2.0's Early Startup. Colours (what the 68000 program loads into COLOR00-03): 0 grey $AAA, 1 black $000,
 * 2 white $FFF, 3 blue $68B.
 *
 * Bitplane layout: plane 0 then plane 1, 40 words (80 bytes) a line, 200 lines: planes[plane * 8000 + y * 40 +
 * x / 16], 8000 words (16,000 bytes) a plane, 16,000 words in all. A word is the value the Amiga reads on the bus:
 * the leftmost of its 16 pixels is bit 15, the rightmost bit 0. A uint16_t that the adapter serves as a ROM table
 * word (rom_table_put(i, w)) is therefore written as plain host values, no byte swap. Colour n is bit 0 in plane 0
 * and bit 1 in plane 1.
 *
 * The caller owns the buffer (at run time the ROM table: the adapter has no RAM to spare). Nothing is static
 * but the const fallback font, and the stack use is small.
 */
#define MENU_PLANE_WORDS   8000
#define MENU_PLANES_WORDS  (2 * MENU_PLANE_WORDS)
#define MENU_LINE_WORDS    40

#define MENU_COL_BG     0
#define MENU_COL_BLACK  1
#define MENU_COL_WHITE  2
#define MENU_COL_BLUE   3

// Draws the whole screen. title: NULL or "" = MENU_TITLE_DEF; font: NULL = the built-in 8x8 font.
void menu_render_full(const menu_t *m, const char *title, const topaz_t *font, uint16_t *planes);

// A range of screen lines, first..last inclusive; first > last = empty.
typedef struct { int16_t first, last; } menu_lines_t;

/*
 * The lines whose pixels differ between a render of `before` and one of `after` (same config, entries and title):
 * the 68000 only needs those copied. One range: two changed rows apart come with the lines between them.
 */
menu_lines_t menu_render_dirty(const menu_t *before, const menu_t *after);

/*
 * The quick-switch banner's strip (menu_layout.h, banner mode): MENU_BANNER_LINES hires lines, one plane (colour 1 the
 * text, 0 the band behind it), 40 words a line as above: plane[y * 40 + x / 16]. Centred, top to bottom: "ROM n of m",
 * the name at twice the size, the version ("37.175 (now)" on the running image; a ROM that isn't a Kickstart: its
 * CRC-32), the keys. font: NULL = the built-in 8x8 font (as the menu's).
 */
#define MENU_BANNER_LINES  72
#define MENU_BANNER_WORDS  (MENU_BANNER_LINES * MENU_LINE_WORDS)
#define MENU_BANNER_Y_POS  7
#define MENU_BANNER_Y_NAME 21
#define MENU_BANNER_Y_VER  43
#define MENU_BANNER_Y_KEYS 57
void menu_render_banner(const menu_banner_t *b, const topaz_t *font, uint16_t *plane);
