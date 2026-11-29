# Quick-switch banner in hires (wifirom#23) — design and plan

> **For agentic workers:** REQUIRED SUB-SKILL: superpowers:subagent-driven-development. Steps use `- [ ]`.

**Goal:** the quick-switch banner (Ctrl+Amiga+Amiga twice: "ROM 3 of 6 / Kickstart 2.04 / 37.175") is drawn in hires
(640 px, the boot menu's look and built-in font) instead of low-res sprite text, with the same behaviour.

**User (2026-11-28/29):** "make the quick boot menu (blue one), in hires" (backlog), then "tackle 1,2,3" (this is 3).

**My calls (stated):**
- Hires needs a bitplane in chip RAM (OCS/ECS sprites are always lores; DMA can't read ROM). The banner borrows a
  small strip of chip RAM exactly as the boot menu borrows its 32 KB: backed up to the adapter first, checked
  (count + CRC-32), restored and checked before it leaves. So RAM kept across a reset (RAD:, resident modules) is left
  as it was, as today. The strip is small (one bitplane, about 640 x 48-64 lines plus a copper list and variables:
  ~4-6 KB), so the backup costs ~0.1-0.2 s before the banner shows (the menu's 32 KB takes ~1.1 s).
- One 68000 program: the boot menu's (banner/menu.S) gains a banner mode (a parameter: region length, screen
  geometry), so backup/restore/the channel/keys/ticks are the same proven code; the adapter's menu_run gets a banner
  model and renderer beside the menu's. banner.S (sprites) stays in the tree for one release as a fallback the adapter
  can serve if the backup fails (BAD) — or is removed if the fallback isn't needed; the implementer decides and says.
- Behaviour unchanged: shown for one boot after the quick switch (two resets); text "ROM n of m", name, version,
  "(now)"; 8 s countdown then the chosen ROM boots (it becomes the default, as today: the banner's hand-over is the
  Amiga's own choice); arrow keys / 1-9 step and pick; Return/Enter boot; Esc keeps the current; Help or the right
  mouse button open the boot menu; a further reset while it shows steps to the next ROM (as today) — with RAM borrowed,
  a reset restores the strip first (the menu's RESTORE path) and the banner comes back stepped (a new backup).
- Same colours as today's banner params (BP_COLOR_BG/TEXT) unless the menu's look reads better; the strip sits where
  today's text sits (vertically), centred, the rest of the screen the background colour.

## Global Constraints
- Adapter: no new .bss/.data in main RAM (state in the table's scratch / menu_run_t area as the menu's); USB DPRAM
  byte-wise; the bus served as today; romswitch's phases stay consistent (a power-on, a reset at any moment during the
  banner, the trap/peek paths, Help into the menu) — every existing test of the banner's behaviour keeps passing or is
  updated to the same behaviour in the new mode.
- The 68000 program writes no RAM before the backup is confirmed, and restores before leaving, on every path (keys,
  countdown, Esc, Help, a reset mid-backup, mid-banner, mid-restore) — the menu's rules (menu_layout.h).
- The default boot menu's render (golden CRC) is unchanged; the banner gets its own golden.
- Host tests (sim/test: model, render, run with the 68000 channel fake), the WinUAE model builds and shows it; the
  bench on the A500+ (PiKVM: two quick resets, then keys).

## Tasks
### Task 1: banner mode (adapter + 68000)
Banner model/render/run beside the menu's; menu.S banner mode (region length and screen from params); romswitch
serving it for the quick switch (and on BAD, the old sprite banner or straight to the current image — say which);
reset-steps; Help to the full menu (end banner mode with restore, then serve the menu program as today from FINAL);
tests; WinUAE model.
### Task 2: bench (A500+ via PiKVM)
Two quick resets -> hires banner; time from the second reset to the banner (vs today's); arrows/1-9/Return/Esc/Help/
right button; a third reset steps; countdown boots and saves the default; RAD: or a known RAM pattern survives (check a
chip RAM word before/after with the menu's own check, or the log's CRCs). Record in BRINGUP; close #23.
