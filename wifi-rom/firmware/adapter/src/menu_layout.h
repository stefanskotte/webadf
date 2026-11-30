#pragma once
/*
 * The boot menu's 68000 program (banner/menu.S) and its protocol with the adapter (menu_run.c). Shared by both
 * (the assembler includes it too: #defines only). Offsets are bytes into the 512 KB ROM window ($F80000 + offset).
 *
 * THE TABLE while the menu runs (it holds no image then; hand_over reloads the image from flash):
 *   0x00000-0x00007  words 0-3: SSP, JMP, the entry (a reset while it runs starts it again)
 *   0x40000-0x5FFFF  the adapter's scratch (menu_run_t: the model, the config, a copy of the entries, the font).
 *                    The adapter's own RAM is full, so its menu state lives here. The 68000 never reads it.
 *   0x60000-0x67CFF  MENU_SCREEN: the screen as the adapter renders it (menu_render.h), plane 0 then plane 1
 *   0x70000-0x77FFF  MENU_BUF: the adapter's copy of the region (the backup), served back for the restore
 *   0x78000-0x787FF  MENU_CHAN: the channel, 1024 words (only the address of a read counts)
 *   0x7E000-0x7EBFF  the program (BANNER_BLOCK: the entry, as the banner's)
 *   0x7EC00          MENU_PARAMS (= BANNER_PARAMS): the words below, written by the adapter
 *   0x7EE00, 0x7EF00 FINAL loop and MAGIC, in the banner's places, so romswitch's hand_over works unchanged
 *   0x7F000-0x7F3FF  MENU_CRCTAB: the CRC-32 table (assembled into the program)
 *   0x7F400-         MENU_PTRIMG: the pointer sprite's image, copied into chip RAM
 *
 * CHIP RAM: only the region, $40000-$47FFF (32 KB, 256 KB in: in the first 512 KB every Amiga has, clear of the
 * vectors and exec's low structures, and of what Kickstart and reset-proof RAM disks put at the top of chip RAM).
 * The 68000 writes it only once the adapter has confirmed a full backup, and puts it back on every way out:
 *   $40000  plane 0 (16,000 bytes)      $43E80  plane 1 (16,000 bytes)
 *   $47D00  copper list (< 128 bytes)   $47D80  pointer sprite (52 bytes)   $47DC0  empty sprite (4 bytes)
 *   $47DC4  the 68000's variables       $47E00-$47FFF  its stack (used only between the confirm and the restore)
 *
 * CHANNEL 68000 -> adapter: one byte per handshake. To send byte number n (0, 1, 2, ...; counted over the whole
 * session) with value b, the 68000 reads the ROM word at MENU_CHAN + 2 * (c << 9 | (n & 1) << 8 | b) and polls MP_ACK
 * until it reads (n + 1) & 0xffff, reading the channel word again on every turn. c is 1 for a control byte (R, P, F:
 * MENU_CHAN_CTRL), 0 for data (the region, its CRC, events), so a control byte can never be taken for an event's
 * argument, whatever its value. The adapter takes a channel read whose parity bit is n & 1 as byte n and sets MP_ACK
 * to n + 1; a read with the other parity is the previous byte seen again and is ignored. A missed or doubled sample
 * costs a turn, never a byte. Whatever a byte makes the adapter do (the confirm, a redraw, DONE) is in the table
 * before its ACK.
 *
 * STREAM:
 *   [0, MP_LEN)  the region, word by word, high byte first (32,768 bytes for the menu, BANNER_HR_LEN for the banner)
 *   4 bytes      the 68000's CRC-32 of the region (crc32.h's: IEEE, as zlib), big-endian. Before acking the last,
 *                the adapter checks it against its own and writes MP_CNT, MP_CRC and MP_STATUS (OK or BAD); with OK
 *                it has also drawn the whole screen (MP_SEQ 1, lines 0-199). The 68000 writes RAM only if STATUS is
 *                OK, CNT is MP_LEN and CRC equals its own; otherwise it goes straight to FINAL, RAM untouched.
 *   events       one opcode byte, then its arguments:
 *                  'K' code          a raw key code from the keyboard (a key-up has bit 7 set; the model ignores it)
 *                  'M' xh xl y       a mouse button pressed, at pointer x = (xh & 3) << 8 | xl (0-639), y (0-199);
 *                                    xh bit 7 = the left button, bit 6 = the right one (MENU_M_LEFT / MENU_M_RIGHT)
 *                  'T'               a tick, every MENU_TICK_FRAMES frames: the countdown (timed by the adapter's own
 *                                    clock) is looked at only then, and the tick is the heartbeat the 15 s
 *                                    no-progress timeout waits for
 *                With an event's last byte the adapter updates the model; if the screen changed it renders it into
 *                MENU_SCREEN, writes MP_FIRST/MP_LAST (the lines that differ) and bumps MP_SEQ; on an action it
 *                writes MP_TARGET and MP_STATUS = DONE. Then the ACK. The 68000 copies MP_FIRST..MP_LAST into its
 *                planes whenever MP_SEQ is not the one it copied last, before it sends anything else: so the adapter
 *                only ever draws while the 68000 waits for an ACK, never under a copy.
 *   'R'          (control) the 68000 turns the display off and restores the region from MENU_BUF: after DONE, or on
 *                its own when it lost the adapter (a timeout) or saw a chip reset. A control byte while the menu
 *                shows (an event perhaps half sent) ends it as a Cancel: STATUS DONE, the event dropped.
 *   'P' or 'F'   (control) the restored region's CRC-32 is its own from the backup (and the adapter's), or not
 *   then the FINAL loop: the adapter hands over at the MAGIC read (BOOT: the chosen image, booted once, or made the
 *   default first for Set default; CANCEL: the image that was running).
 *
 * TIMEOUTS. The 68000 polls an ACK MENU_POLLS times (over a second). Before the confirm a timeout means: FINAL, RAM
 * untouched. After it: restore and FINAL (the adapter then hands back to the running image); the 68000 first takes
 * its byte count from MP_ACK, so the 'R' goes as the byte the adapter waits for. The adapter, with no byte for 15 s
 * (the ticks stop), hands over as at MAGIC.
 *
 * A RESET while it runs (the adapter sees the bus quiet: a keyboard reset or a power glitch stops the 68000), and the
 * program, started again from words 0-3, finds in MP_STATUS what to do:
 *   - backup confirmed (the menu shows, or the restore was under way): RESTORE. MP_ACK holds the byte count and
 *     MP_TARGET CANCEL (or the action already chosen), so it skips the backup and restores from MENU_BUF against
 *     MP_CRC (it has lost its own), then FINAL: the running image (or the chosen one) boots.
 *   - not confirmed (backing up, or BAD): LEAVE. RAM was never written: straight to FINAL, back to the running image.
 * Every reset while it runs is a Cancel, however long or however many (a long Ctrl+Amiga+Amiga too).
 * A reset too short for the adapter to see (under ROMSWITCH_ARM_MS of quiet; a keyboard reset is at least 500 ms, so
 * only a glitch) leaves the old status. The program tells by MP_ACK: 0 only before its first byte (installed, or after
 * LEAVE / a fresh start). Not 0 with STATUS OK or DONE: it restores as for RESTORE (its 'R', a control byte, ends a
 * menu still showing as a Cancel); not 0 otherwise (backing up, BAD): it leaves, RAM untouched. (MP_ACK is 16 bits:
 * it is 0 again after 65,536 bytes, i.e. after some 32,800 ticks, about 90 minutes shown; an unseen reset exactly
 * then would back up again over the menu's RAM. Not guarded.)
 *
 * A CHIP RESET with the 68000 running on (the main board pulling /RST; a 68000's RESET line resets only the chips)
 * resets CIA-A, which turns OVL on again: chip RAM reads then return ROM, and writes may be lost. The program clears
 * OVL itself (CIA-A DDRA = 3, PRA = 2) and watches DDRA, which the chip reset clears: if it changed during the backup,
 * the backup may hold ROM bytes, so it leaves with RAM untouched (no confirm); while the menu shows, it takes the
 * way out (restore, as when lost); during the restore it clears OVL and restores again.
 */
#include "banner_layout.h"

#define MENU_REGION      0x40000   // chip RAM
#define MENU_LEN         0x8000    // 32 KB backed up
#define MENU_PLANE0      0x40000
#define MENU_PLANE1      0x43E80   // MENU_PLANE0 + 16,000
#define MENU_COPPER      0x47D00
#define MENU_SPRITE      0x47D80
#define MENU_NULLSPR     0x47DC0
#define MENU_VARS        0x47DC4
#define MENU_STACK       0x48000   // top (first push lands at $47FFE)

#define MENU_SCRATCH     0x40000   // table offsets
#define MENU_SCRATCH_END 0x60000
#define MENU_SCREEN      0x60000
#define MENU_SCREEN_BYTES 32000
#define MENU_BUF         0x70000
#define MENU_CHAN        0x78000
#define MENU_CHAN_WORDS  1024
#define MENU_CHAN_CTRL   0x200     // channel word offset bit: a control byte (R, P, F)
#define MENU_PARAMS      BANNER_PARAMS
#define MENU_CRCTAB      0x7F000
#define MENU_PTRIMG      0x7F400

// Words at MENU_PARAMS + offset, written by the adapter.
#define MP_ACK           0x00      // bytes accepted so far, low 16 bits
#define MP_STATUS        0x02      // MENU_ST_*
#define MP_CNT           0x04      // u32: region bytes received (at the confirm)
#define MP_CRC           0x08      // u32: the adapter's CRC-32 of them
#define MP_SEQ           0x0C      // bumped with every redraw
#define MP_FIRST         0x0E      // first and last screen line the redraw changed (inclusive)
#define MP_LAST          0x10
#define MP_TARGET        0x12      // MENU_TG_*, with STATUS DONE (or RESTORE)
#define MP_LEN           0x14      // the region's length in bytes (MENU_LEN, or BANNER_HR_LEN): backed up and restored
#define MP_MODE          0x16      // MENU_MODE_*: what the screen is
#define MP_COL0          0x18      // the menu's colours, $RGB, loaded into COLOR00-03 as the display goes on: the
#define MP_COL1          0x1A      // config's look (menu_config.h), the defaults without one (the banner has its own)
#define MP_COL2          0x1C
#define MP_COL3          0x1E
#define MP_WORDS         16        // (room to BANNER_FINAL: 256 words)

#define MENU_ST_OK       0x600D    // backup confirmed: the screen is drawn, the 68000 may write RAM
#define MENU_ST_BAD      0xBAD5    // the backup didn't check: RAM must stay untouched
#define MENU_ST_DONE     0xD0E0    // an action: restore and go to FINAL
#define MENU_ST_RESTORE  0x8E57    // after a reset with the backup confirmed: restore only
#define MENU_ST_LEAVE    0x1EA7    // after a reset before the confirm: leave, RAM untouched

#define MENU_TG_BOOT     1         // an image is booted (Boot, Set default, the countdown)
#define MENU_TG_CANCEL   2         // back to the running image

#define MENU_EV_KEY      'K'
#define MENU_EV_MOUSE    'M'
#define MENU_EV_TICK     'T'
#define MENU_EV_RESTORE  'R'
#define MENU_RES_PASS    'P'
#define MENU_RES_FAIL    'F'
#define MENU_M_LEFT      0x80
#define MENU_M_RIGHT     0x40

#define MENU_TICK_FRAMES 8

/*
 * BANNER MODE (MP_MODE = MENU_MODE_BANNER): the quick-switch banner (two resets: "ROM 3 of 6" / the name / the
 * version), served by romswitch.c in place of an image for one boot, as the same program with the same protocol,
 * the same rules for RAM and the same ways out. Only the screen differs: a strip of BANNER_HR_LINES hires lines, one
 * bitplane (80 bytes a line), where the sprite banner had its text (centred on raster line BANNER_HR_Y0 +
 * BANNER_HR_LINES / 2), the rest of the screen the background colour; no pointer. The region is MP_LEN =
 * BANNER_HR_LEN bytes at MENU_REGION (backed up, checked and restored like the menu's 32 KB, in a fifth of the time):
 *   $40000  the plane (BANNER_HR_LINES x 80 bytes)   $41680  copper list (< 64 bytes)   $416C0  the 68000's variables
 *   $41700-$417FF  its stack
 * The adapter renders the strip into MENU_SCREEN (menu_render.h: menu_render_banner) and redraws it whole (MP_FIRST 0,
 * MP_LAST BANNER_HR_LINES - 1). Input: keys as the menu's ('K'); the right mouse button pressed: 'M' with
 * MENU_M_RIGHT, x and y 0 (no left button, no pointer); the ticks as ever. The adapter's banner model
 * (menu_model.h: menu_banner_*) answers: a redraw, or DONE (boot the image shown, keep the running one, or the boot
 * menu: then romswitch puts the menu program in at the MAGIC read, as from the sprite banner before).
 * Resets, chip resets, timeouts and BAD are the menu's (above), with one difference in romswitch.c: a reset while the
 * banner shows steps on. The program, started again, restores (or, not confirmed, leaves) as the menu's does and goes
 * to FINAL; there the adapter re-arms it (menu_run_rearm: the parameters of a fresh start) instead of handing over,
 * and releases it: it backs up again and shows the image stepped to. A BAD backup: the running image, no banner.
 */
#define MENU_MODE_MENU   0
#define MENU_MODE_BANNER 1
#define BANNER_HR_LINES  72
#define BANNER_HR_LEN    0x1800    // 6 KB: plane, copper list, variables, stack
#define BANNER_HR_PLANE  0x40000   // = MENU_PLANE0 (the 68000's copy writes plane 0 there in both modes)
#define BANNER_HR_COPPER 0x41680   // BANNER_HR_PLANE + 72 x 80
#define BANNER_HR_VARS   0x416C0
#define BANNER_HR_STACK  0x41800   // top: MENU_REGION + BANNER_HR_LEN
#define BANNER_HR_Y0     0x6C      // the strip's first raster line (0x90, the sprite banner's centre, - 36)
#define BANNER_HR_Y1     0xB4      // the line after its last (0x6C + 72; at or above 0x80: OCS DIWSTOP's V8 = !V7)
#define BANNER_HR_BG     0x0036    // COLOR00 outside the strip (the sprite banner's colours)
#define BANNER_HR_BAND   0x0058    // COLOR00 in the strip, behind the text
#define BANNER_HR_TEXT   0x0fff    // COLOR01
#define MENU_POLLS       200000    // ACK polls before the 68000 gives up on a byte (about 1.5 s at 7 MHz)
