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
 * Rows (the top level): the entries (rom_store_order) this adapter can serve (rom_entry_servable), minus the ones the
 * config hides (MENU_FLAG_HIDDEN) unless it is the default or the running image: those two are always rows (as the
 * banner lists them: rom_listed.h), so a menu opened while a hidden image runs still highlights it. Config items naming
 * no entry are ignored, and so are library items (MENU_FLAG_LIBRARY, sent by older webadf versions: the ROM: library
 * now comes through the folder), whatever they name. Then, if the caller adds it (menu_folder: menu_run.c does on a
 * 16-bit board), the folder row "ROM:" (folder marker, note "folder"): never highlighted first unless it is the only
 * row, never booted by the countdown (run out on it, the countdown only stops).
 *
 * THE FOLDER (Boot on the ROM: row enters it; the countdown has stopped by then, as any key or click stops it): row 0
 * "Back" (back marker), then the library entries loaded so far (menu_lib_update: the caller pages them in from the
 * main board into a cache in the table's scratch, menu_run.c), then a tail row while there is more: "Loading..."
 * (more known to exist or a page on its way; not selectable), "Couldn't load ROM:" (a request made no progress:
 * selectable, Boot on it retries: menu_lib_failed), or "..." (the cache is full: paging stops; not selectable). An
 * entry that is on the board (an entry with its crc and size, servable) shows "on board" (and that entry's markers):
 * Boot on it boots that entry (MA_BOOT, as its board row would), Set default makes that entry the default. Boot on
 * another entry fetches it (below); Set default on it does nothing. Back (Boot on it), Esc and the Cancel button go
 * back to the top level, the highlight on the ROM: row; while a fetch runs, Esc / Cancel cancel the fetch first (a
 * second one goes back). Up/Down skip a row that isn't selectable and stop at the ends, at both levels (no
 * wrapping). Entering again keeps what was loaded (a failed load is retried).
 *
 * Keys (raw Amiga codes, key-down only; a key-up, bit 7, is ignored and doesn't stop the countdown, so releasing
 * the key that opened the menu does nothing): Up $4C and Down $4D (also the cursor Left $4F / Right $4E) move the
 * highlight, stopping at the ends; 1-9 (and 0 = tenth, the keypad digits) pick the n-th row (if selectable); Return $44 and keypad
 * Enter $43 boot; K $27 on a ROM: entry not on the board fetches it to keep (Return fetches it once); Esc $45
 * cancels; D $22 sets the default; anything else, Help $5F included, only stops the countdown.
 * Mouse (menu_geometry.h): a click on a row highlights it, a second click on the same row within MENU_DOUBLE_MS
 * boots it; the Boot, Set default and Cancel buttons do what they say; a scroll arrow (shown while rows are off screen
 * that way: menu_more_above/below) scrolls the list a row, the highlight pushed along if it would leave the screen.
 *
 * Countdown: the config's (0 = off, else 3..60 s; no config = 10 s) boots the highlighted image when it runs out.
 * Any key or click stops it for good. Boot and the countdown are boot-once. Set default (D, the button) moves the
 * default (default_idx, the ★) to the highlighted row and the menu stays open (MA_REDRAW): the caller saves the new
 * default when the menu ends, whatever it ends with, so a default can be set and another image booted once.
 *
 * Fetch (a folder entry not on the board): Boot on it doesn't end the menu: it starts a fetch (fetch = its cache index,
 * MA_REDRAW: the status line says "Fetching <name> over Wi-Fi..."), which the caller carries out (menu_run.c and
 * link.c: the main board uploads it as a once image) and reports with menu_fetch_progress and menu_fetch_failed; once
 * the image is in the store the caller ends the menu itself, booting it. While a fetch runs, Boot (any row) is
 * ignored, and Esc or the Cancel button cancel the fetch (back to choosing, the menu stays) instead of anything else.
 * With no board row the countdown never runs. "Fetch failed" stays on the status line until the next key or click.
 *
 * THE ICON LAYOUT (the config's look, MENU_LAYOUT_ICONS; menu_geometry.h): the top level's rows are a row of icons,
 * MENU_ICONS_VISIBLE on screen (top = the first shown), the folder row the last icon. Keys as the list's: Left/Right
 * (and Up/Down) step and stop at the ends, 1-9 pick, Return boots, Esc cancels, D sets the default, K and the folder as
 * the list. A click on an icon highlights it, a second one on it within MENU_DOUBLE_MS boots it; the buttons (in a
 * row under the icons) and the scroll arrows (left and right of the row, while icons are off screen that way: a click
 * scrolls a cell, the highlight pushed along) do what they say. Entering the folder shows it in the list layout (a
 * library of dozens pages better as a list); Back (Esc, Cancel) returns to the icons, the folder icon highlighted.
 */
#define MENU_DOUBLE_MS 400

// MA_MENU: the quick-switch banner's Help / right button (menu_banner_*): the boot menu instead.
typedef enum { MA_NONE, MA_REDRAW, MA_BOOT, MA_SET_DEFAULT, MA_CANCEL, MA_MENU } menu_action_t;

// A ROM: library entry, as the main board pages them in (link.c LIB_PAGE) and the cache keeps them (menu_run.c).
#define MENU_LIB_NAME_MAX 32
typedef struct { uint32_t crc, size; char name[MENU_LIB_NAME_MAX + 1]; } menu_lib_entry_t;

// The folder's tail row (after the entries loaded), if any.
enum { MENU_TAIL_NONE, MENU_TAIL_LOADING, MENU_TAIL_FAILED, MENU_TAIL_END };

typedef struct {
    const rom_entry_t *e;      // the entries, in menu order
    const menu_config_t *c;    // the config, or NULL (defaults)
    const menu_lib_entry_t *lib;   // the folder's cache (menu_folder), NULL without the folder
    uint32_t tick_ms, click_ms;
    uint16_t remaining_ms;     // countdown left while `counting`
    int8_t default_idx, running_idx;   // entry indices, -1 for none (default_idx moves with Set default)
    uint16_t nrows, hl, top;   // rows shown (at this level), the highlighted row, the first row on screen
    int16_t click_row;         // row of the last click, -1 for none
    uint8_t ne;                // entries in e
    uint8_t ntop;              // rows at the top level (row[]), the folder row included
    bool counting, ticking;    // the countdown runs; menu_tick has a baseline
    bool in_folder;            // the folder is shown (else the top level)
    bool lib_more;             // more library entries than lib_n exist (or how many isn't known yet)
    bool lib_failed;           // a page request made no progress: the tail says so
    uint16_t lib_n, lib_cap;   // entries loaded (menu_lib_update); the cache's room
    uint16_t lib_total;        // the library's size as the server said (menu_lib_total), 0 = not known yet
    int16_t fetch;             // the cache entry being fetched, -1 for none
    int8_t fetch_pct;          // its progress, 0-100, or -1 before the first bytes
    bool fetch_keep;           // K started it: the image stays on the board (else a once image, gone at the next reset)
    bool fetch_failed;         // the last fetch failed: the status line says so until the next key or click
    uint8_t layout;            // the config's look's layout (MENU_LAYOUT_*): the top level's; the folder is always a list
    uint8_t row[ROM_STORE_MAX + 1];   // top-level row -> entry index, or MENU_ROW_FOLDER
} menu_t;
#define MENU_ROW_FOLDER 0xffu

/*
 * e[0..n) in menu order, c the config (NULL = defaults, and then no name or note overrides), default_idx and
 * running_idx entry indices (or -1), start_idx the entry to highlight first (the banner's image, or the running
 * one for a RESTART): if it isn't a row, the default's row, else the first. The countdown starts at the first
 * menu_tick. No folder: menu_folder adds it.
 */
void menu_init(menu_t *m, const rom_entry_t *e, int n, const menu_config_t *c, int default_idx, int running_idx,
               int start_idx);
// Adds the folder row ROM: after the board's (once, after menu_init): lib[0..cap) the cache it will list.
void menu_folder(menu_t *m, const menu_lib_entry_t *lib, int cap);
menu_action_t menu_key(menu_t *m, uint8_t raw);
menu_action_t menu_click(menu_t *m, uint16_t x, uint16_t y, uint32_t now_ms);
menu_action_t menu_tick(menu_t *m, uint32_t now_ms);

// The entry index MA_BOOT acts on (the highlighted row's: a board row, or a folder entry on the board), -1 if there
// is none. (MA_SET_DEFAULT: no longer an ending; Set default moves default_idx.)
int menu_chosen(const menu_t *m);
// The cache entry a row shows (in the folder), else -1.
int menu_row_lib(const menu_t *m, int row);
// The board entry (servable) that is cache entry k (crc and size), else -1.
int menu_lib_on_board(const menu_t *m, int k);
// The folder's tail row now (MENU_TAIL_*).
int menu_lib_tail(const menu_t *m);
// The cache now holds n entries; more: more exist (or the total isn't known yet). Called between events only.
void menu_lib_update(menu_t *m, int n, bool more);
// The library's size (the first page says it): sizes the slider before every page is in.
void menu_lib_total(menu_t *m, int total);
// The page request made no progress: the tail becomes "Couldn't load ROM:" (Boot on it, or entering again, retries).
void menu_lib_failed(menu_t *m);
// The highlighted row is a ROM: entry not on the board, nothing fetching: Return boots it once, K keeps it.
bool menu_row_fetchable(const menu_t *m);
// The fetch's progress (0-100) / its failure (the fetch ends: back to choosing, "Fetch failed"). No-ops with no fetch.
void menu_fetch_progress(menu_t *m, int pct);
void menu_fetch_failed(menu_t *m);

// The icon layout is on screen (the look says icons, and the folder isn't shown).
bool menu_icons(const menu_t *m);
// Rows on screen at once: MENU_ROWS_VISIBLE in the list, MENU_ICONS_VISIBLE icons.
int menu_visible(const menu_t *m);
// For the renderer. row is 0..nrows-1 (the list at this level), the visible ones being top..top+menu_visible-1.
const char *menu_row_name(const menu_t *m, int row);   // the config's name, else what the banner shows
// The same for an entry index, a row or not (the running image may be one the menu hides).
const char *menu_entry_name(const menu_t *m, int idx);
const char *menu_row_note(const menu_t *m, int row);   // the config's note, else "" ("folder", "on board", ...)
bool menu_row_is_default(const menu_t *m, int row);
bool menu_row_is_running(const menu_t *m, int row);
// What a row is, for the renderer's markers and its dirty check.
enum { MENU_RK_BOARD, MENU_RK_FOLDER, MENU_RK_BACK, MENU_RK_LIB, MENU_RK_TAIL };
int menu_row_kind(const menu_t *m, int row);
// Which row it is: two renders of rows with the same id (and highlight and markers) are the same pixels.
uint32_t menu_row_id(const menu_t *m, int row);
// Rows off screen above the first one shown / below the last one: the renderer's scroll arrows.
bool menu_more_above(const menu_t *m);
bool menu_more_below(const menu_t *m);
// The slider beside the rows (shown, with both arrows, while the list is longer than the screen): the rows the list
// has or will have (in the folder, from the library's size before every page is in), and the knob's place in the
// track between the arrows (MENU_SLIDER_Y, MENU_SLIDER_H).
int menu_extent(const menu_t *m);
bool menu_scrollable(const menu_t *m);
void menu_slider(const menu_t *m, int *knob_y, int *knob_h);
// Seconds the countdown has left, rounded up, or 0 if it isn't running.
int menu_countdown_secs(const menu_t *m);

/*
 * The quick-switch banner (menu_layout.h, banner mode), pure: which image it shows ("ROM n of m", the name, the
 * version, "(now)" on the running one), the keys and the countdown. Which entries it lists and which may be chosen are
 * romswitch.c's rules (rom_listed.h, and an image must pass its CRC check), worked out by the caller and given as bit
 * masks (bit i: entry i), so the model reads no flash and no config record.
 *   Right / Down ($4E / $4D) and Left / Up ($4F / $4C): the next / previous chosable image, wrapping round (to the
 *   running one too); 1-9 and 0 (= 10), the keypad's too: the n-th listed image, if it may be chosen; Return / Enter:
 *   boot the one shown (MA_BOOT); Esc: keep the running one (next = current, MA_BOOT); Help ($5F): the boot menu
 *   (MA_MENU), as is the right mouse button (menu_banner_right). Any other key does nothing; every key-down restarts
 *   the countdown, a key-up (bit 7) is ignored.
 *   The countdown: MENU_BANNER_MS after the first menu_banner_tick, or after the last key, it boots the one shown.
 * Names: the config's name for the entry if it has one (as the menu shows it), else the Kickstart name.
 */
#define MENU_BANNER_MS 8000

typedef struct {
    const rom_entry_t *e;
    const menu_config_t *c;     // names (NULL: none)
    uint32_t listed, usable;    // bit i: entry i is listed ("ROM n of m", 1-9) / may be chosen
    uint32_t tick_ms;
    uint16_t remaining_ms;
    uint8_t ne;
    int8_t current, next;       // the running image (Esc), the one shown (what Return and the countdown boot)
    bool ticking;
} menu_banner_t;

void menu_banner_init(menu_banner_t *b, const rom_entry_t *e, int n, const menu_config_t *c, uint32_t listed,
                      uint32_t usable, int current, int next);
menu_action_t menu_banner_key(menu_banner_t *b, uint8_t raw);
menu_action_t menu_banner_right(menu_banner_t *b);
menu_action_t menu_banner_tick(menu_banner_t *b, uint32_t now_ms);
// "ROM n of m": the 1-based position of the one shown among the listed (at least 1), and how many are listed.
int menu_banner_position(const menu_banner_t *b);
int menu_banner_count(const menu_banner_t *b);
// The name of entry idx as the banner and the menu show it (the config's, else the Kickstart name).
const char *menu_banner_name(const menu_banner_t *b, int idx);
