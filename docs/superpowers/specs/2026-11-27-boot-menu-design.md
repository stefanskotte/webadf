# wifirom boot menu: design

Date: 2026-11-27. Repo: webadf (web app) with `wifi-rom/` (adapter, main board, banner firmware).
Builds on: `2026-11-27-rom-boards-design.md` (ROM boards, job queue, menu order, default, Arrange).

## Intent

A full boot menu on the Amiga for picking which Kickstart to boot, in the look of Commodore's Early Startup
Control screen (Kickstart 2.0 style: grey screen, bevelled buttons, Topaz, mouse), because that look is the one that
follows the Amiga interface guidelines most closely. What it shows and how it behaves is set from the webadf web app.

The quick switch stays as it is: someone who knows the sequence by heart switches with Ctrl+Amiga+Amiga and the
one-line banner and never needs the menu. The full menu is one key away from that banner.

## Goals

1. **Quick switch unchanged.** Long Ctrl+Amiga+Amiga shows today's one-line banner; stepping, number keys, Return,
   Esc and the countdown work exactly as now.
2. **Into the full menu from the banner:** pressing **Help**, or the **right mouse button**, while the banner shows
   opens the full menu.
3. **From the web:** a **Show boot menu** action on the wifirom card restarts the running Amiga straight into the full
   menu (the restart-by-trap path the card already uses for *Restart into it now*, target "menu").
4. **The full menu** (2.0 style, see Look): the ROMs in the board's menu order, with their names and notes; choose with
   the mouse or keys; **Boot** boots the chosen ROM once and leaves the default alone (the web app's rule); **Set
   default** moves ★ to it and the menu stays open (the user's call, 2026-11-28: set 3.1 as the default, then boot
   3.2 once; the new default is saved when the menu ends, however it ends); **Cancel** goes back to the ROM that was running. A countdown boots the highlighted ROM;
   any input stops the countdown.
5. **Nothing kept in RAM is lost.** Like the banner, the menu must leave chip and fast RAM as it found them (RAD:,
   resident modules, other boot hooks), on every way out except power loss.
6. **Customised from the web app, stored on the adapter**, so the menu works with the main board off or offline:
   - per ROM: the **name** shown on the Amiga, a short **note**, and **hidden** (left out of the menu and the quick
     switch on the Amiga; still listed in the web app);
   - for the board: the menu **title**, the **countdown** (off = wait for a choice, or N seconds).
   The order and the default are the ones Arrange already sets.
7. **The names match the card.** With no name set, the Amiga shows the name the card shows (webadf's recognised
   name, e.g. "Kickstart 3.1 (A500/A600/A2000)"): the web app sends the names it shows, not only the custom ones.

## Non-goals (for now)

- Opening the menu at power-on or with another trigger (both mouse buttons is Kickstart's own Early Startup menu).
  To be configurable later; this design must not block it.
- Custom colours, logos, themes. The menu keeps the standard 2.0 look on purpose.
- 32-bit pairs on hardware and 1 MB ROMs (backlog #17): the design must not rule them out, but they aren't built or
  tested here.
- Editing the menu from the Amiga beyond Set default (no renaming on the Amiga).

## Anti-goals

- A menu that loses a RAD: disk or resident module. If the RAM can't be kept safely, the menu doesn't ship.
- Anything that makes the quick switch slower or different.
- A menu that only works when the main board is online.

## Constraints (from the hardware and what exists)

- The adapter serves the 512 KB ROM window from a RAM table and sees ROM reads only by sampling the last address the
  bus DMA fetched in a tight loop (a 68000 read lasts over 500 ns; the emulator sees every read). Repeated reads of
  one address can't be told apart; a channel from the 68000 to the adapter must be handshaked.
- The Amiga can only display bitplanes, copper lists and DMA sprites from chip RAM. A 640x200, 2-bitplane screen is
  32,000 bytes, plus a copper list and the pointer sprite.
- Adapter RAM is nearly full; it has 8 MB PSRAM (U4, APS6404L, tested in bringup) for bulk data.
- The banner today: `wifi-rom/firmware/banner/banner.S` (68000, no RAM, sprites in manual mode, keys read through
  the key window), layout in `adapter/src/banner_layout.h`, state machine in `adapter/src/romswitch.c`, Topaz taken
  from a ROM on the board (`scan_topaz`). Built with m68k-elf-gcc; the generated header is committed.
- Settings on the adapter are power-safe (settings v2/'WST3' bridge, compaction); the menu config must be too.
- Link: protocol 2, frames up to ~1 KB, status 7 BUSY; main board runs jobs from the webadf poll (`rom_jobs.c`).

## Approaches considered

- **A. Real screen in chip RAM, RAM backed up into the adapter (chosen).** Before drawing, the menu program streams
  the chip RAM it will use to the adapter through handshaked ROM reads; the adapter keeps it in PSRAM and the program
  reads it back and restores it before booting. The adapter renders the whole screen (in C, from the config) into the
  ROM window; the 68000 copies it to chip RAM and reports input. Small 68000 code, testable rendering, full 2.0 look.
  Risk: the backup channel is new; it is proven first (Phase 1).
- **B. Same screen, no backup.** Simpler; may overwrite what was kept in chip RAM. Kept only as a fallback the user
  must agree to if A fails.
- **C. Sprites only, no RAM.** ~16 characters wide, sprite colours; can't look like the Early Startup screen. Ruled out.

The how was left to the builder side; A was picked as the way that meets goal 5 without giving up the look.

## Design

### On the Amiga

**Entering.** The banner gets two more keys: Help (raw $5F) and the right mouse button (POTGO/POTINP bit, read by
the banner each frame like the keyboard). Either one tells the adapter (through the key window, as keys do now) to
switch to the menu program: the same hand-over the banner uses to boot an image (MAGIC poll, FINAL loop, reset and jump),
but into the menu program instead of an image. The web's *Show boot menu* uses the existing restart-by-trap path
with the menu program as its target.

**The menu program** (68000 assembler, built like the banner, served from the ROM window):
1. Interrupts and DMA off, as the banner does.
2. **Backup:** streams the chip RAM region it will use to the adapter, then the adapter confirms it holds all of it
   (count + checksum) before anything is written. If the adapter can't confirm, the program does not touch RAM and
   falls back to the banner (or boots the running ROM) - never draws without a backup.
3. Copies the screen (and copper list, pointer sprite) from the ROM window into the region and turns the display on.
4. Loop: reads mouse (JOY0DAT, buttons), keyboard (CIA-A handshake as the banner does) and the frame; reports input
   to the adapter through a key/input window; when the adapter has redrawn, copies the changed lines again (the
   adapter tells which, through a small "dirty" table it serves).
5. On Boot / Cancel / timeout: restores the region from the adapter's copy (served back through the ROM window),
   checks it against the backup checksum, then takes the existing hand-over to the chosen image.

**Region.** A fixed 32 KB-plus block in the first 512 KB of chip RAM (present on every Amiga), away from the exception
vectors and exec's low structures. Exact place is the builder's call, recorded with its reasoning.

**Reset while the menu shows.** The adapter still holds the backup: it serves a restore path (restore, then the
running ROM) so a reset never leaves the menu's screen in RAM. A long Ctrl+Amiga+Amiga in the menu behaves as
Cancel.

### Look (2.0 Early Startup style)

```
┌──────────────────────────────────────────────────────────────┐
│ <title, default "wifirom">                   Boot ROM menu   │
├──────────────────────────────────────────────────────────────┤
│  ┌────────────────────────────────────┐   ┌──────────────┐   │
│  │ ★ Kickstart 3.1 (A500/A600/A2000)  │   │     Boot     │   │
│  │   Games 1.3            for WHDLoad  │   └──────────────┘   │
│  │ ▸ Kickstart 3.2.1 (47.102)         │   ┌──────────────┐   │
│  │   Kickstart 2.04 (A500+)           │   │ Set default  │   │
│  └────────────────────────────────────┘   └──────────────┘   │
│                                           ┌──────────────┐   │
│  Boots in 8 s · ↑↓ choose · Return boot   │    Cancel    │   │
│                                           └──────────────┘   │
└──────────────────────────────────────────────────────────────┘
```

- Hires 640x200 (PAL and NTSC both show the 200 lines), 2 bitplanes, the 2.0 colours: grey $AAA, black $000,
  white $FFF, blue $68B. Topaz 8 from a ROM on the board (as the banner); a built-in fallback font if none has one.
- ★ marks the default, ▸ the running ROM, a filled bar the highlighted row. The note shows right-aligned in the row.
- More ROMs than fit: the list scrolls (keys and a 2.0-style scroller or arrows).
- Keys: ↑/↓, 1-9 (as the banner), Return = Boot, Esc = Cancel, D = Set default. Mouse: click a row to highlight,
  double-click = Boot, click buttons. The pointer is the standard 2.0 pointer.

### Settings and where they live

- **webadf** stores the menu config per board: title, countdown, and per ROM (by sha256/crc+size) name, note, hidden.
  Edited on the wifirom card: **Board settings → Boot menu** (title, countdown) and in each row's "…" menu (name on
  the Amiga, note, hide from the Amiga's menu). Saved with the job queue ("Saving to adapter…" row, as Arrange), and
  re-sent when a ROM is added (its name must reach the Amiga).
- **Main board**: a new job kind that writes the menu config to the adapter over the link (a new link command,
  chunked within the frame size; BUSY-aware). Status reports a short config hash per adapter so the web knows what
  the adapter holds.
- **Adapter**: stores the config in its power-safe settings (new settings version; old firmware ignores or refuses it
  cleanly), keyed by image identity like the order. Limits (builder's call, stated in the plan): e.g. name ≤ 32
  chars, note ≤ 24, title ≤ 32, ASCII/Latin-1 the font covers; countdown 0 (off) or 3-60 s. Hidden images are skipped
  by the quick switch's stepping and the menu; the default can't be hidden (the web refuses).
- Without config, the menu shows each ROM's built-in name (Kickstart version), the title "wifirom", a 10 s countdown.

## Phases (order of work)

1. **Backup channel spike** (throwaway, then hardened): 68000 streams N KB to the adapter and reads it back; prove it
   bit-exact and timed in WinUAE and on the A500+ (including RAD: surviving a menu round trip). Gate for the rest.
2. **Menu program + adapter rendering** with fixed sample config: enter from the banner (Help / right button), draw,
   input, Boot/Set default/Cancel, countdown, reset-while-shown restore. Host tests for rendering and the input state
   machine; WinUAE; A500+.
3. **Config storage + link command** on the adapter (power-safe, host-tested with the cut/tear harness).
4. **Main board job** for the config; status hash.
5. **Web app**: card settings, row menu entries, *Show boot menu*, job wording; db/unit tests.

## Calls made after review (Claude's, the user can correct)

- **Starting highlight and countdown.** Opened from the banner (Help / right button): the highlight starts on the
  ROM the banner was showing, and the countdown boots it. Opened from the web (*Show boot menu*): the highlight starts
  on the running ROM, so a countdown nobody watches goes back to it. A countdown boot is a boot-once, like **Boot**
  (the default only moves with **Set default**). The quick switch keeps its own rule (unchanged).
- **The card's existing "Open ROM menu on the Amiga"** becomes **Show boot menu** and opens the full menu (the
  `restart {menu: true}` job keeps its wire format; the adapter decides). An adapter with older firmware shows the
  banner instead.
- **Phase 1's hardware gate** is run by Claude on the user's A500+ (bench access: link, PiKVM); the user helps where
  a hand is needed (a RAD: disk check). If the backup can't be made bit-exact, work stops and the user decides
  (approach B or not at all) before phases 2-5.

## Start-up hotkey (added 2026-11-27)

The user asked for a way to open the menu during boot. Holding the **right mouse button** (default) or **Help**
while the Amiga powers on or resets opens the full menu. The trigger is set from webadf under Boot menu:
*Right mouse button held* (default) / *Help key held* / *Either* / *Off*. The adapter serves a tiny check program
first on every boot (when the trigger isn't Off). It writes no RAM, reads the mouse button at once (a few ms
added), and waits for the keyboard's power-up key stream only when Help is enabled. Then it opens the menu or
hands over to the default image. The quick switch (long Ctrl+Amiga+Amiga) keeps priority. Any failure falls
through to a normal boot.

## Left to the builder

The chip RAM region, the handshake protocol and its timing, the screen layout in pixels, the settings encoding and
limits, the link command layout, and the names of new jobs/columns - each recorded in the plan with its reasoning.
