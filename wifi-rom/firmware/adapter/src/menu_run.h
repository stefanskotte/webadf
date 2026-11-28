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
    // The fetch of a library row (menu_model.h), carried out by the main board over the link (link.c): the want is
    // the model's fetch item while the menu shows; link.c reports bytes, a failure and the image's arrival here, and
    // the menu's event path (the 68000's next event, a tick at the latest) turns them into the model's progress,
    // "Fetch failed" or the end (MA_BOOT of the new image), so the screen only ever changes through the dirty lines.
    uint32_t f_crc, f_size;         // the image wanted (the item's), 0 when none
    uint32_t f_bytes;               // received so far
    uint32_t f_ms;                  // menu clock at the fetch's start or its last bytes (MENU_FETCH_IDLE_MS)
    uint32_t fetches;               // fetches started
    int8_t f_idx;                   // the new image's entry index (in e[], refreshed) once it is in the store, else -1
    bool f_failed;                  // link.c: a WRITE of it failed
} menu_run_t;

#define MENU_FETCH_IDLE_MS 60000u   // a fetch with no progress (no bytes) for this long fails

// MR_LEFT: a reset before the confirm; the program, started again, leaves (STATUS LEAVE), RAM untouched.
enum { MR_RECEIVING, MR_SHOWN, MR_BAD, MR_DONE, MR_LEFT };

// The state, at the start of the table's scratch area (aligned for the struct).
menu_run_t *menu_run_state(void);

// Puts the program into the table: words 0-3 and the block (code, cleared parameters, FINAL, MAGIC, CRC table).
// around_final: the banner's 68000 sits in its FINAL loop polling MAGIC: leave those words alone (the caller then
// releases MAGIC; menu_run_start puts the menu's own in).
void menu_run_install(bool around_final);

/*
 * The program has started (its first fetches seen): sets the state up, and puts the program's FINAL loop and MAGIC in
 * (for a menu that came in around the banner's). e[0..n) the entries in menu order (copied),
 * default_idx/running_idx/start_idx entry indices (-1: none; start: the one to highlight first), font NULL for the
 * built-in one. The config is loaded from flash here. Cheap: the screen is drawn at the confirm.
 */
void menu_run_start(menu_run_t *r, const rom_entry_t *e, int n, int default_idx, int running_idx, int start_idx,
                    const topaz_t *font);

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
int menu_run_new_default(const menu_run_t *r);

/*
 * The fetch, for link.c (only while romswitch's phase is ROMSWITCH_MENU: the state is the table's then).
 * want: true and the image {crc, size} while the menu shows and a fetch of it runs (not yet arrived or failed): HELLO
 *   reports it, and the link takes WRITE_BEGIN/DATA/END (once) of exactly that image meanwhile.
 * bytes: bytes of it received so far (progress; also resets the no-progress timeout).
 * failed: a WRITE of it failed (no space, a CRC mismatch, a flash write): "Fetch failed", back to choosing.
 * fetched: it is in the store: e[0..n) the store's entries now (menu order; they replace the menu's copy, whose
 *   indices are carried over), idx the new image's. The menu ends at its next event, booting it once.
 */
bool menu_run_want(const menu_run_t *r, uint32_t *crc, uint32_t *size);
void menu_run_fetch_bytes(menu_run_t *r, uint32_t bytes);
void menu_run_fetch_failed(menu_run_t *r);
void menu_run_fetched(menu_run_t *r, const rom_entry_t *e, int n, int idx);

// printf's how it went.
void menu_run_log(const menu_run_t *r);
