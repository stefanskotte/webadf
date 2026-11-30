#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "rom_store.h"

/*
 * ROM switching. Rule: the table the Amiga reads never changes while it runs. A new image is only
 * put in place while the machine is held in reset (no ROM reads at all).
 *
 *   - Two Ctrl+Amiga+Amiga within ROMSWITCH_DOUBLE_MS: serve the banner (menu_layout.h, banner mode: the boot menu's
 *     program, drawing a hires strip in 6 KB of chip RAM it backs up first and puts back, checked, on every way out)
 *     for one boot, showing the next image. (Holding the keys doesn't switch ROMs: a crashed machine is just as quiet;
 *     it can open the boot menu, the start-up check's long reset, below.)
 *     On the banner: left/right (up/down) step, 1-9 pick, Return/Enter boot it now, Esc keeps the current. Each further reset while it shows
 *     steps to the next image (round to the current one, which cancels). Images the boot menu's config hides
 *     (menu_config.h) are skipped by the stepping and 1-9 and not counted in "ROM n of m", except the default and the running one. Left alone for 8 s, the
 *     banner hands over to the image shown, which becomes the default. Works from a real keyboard and from a PiKVM, which can only tap the keys.
 *     Help or the right mouse button on the banner opens the boot menu instead (romswitch_menu), the image shown highlighted.
 *   - At every ordinary reset (ROMSWITCH_RESET_MS of quiet) the store is read again, so an image
 *     written or selected meanwhile (over SWD now, from the main board later) is put in place then,
 *     never under a running machine. romswitch_request does the same for a choice made here.
 *   - The start-up check (banner_layout.h, banner/peek.S): at every power-on and ordinary reset, unless the boot menu's
 *     config turns it off (its trigger and no ROM keys, menu_config.h), the adapter watches for the reset's vector fetch
 *     and sends the CPU through a short check of the mouse buttons and/or keys first: a trigger held (the right or left
 *     button, Help, Del; or the reset itself held 2 s, timed by the adapter: MENU_TRIGGER_LONG), the boot menu opens
 *     with the default highlighted; a ROM's start-up key (F1-F10), that image
 *     boots once (the default stays; the menu wins if both are held); nothing, the image boots as it would have, about
 *     a millisecond later (with a key watched: once the keyboard's power-up stream and its grace have ended). Never in
 *     place of the banner (a second reset of a pair), and the table is only touched once the vector fetch is seen; any
 *     failure boots the image.
 */
#define ROMSWITCH_RESET_MS  300    // a keyboard reset is 500 ms with no ROM reads
#define ROMSWITCH_ARM_MS    100    // the banner goes in this far into the second reset of a pair
#define ROMSWITCH_DOUBLE_MS 3000   // second reset must start within this of the first one ending
#define ROMSWITCH_CANCEL_MS 10000
#define ROMSWITCH_PROBE_MS  500    // after a reset: a real boot reads ROM hundreds of thousands of times
#define ROMSWITCH_DEAD_READS 2000  // fewer than this after a reset = the CPU died at the vectors

// Worked out in the background while the Amiga runs, so a banner can go in within the ~400 ms of a reset.
typedef struct {
    uint32_t offset, crc32;  // which image (0 = unused slot)
    bool crc_ok;
} rom_info_t;

typedef struct {
    rom_entry_t entries[ROM_STORE_MAX];
    rom_info_t info[ROM_STORE_MAX];
    int count;
    int current;   // being served (-1 if it has gone from the store since)
    int pending;   // to put in place at the next reset, or -1
    uint32_t serving_offset, serving_crc;  // what the table holds, independent of the list
    uint32_t switches, cancels, aborts, steps, role_flips, keys;
    uint32_t shown_ms;   // last banner: from the reset ending to its hand-over
    // switch state machine (romswitch.c)
    uint8_t phase;
    uint8_t peek;   // the start-up check: PEEK_* (in the padding after phase: the struct must not grow)
    uint16_t menu_ref;   // the boot menu's config, as menu_config_ref took it (the padding too): see romswitch_menu_changed
    int next;
    bool started, reset_seen, probing, gave_up, banner_in_reset;
    bool peek_off;  // a check that never answered: not served again until the adapter restarts (in padding too)
    uint16_t net_kb;   // romswitch_netspike's size, KB each way, from the RESTART to the catch (in the padding too)
    uint32_t last_reads, quiet_since, reset_end, probe_at, probe_reads, recheck_at, phase_since;
    // trap (romswitch_trap): catching a running CPU in the ROM
    bool trap_banner, restarting;
    // The program the trap leads to, or the banner's (PROG_*, romswitch.c): the boot menu (PROG_MENU: the trap, or the
    // banner asked for it: Help, the right button), the banner (installed, or running); and whether a reset is
    // holding the menu. (One byte, not a bool each: the USB RAM is nearly full.) The program's own state lives in the
    // table while it runs (menu_run.h).
    uint8_t trap_prog;
    bool prog_in_reset;
    union {   // the trap's state, or the start-up check's: never both at once
        struct { uint32_t trap_x, trap_n, trap_at, trap_lo, trap_hi, trap_reads; };
        // peek_pc: word index of the image's reset PC; peek_idx: the bus's last word when the watch began (on the
        // adapter, sampling: the first read after the quiet is the first index that differs), then while PARKED the
        // last read seen (with peek_said counting the turns of the loop seen: see romswitch.c); peek_t0: fine us at the
        // vector fetch; peek_trigger: MENU_TRIGGER_* (bits 0-7; from the vector fetch, the long reset's result in 8-15) and the ROM keys with a ROM on the board, other than
        // the running one (bits 16-25: F1-F10, PK_KEYS); peek_said: PEEK_SAY_* codes already logged (bit n); peek_reads: rom_bus_reads() at the
        // vector fetch (the log: how many reads the check took)
        struct { uint32_t peek_pc, peek_idx, peek_t0, peek_trigger, peek_said, peek_reads; };
    };
    uint32_t traps, catches;
} romswitch_t;

// romswitch_t.peek
enum {
    PEEK_NONE = 0,     // not served (or done)
    PEEK_WATCH = 1,    // the machine is quiet: the next read decides (the vector fetch: the check runs); table untouched
    PEEK_PARKED = 2,   // the vector fetch seen: bra.s * at the reset PC; the CPU looping there is being confirmed
    PEEK_RUNNING = 3,  // the check runs
    PEEK_MENU = 4,     // it asked for the boot menu: the menu goes in at its MAGIC read
    PEEK_RELEASING = 5,  // (phase RELEASING) the check's hand-over to the image, not the banner's
    PEEK_ROMKEY = 6,   // it told a ROM key whose ROM is on the board (next): that one goes in at its MAGIC read, once
};

// Scans the store and picks the selected image (not loaded yet). Returns false if there is nothing to serve.
bool romswitch_init(romswitch_t *s);

// Loads entry i into the table now. Only while the Amiga isn't reading (power-on, or held in reset).
bool romswitch_load(romswitch_t *s, int i);

// The Amiga is powering on (after romswitch_load, before the bus serves): the start-up check watches for its first
// vector fetch, if the config asks for one. (Later resets arm it themselves.)
void romswitch_power_on(romswitch_t *s);

// Call often (every ms or so) once the bus is serving. May block for a few seconds while the banner
// runs (the bus keeps serving: it doesn't need the CPU).
void romswitch_poll(romswitch_t *s);

// One sample of the socket's pins (GPIO 0-31: D0-D15, /OE at ROMSWITCH_NOE_BIT, A0-A14) while the start-up check
// watches a quiet bus: times the long reset (romswitch.c). The adapter's follow loop calls it between reads.
#define ROMSWITCH_NOE_BIT 16
void romswitch_bus_sample(romswitch_t *s, uint32_t pins);

// One ROM read seen at word index idx (A0-A17). The emulator calls this for every read; the adapter
// calls it from romswitch_poll's tight loop while the banner runs.
void romswitch_read(romswitch_t *s, uint32_t idx);

// Restarts the Amiga into entry i (banner false), or into the banner (true), with no reset from outside:
// the table becomes a field of `bra.s *`, so the CPU parks in a loop at its next ROM fetch (an interrupt
// handler or library call brings it there within a frame), and each loop it is found in is patched into
// a jump to a few words of code that take it, in supervisor mode, to RESET + JMP $F80002, the way
// ColdReboot() does. A 68000's RESET line only resets the chips, so this is how the main board restarts
// it (issue #14). RAM is left as it was, apart from an exception frame or two on the supervisor stack.
// Returns false if it can't (32-bit pair, no such image, already switching).
bool romswitch_trap(romswitch_t *s, int i, bool banner);

/*
 * The boot menu (menu_layout.h, banner/menu.S): the menu program backs up chip RAM into the adapter, shows the menu
 * with entry start_idx highlighted (not a servable entry: the running one), and hands over to what the Amiga chose:
 * Boot and the countdown boot that image once (the default stays), Cancel goes back to the running image. Set default
 * moves the ★ and the menu stays; the new default is saved at the hand-over, whatever the menu ends with (so a default
 * can be set and another image booted once). RAM is put back on every way out; a reset while it runs is a Cancel.
 *   from_banner false: as romswitch_trap, into the menu program (link RESTART 0xff; start_idx: the running image).
 *     The whole table is the trap's field until the CPU is caught (the block too): the menu program goes into the block
 *     only at the catch, and only fetches there after it count as the menu starting, so the running OS can never run
 *     menu code. A menu that then makes no progress for 15 s after its backup was confirmed is not handed over (RAM
 *     may hold it): it waits, STATUS RESTORE, for the program to restore (menu_run_stalled).
 *   from_banner true: the banner asked for it (Help, the right button) and sits in its last loop: the menu program
 *     goes in around that loop instead of an image (start_idx: the image the banner showed). romswitch_read calls
 *     this at the banner's MAGIC read.
 * False if it can't (32-bit pair, already switching / no banner in its last loop, nothing running).
 */
bool romswitch_menu(romswitch_t *s, bool from_banner, int start_idx);

/*
 * romnet's transport spike (netspike.h, banner/netspike.S; link RESTART 0xfb): as romswitch_menu from the link, the
 * trap catches the running CPU and sends it through RESET + JMP into the spike's program, which sends kb KB to the
 * adapter as the addresses it reads and reads kb KB back out of the table, checking both, and hands back through FINAL
 * to the running image (it boots again; RAM untouched: the program writes none). While it runs, every read is logged
 * (rom_bus.h, the read log) and checked; the result goes to the log ("netspike  ..." lines). kb: 1..NS_KB_MAX.
 * False if it can't (32-bit pair, already switching, nothing running, kb out of range).
 */
bool romswitch_netspike(romswitch_t *s, uint32_t kb);

// Makes entry i the image for the next reset.
void romswitch_request(romswitch_t *s, int i);

// The boot menu's config may have changed (link.c, after a MENU_SET commit): looks the stored blob up again. The banner
// and the start-up check only ever read it through the handle taken here (also at every reset, a trap and init), never
// re-validating the record on their quick paths (menu_config_ref).
void romswitch_menu_changed(romswitch_t *s);

// True while the banner or the boot menu is in the table (armed, showing, handing over, a trap): for the LED, and the
// link answers BUSY to anything that would change the store or the table meanwhile.
bool romswitch_banner_up(const romswitch_t *s);

// What romswitch is doing (romswitch_t.phase; the link's HELLO reports it).
enum {
    ROMSWITCH_IDLE = 0,       // serving an image
    ROMSWITCH_ARMED = 1,      // the banner is in the table, the machine held in reset
    ROMSWITCH_SHOWING = 2,    // the banner shows
    ROMSWITCH_RELEASING = 3,  // handing over to the image chosen (a few ms)
    ROMSWITCH_TRAP = 4,       // restarting the running Amiga (catching the CPU), into an image, the banner or the menu
    ROMSWITCH_PEEK = 5,       // the start-up check runs (a few hundred us; with Help, until the keyboard's stream ends)
    ROMSWITCH_MENU = 6,       // the boot menu runs (backing up, showing, restoring)
    ROMSWITCH_NET = 7,        // romnet's transport spike runs (well under a second for 64 KB each way)
};

// entries[] is in menu order (rom_store_order), so stepping, the 1-9 keys and these follow it.
// Number of images this adapter can serve, and the 1-based position of entry i among them.
int romswitch_servable_count(const romswitch_t *s);
int romswitch_position(const romswitch_t *s, int i);
