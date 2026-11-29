#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "menu_config.h"
#include "menu_model.h"
#include "rom_store.h"
#include "topaz.h"

/*
 * The adapter's side of the boot menu program (menu_layout.h, banner/menu.S): the chip RAM backup, the input
 * events, the redraws and the outcome. Pure table logic, no bus: romswitch.c feeds it the ROM reads and the time,
 * the host test (sim/test/test_menu_run.c) plays the 68000. (It reads the clock only to time its renders.)
 *
 * Its state, menu_run_t, lives in the table's scratch area (menu_run_state()), not in the adapter's RAM (full) or
 * the USB RAM. It is set up when the program starts running (menu_run_start), since until then the trap's field
 * covers that area. The model works on a copy of the entries, so neither it nor the renderer reads the USB RAM.
 */
typedef struct {
    menu_t m, prev;                 // the model, and its state before the event being handled (for the dirty lines)
    menu_config_t cfg;
    rom_entry_t e[ROM_STORE_MAX];   // a copy of romswitch's entries (in menu order)
    topaz_t font;
    int n, default_idx, running_idx, start_idx;
    bool has_font, has_cfg;
    uint32_t bytes;                 // bytes accepted = the ACK
    uint32_t crc, cpu_crc;          // CRC-32 of the region as received (running, then final), and the 68000's
    uint32_t dups;                  // channel reads of the byte already taken (the 68000 still polling)
    uint32_t t_start, t_confirm, t_done, t_last;   // us: first byte, confirm, DONE, last byte (no-progress timeout)
    uint32_t last_us, ms;           // the menu's own millisecond clock, from the us times (wraps cleanly)
    uint32_t keys, clicks, ticks, redraws;
    uint32_t stored;                // region bytes stored into MENU_BUF (MP_CNT at the confirm)
    uint32_t render_us_max;         // the longest render (the confirm's full one, or a redraw), us: inside an ACK
    uint32_t busy_us_max;           // the longest the adapter's loop was away from the bus at once (LED, link), us
    uint16_t hold;                  // the region's word being put together (high byte first)
    uint16_t seq;                   // MP_SEQ
    uint8_t status;                 // MR_*
    uint8_t ev, ev_got, ev_arg[3];  // the event being received: opcode, arguments so far
    uint8_t action;                 // menu_action_t that ended it (MA_BOOT, MA_SET_DEFAULT, MA_CANCEL), or MA_NONE
    int8_t chosen;                  // the entry it acts on (MA_BOOT / MA_SET_DEFAULT)
    char result;                    // the 68000's restore result: 'P', 'F', or 0 (not reported)
    uint8_t runs;                   // program starts seen (more than 1: a reset while it ran)
    bool lost;                      // it ended because the 68000 took the way out itself (a timeout, a chip reset)
    bool stalled;                   // no byte for the no-progress timeout after the confirm: waiting for a restore
    // The fetch of a folder entry not on the board (menu_model.h), carried out by the main board over the link
    // (link.c): the want is the model's fetch entry while the menu shows; link.c reports bytes, a failure and the
    // image's arrival here, and the menu's event path (the 68000's next event, a tick at the latest) turns them into
    // the model's progress, "Fetch failed" or the end (MA_BOOT of the new image), so the screen only ever changes
    // through the dirty lines.
    uint32_t f_crc, f_size;         // the image wanted (the entry's), 0 when none
    uint32_t f_bytes;               // received so far
    uint32_t f_ms;                  // menu clock at the fetch's start or its last bytes (MENU_FETCH_IDLE_MS)
    uint32_t fetches;               // fetches started
    int8_t f_idx;                   // the new image's entry index (in e[], refreshed) once it is in the store, else -1
    bool f_failed;                  // link.c: a WRITE of it failed
    // The ROM: folder's cache (menu_run_lib: MENU_LIB_CAP entries right after this struct, in the scratch area), paged
    // in by the main board (link.c LIB_PAGE) one request at a time; the model takes in what arrived at the next event.
    uint32_t l_next;                // the library offset the next page starts at (entries skipped count too)
    uint32_t l_total;               // the library's size, as the last page said (l_known)
    uint16_t l_n;                   // entries in the cache
    bool l_known;                   // a page has come (l_total is known)
    bool lp_on;                     // a page request is out: offset lp_off (= l_next), MENU_LIB_PAGE entries at most
    uint32_t lp_off, lp_ms;         // ... and the menu clock at its start (MENU_FETCH_IDLE_MS: "Couldn't load ROM:")
    uint32_t pages, l_skipped;      // pages taken; entries skipped (a size this adapter can't serve)
    // Banner mode (menu_layout.h; menu_run_start_banner): the quick-switch banner instead of the menu. len is the
    // region's length (MP_LEN: MENU_LEN, or BANNER_HR_LEN), mode MP_MODE. again, cancel: romswitch's, read at the
    // banner's MAGIC (a reset while it ran: show it again, stepped on; held in reset too long: keep the running image).
    menu_banner_t b;
    uint16_t len;
    uint8_t mode;                   // MENU_MODE_*
    bool again, cancel;
    uint8_t retries;                // restores asked for again after one that didn't check (menu_run_restore_again)
    bool magic_out;                 // romswitch: MAGIC released for such a retry, the marker to go back in
} menu_run_t;

#define MENU_RESTORE_TRIES 3        // a banner restore that doesn't check is asked for again at most this often

#define MENU_FETCH_IDLE_MS 60000u   // a fetch with no progress (no bytes), or a page request unanswered, fails
#define MENU_LIB_PAGE 20u           // entries a page request asks for (a LIB_PAGE frame of 20 x 41 bytes fits)
#define MENU_LIB_NEAR 5             // a page is asked for when the highlight is this close to the last loaded entry
/*
 * The folder's cache: this many entries (44 bytes each) after menu_run_t in the table's scratch (128 KB). The room is
 * checked in menu_run.c (a static assert); beyond it paging stops (the "..." row).
 */
#define MENU_LIB_CAP 2800

// MR_LEFT: a reset before the confirm; the program, started again, leaves (STATUS LEAVE), RAM untouched.
enum { MR_RECEIVING, MR_SHOWN, MR_BAD, MR_DONE, MR_LEFT };

// The state, at the start of the table's scratch area (aligned for the struct).
menu_run_t *menu_run_state(void);

// Puts the program into the table: words 0-3 and the block (code, cleared parameters, FINAL, MAGIC, CRC table), and
// the parameters for mode (MENU_MODE_*: MP_LEN, MP_MODE). around_final: a 68000 sits in its FINAL loop polling MAGIC:
// leave those words alone (the caller then releases MAGIC; menu_run_start puts the program's own in).
void menu_run_install(bool around_final, int mode);

// The banner's 68000 sits in its FINAL loop after a reset while it ran (again): the parameters as for a fresh start
// (the caller then releases MAGIC: RESET, JMP $F80002, the program from its entry backs up again). The state is set up
// again when it starts (menu_run_start_banner).
void menu_run_rearm(void);

/*
 * The program has started (its first fetches seen): sets the state up, and puts the program's FINAL loop and MAGIC in
 * (for a menu that came in around the banner's). e[0..n) the entries in menu order (copied),
 * default_idx/running_idx/start_idx entry indices (-1: none; start: the one to highlight first), font NULL for the
 * built-in one. The config is loaded from flash here. Cheap: the screen is drawn at the confirm.
 */
void menu_run_start(menu_run_t *r, const rom_entry_t *e, int n, int default_idx, int running_idx, int start_idx,
                    const topaz_t *font);

/*
 * Banner mode: as menu_run_start, for the quick-switch banner (menu_model.h: menu_banner_*): entries e[0..n), listed and
 * usable their masks (romswitch.c's rules), current the running image, next the one to show. The strip is drawn at the
 * confirm.
 */
void menu_run_start_banner(menu_run_t *r, const rom_entry_t *e, int n, int current, int next, uint32_t listed,
                           uint32_t usable);

/*
 * How the banner ended, once its 68000 is in FINAL: MA_BOOT (boot *idx, the default from now on: the banner's choice,
 * Esc's too: the running image), MA_MENU (the boot menu, *idx highlighted), or MA_CANCEL (back to the running image:
 * no choice made, the backup never checked, the channel lost). (r->again is the caller's own: checked first.)
 */
menu_action_t menu_run_banner_outcome(const menu_run_t *r, int *idx);

/*
 * The banner's 68000 is in FINAL after a reset while it ran, but its restore reported FAIL (or nothing): the region
 * isn't known good, so it must not be backed up again over MENU_BUF (the only good copy). Asks for the restore again
 * from the same copy (STATUS RESTORE, as after a reset; the caller releases MAGIC: RESET + JMP, the program restores).
 * False once MENU_RESTORE_TRIES have been asked for: give up (the caller goes back to the running image).
 */
bool menu_run_restore_again(menu_run_t *r);

// One ROM read at word index idx, at time us. Only channel reads do anything.
void menu_run_read(menu_run_t *r, uint32_t idx, uint32_t us);

// A reset while it ran (the machine is quiet): confirmed -> the program, started again, only restores (and the
// outcome becomes a cancel unless an action had already been chosen); not confirmed -> it leaves, RAM untouched
// (a cancel). menu_layout.h.
void menu_run_reset(menu_run_t *r);

/*
 * No byte for the no-progress timeout (romswitch.c). Not confirmed (RAM never written): false, hand over now as at
 * MAGIC. Confirmed (RAM may hold the menu): true, and nothing may be handed over, as that would load the image over
 * the backup (a 68000 still alive would restore ROM bytes into chip RAM). The table stays the menu's, the backup
 * intact, and STATUS becomes RESTORE (target CANCEL, unless an action was chosen), as after a reset: whatever the
 * program does next (its own timeout: 'R' from MP_ACK; started again by a reset) it restores first, then FINAL, where
 * the hand-over comes at its MAGIC read as ever. Sets `stalled`.
 */
bool menu_run_stalled(menu_run_t *r);

// The adapter's loop was away from the bus for us (romswitch.c, on the adapter): keeps the longest, for the log.
void menu_run_busy(menu_run_t *r, uint32_t us);

/*
 * What the hand-over does, once the 68000 is in FINAL: MA_BOOT (boot *chosen once) or MA_CANCEL (back to the running image: also the answer when no action was chosen,
 * the backup never checked, or the channel was lost).
 */
menu_action_t menu_run_outcome(const menu_run_t *r, int *chosen);

// The default the menu set (Set default), an entry index, or -1 if it set none (or never showed): romswitch saves it at
// the hand-over, whatever the outcome.
// The entry fetched with K (keep it on the board), as the menu ends booting it; else -1. The caller keeps it
// (rom_store_keep) at the hand-over, as it saves a new default.
int menu_run_keep(const menu_run_t *r);
int menu_run_new_default(const menu_run_t *r);

/*
 * The link's side (link.c; only while romswitch's phase is ROMSWITCH_MENU: the state is the table's then).
 * want: what HELLO reports the menu wants now, MENU_WANT_*: FETCH (a and b: the image's crc and size) while the menu
 *   shows and a fetch of it runs (not yet arrived or failed): the link takes WRITE_BEGIN/DATA/END (once) of exactly
 *   that image meanwhile; else PAGE (a: the library offset, b: how many entries at most) while a page request is
 *   out; else NONE (a = b = 0).
 * fetch_bytes: bytes of it received so far (progress; also resets the no-progress timeout).
 * fetch_failed: a WRITE of it failed (no space, a CRC mismatch, a flash write): "Fetch failed", back to choosing.
 * fetched: it is in the store: e[0..n) the store's entries now (menu order; they replace the menu's copy, whose
 *   indices are carried over), idx the new image's. The menu ends at its next event, booting it once.
 * lib_waits: a page request for offset `off` is out (LIB_PAGE is taken only then, with at most lib_limit entries).
 * lib_put: one entry of that page, in order (name[0..len), len <= MENU_LIB_NAME_MAX, checked by the caller); one
 *   whose size this adapter can't serve is skipped. lib_end: the page is in (n entries, the library has total).
 */
enum { MENU_WANT_NONE, MENU_WANT_FETCH, MENU_WANT_PAGE };
int menu_run_want(const menu_run_t *r, uint32_t *a, uint32_t *b);
void menu_run_fetch_bytes(menu_run_t *r, uint32_t bytes);
void menu_run_fetch_failed(menu_run_t *r);
void menu_run_fetched(menu_run_t *r, const rom_entry_t *e, int n, int idx);
bool menu_run_lib_waits(const menu_run_t *r, uint32_t off);
// The most entries a page may bring (the want's limit: MENU_LIB_PAGE, or the cache's room if less).
uint32_t menu_run_lib_limit(const menu_run_t *r);
void menu_run_lib_put(menu_run_t *r, uint32_t crc, uint32_t size, const char *name, int len);
void menu_run_lib_end(menu_run_t *r, uint32_t total, uint32_t n);
// The cache (MENU_LIB_CAP entries), right after the state.
menu_lib_entry_t *menu_run_lib(const menu_run_t *r);

// printf's how it went.
void menu_run_log(const menu_run_t *r);
