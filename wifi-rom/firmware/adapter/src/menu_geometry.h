#pragma once

/*
 * The boot menu's screen, in pixels of a 640x200 hires screen (Topaz 8x8). menu_model.c turns mouse clicks into
 * rows and buttons with these rectangles; the renderer draws exactly into them. (x, y) is the top left, (w, h) the
 * size; a point is inside when x <= px < x + w and y <= py < y + h.
 *
 *   y   0- 15  title bar: the title centred, 8 px above and below the text
 *   y  20-147  list box (bevel 4 px) holding MENU_ROWS_VISIBLE rows of 10 px and, right of them, the scroll arrows
 *              (up at the top, down at the bottom: drawn only when rows are off screen that way; a click scrolls a
 *              row); the buttons to its right
 *   y 156-165  status line (the countdown, or the highlighted image's position)
 *   y 176-185  key hints
 *
 * A row is a marker cell (8 px: '*' default, '>' running, both: '*'; a folder on the ROM: row, '<' on Back), the name
 * (32 characters), the note (24).
 */
#define MENU_SCREEN_W      640
#define MENU_SCREEN_H      200
#define MENU_CHAR_W        8
#define MENU_ROWS_VISIBLE  12

#define MENU_TITLE_X       0
#define MENU_TITLE_Y       0
#define MENU_TITLE_W       640
#define MENU_TITLE_H       16

// The list box: its frame, then the rows inside it.
#define MENU_LIST_X        8
#define MENU_LIST_Y        20
#define MENU_LIST_W        488   // 4 + rows 456 + 4 + arrows 20 + 4
#define MENU_LIST_H        128   // 4 + 12 x 10 + 4
#define MENU_ROW_X         12
#define MENU_ROW_Y         24    // row r (0 = the top visible one) is at MENU_ROW_Y + r * MENU_ROW_H
#define MENU_ROW_W         456   // marker 8 + name 32 x 8 + note 24 x 8
#define MENU_ROW_H         10
#define MENU_MARK_X        (MENU_ROW_X)
#define MENU_NAME_X        (MENU_ROW_X + 8)
#define MENU_NOTE_X        (MENU_ROW_X + 8 + 32 * MENU_CHAR_W)

// The scroll arrows (a Kickstart 2.0 style scroller's ends), in the list box right of the rows.
#define MENU_ARROW_X       472
#define MENU_ARROW_W       20
#define MENU_ARROW_H       20
#define MENU_ARROW_UP_Y    (MENU_ROW_Y)
#define MENU_ARROW_DOWN_Y  (MENU_ROW_Y + MENU_ROWS_VISIBLE * MENU_ROW_H - MENU_ARROW_H)
// The slider's track, between the arrows; its knob is at least MENU_KNOB_MIN tall. A click above/below it pages.
#define MENU_SLIDER_Y      (MENU_ARROW_UP_Y + MENU_ARROW_H)
#define MENU_SLIDER_H      (MENU_ARROW_DOWN_Y - MENU_SLIDER_Y)
#define MENU_KNOB_MIN      8

// Buttons, in the order Boot, Set default, Cancel.
#define MENU_BTN_X         504
#define MENU_BTN_W         120
#define MENU_BTN_H         20
#define MENU_BTN_BOOT_Y    28
#define MENU_BTN_DEFAULT_Y 60
#define MENU_BTN_CANCEL_Y  92

#define MENU_STATUS_X      8
#define MENU_STATUS_Y      156
#define MENU_STATUS_W      624
#define MENU_STATUS_H      10

#define MENU_HINT_X        8
#define MENU_HINT_Y        176
#define MENU_HINT_W        624
#define MENU_HINT_H        10

/*
 * THE ICON LAYOUT (the look's MENU_LAYOUT_ICONS, menu_config.h; at the top level only: the ROM: folder is the list):
 *   y   0- 15  title bar (as the list)
 *   y  22- 99  a row of MENU_ICONS_VISIBLE cells of 152 px from x 16 (to 624): in each the ROM chip (64x40, its version
 *              on the label), its marker left of it ('*' default, '>' running, as the list's), the name below in up to
 *              two centred lines of 18 characters; the highlighted cell framed (2 px). The ROM: folder is a folder icon
 *              after the images. Scroll arrows left and right of the row, beside the chips (drawn only while cells are
 *              off screen that way; a click scrolls a cell)
 *   y 112-131  the buttons Boot, Set default, Cancel in a row
 *   y 156-165  status line (the countdown, or "ROM n of m"); y 176-185 key hints (as the list)
 */
#define MENU_ICONS_VISIBLE 4
#define MENU_CELL_X        16    // cell i (0 = the first on screen) is at MENU_CELL_X + i * MENU_CELL_W
#define MENU_CELL_Y        22
#define MENU_CELL_W        152
#define MENU_CELL_H        78
#define MENU_CHIP_W        64
#define MENU_CHIP_H        40
#define MENU_CHIP_DX       ((MENU_CELL_W - MENU_CHIP_W) / 2)   // the chip in its cell
#define MENU_CHIP_DY       6
#define MENU_ICON_MARK_DX  (MENU_CHIP_DX - 14)                 // the marker, left of the chip, centred on it
#define MENU_ICON_MARK_DY  (MENU_CHIP_DY + (MENU_CHIP_H - 8) / 2)
#define MENU_ICON_NAME_DY  52    // the name's first line (a 10 px row, as the list's), the second right below it
#define MENU_ICON_NAME_CHARS 18
#define MENU_ICON_FRAME    2     // the highlight's frame, inside the cell
#define MENU_IARROW_W      14
#define MENU_IARROW_H      MENU_CHIP_H
#define MENU_IARROW_Y      (MENU_CELL_Y + MENU_CHIP_DY)
#define MENU_IARROW_LEFT_X 1
#define MENU_IARROW_RIGHT_X (MENU_CELL_X + MENU_ICONS_VISIBLE * MENU_CELL_W + 1)
#define MENU_IBTN_Y        112   // the buttons, in the order Boot, Set default, Cancel, as wide as the list's
#define MENU_IBTN_BOOT_X   116
#define MENU_IBTN_DEFAULT_X 260
#define MENU_IBTN_CANCEL_X 404

#define MENU_IN(px, py, x, y, w, h) ((px) >= (x) && (px) < (x) + (w) && (py) >= (y) && (py) < (y) + (h))
