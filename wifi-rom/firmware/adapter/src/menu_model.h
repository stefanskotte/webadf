#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "menu_config.h"
#include "rom_store.h"

/*
 * The boot menu's logic, pure (no flash, no SDK, no table): which rows show, the highlight, scrolling, keys, mouse
 * clicks, the countdown and the action the menu ends with. The renderer (Task 3) draws it, the ROM-side code feeds
 * it keys and clicks. It lives in an unused part of the ROM table at run time, so it is small and copies nothing:
 * rows are entry indices and the names are read through the accessors, from the config and rom_kickstart_name.
 *
 * Rows: the entries (rom_store_order) this adapter can serve (rom_entry_servable), minus the ones the config hides
 * (MENU_FLAG_HIDDEN) unless it is the default or the running image: those two are always rows (as the banner lists
 * them: rom_listed.h), so a menu opened while a hidden image runs still highlights it. Config items naming no entry are
 * ignored, except library items (MENU_FLAG_LIBRARY: a ROM of webadf's ROM: library): after the entries, one row per
 * library item, in the config's order, that no entry has the crc and size of, this adapter could serve (its size) and
 * the config doesn't hide. A library row has no markers; its note is the item's, else "from ROM:".
 *
 * Keys (raw Amiga codes, key-down only; a key-up, bit 7, is ignored and doesn't stop the countdown, so releasing
 * the key that opened the menu does nothing): Up $4C and Down $4D (also the cursor Left $4F / Right $4E) move the
 * highlight, wrapping; 1-9 (and 0 = tenth, the keypad digits) pick the n-th row; Return $44 and keypad Enter $43
 * boot; Esc $45 cancels; D $22 sets the default; anything else, Help $5F included, only stops the countdown.
 * Mouse (menu_geometry.h): a click on a row highlights it, a second click on the same row within MENU_DOUBLE_MS
 * boots it; the Boot, Set default and Cancel buttons do what they say; a scroll arrow (shown while rows are off screen
 * that way: menu_more_above/below) scrolls the list a row, the highlight pushed along if it would leave the screen.
 *
 * Countdown: the config's (0 = off, else 3..60 s; no config = 10 s) boots the highlighted image when it runs out.
 * Any key or click stops it for good. Boot and the countdown are boot-once. Set default (D, the button) moves the
 * default (default_idx, the ★) to the highlighted row and the menu stays open (MA_REDRAW): the caller saves the new
 * default when the menu ends, whatever it ends with, so a default can be set and another image booted once.
 *
 * Fetch (library rows): Boot on a library row (Return, Enter, the Boot button, a double click) doesn't end the menu: it
 * starts a fetch (fetch = the item, MA_REDRAW: the status line says "Fetching <name> over Wi-Fi..."), which the caller
 * carries out (menu_run.c and link.c: the main board uploads it as a once image) and reports with menu_fetch_progress
 * and menu_fetch_failed; once the image is in the store the caller ends the menu itself, booting it. While a fetch
 * runs, Boot (any row) is ignored, and Esc or the Cancel button cancel the fetch (back to choosing, the menu stays)
 * instead of the menu. The countdown never fetches: run out on a library row it only stops (with no board row at all
 * it never runs). Set default on a library
 * row does nothing. "Fetch failed" stays on the status line until the next key or click.
 */
#define MENU_DOUBLE_MS 400

typedef enum { MA_NONE, MA_REDRAW, MA_BOOT, MA_SET_DEFAULT, MA_CANCEL } menu_action_t;

typedef struct {
    const rom_entry_t *e;      // the entries, in menu order
    const menu_config_t *c;    // the config, or NULL (defaults)
    uint32_t tick_ms, click_ms;
    uint16_t remaining_ms;     // countdown left while `counting`
    int8_t default_idx, running_idx;   // entry indices, -1 for none (default_idx moves with Set default)
    uint8_t nrows, hl, top;    // rows shown, the highlighted row, the first row on screen
    int8_t click_row;          // row of the last click, -1 for none
    bool counting, ticking;    // the countdown runs; menu_tick has a baseline
    int8_t fetch;              // the config item being fetched (a library row's), -1 for none
    int8_t fetch_pct;          // its progress, 0-100, or -1 before the first bytes
    bool fetch_failed;         // the last fetch failed: the status line says so until the next key or click
    uint8_t row[ROM_STORE_MAX + MENU_ITEMS_MAX];   // row -> entry index, or MENU_ROW_LIB | config item index
} menu_t;
#define MENU_ROW_LIB 0x80u

/*
 * e[0..n) in menu order, c the config (NULL = defaults, and then no name or note overrides), default_idx and
 * running_idx entry indices (or -1), start_idx the entry to highlight first (the banner's image, or the running
 * one for a RESTART): if it isn't a row, the default's row, else the first. The countdown starts at the first
 * menu_tick.
 */
void menu_init(menu_t *m, const rom_entry_t *e, int n, const menu_config_t *c, int default_idx, int running_idx,
               int start_idx);
menu_action_t menu_key(menu_t *m, uint8_t raw);
menu_action_t menu_click(menu_t *m, uint16_t x, uint16_t y, uint32_t now_ms);
menu_action_t menu_tick(menu_t *m, uint32_t now_ms);

// The entry index MA_BOOT acts on (the highlighted row's), -1 if there are no rows or it is a library row.
// (MA_SET_DEFAULT: no longer an ending; Set default moves default_idx.)
int menu_chosen(const menu_t *m);
// The config item a row shows if it is a library row, else -1.
int menu_row_library(const menu_t *m, int row);
// The fetch's progress (0-100) / its failure (the fetch ends: back to choosing, "Fetch failed"). No-ops with no fetch.
void menu_fetch_progress(menu_t *m, int pct);
void menu_fetch_failed(menu_t *m);

// For the renderer. row is 0..nrows-1 (the list), the visible ones being top..top+MENU_ROWS_VISIBLE-1.
const char *menu_row_name(const menu_t *m, int row);   // the config's name, else what the banner shows
// The same for an entry index, a row or not (the running image may be one the menu hides).
const char *menu_entry_name(const menu_t *m, int idx);
const char *menu_row_note(const menu_t *m, int row);   // the config's note, else "" ("from ROM:" for a library row)
bool menu_row_is_default(const menu_t *m, int row);
bool menu_row_is_running(const menu_t *m, int row);
// Rows off screen above the first one shown / below the last one: the renderer's scroll arrows.
bool menu_more_above(const menu_t *m);
bool menu_more_below(const menu_t *m);
// Seconds the countdown has left, rounded up, or 0 if it isn't running.
int menu_countdown_secs(const menu_t *m);
