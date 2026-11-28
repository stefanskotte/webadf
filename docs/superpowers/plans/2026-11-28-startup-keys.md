# Start-up triggers and ROM keys (from the Discord thread) — design and plan

> **For agentic workers:** REQUIRED SUB-SKILL: superpowers:subagent-driven-development. Steps use `- [ ]`.

**Why:** testers in the WifiFloppy/WifiRom Discord thread (2026-11-28): kavanoz — the right mouse button at boot is used
by A409x cards, Help and Del by Kickstart and A409x, the left button by some CPU cards: "a minefield", so the trigger
must be configurable to suit each machine; Pillock — map up to 10 Kickstarts to F1-F10, held at start-up, and simply
don't assign a key something else uses. The user: "make it all configurable to suit your individual needs".

**Goal:** (1) more start-up trigger choices for opening the boot menu; (2) per-ROM start-up keys F1-F10: holding one at
power-on/reset boots that ROM once (the default stays), without the menu.

**Constraints (Global):** adapter: no new .bss/.data; USB-DPRAM byte-wise; banner/peek.S writes no RAM; the start-up
check must stay as fast as today when only mouse triggers are set (no keyboard wait); with any keyboard trigger or any
ROM key set, it waits for the keyboard's power-up stream plus the existing 0.5 s grace for USB keyboard adapters
(peek.S, PEEK_HELP_GRACE_LINES — generalise it to all watched keys); older parts fail cleanly (a config field old
adapters don't know is ignored; old main boards refuse a job they can't parse with the existing "bad job" words);
host tests; WinUAE model builds; web tsc/vitest.

## Design

**Triggers (config blob 'WMN2' trigger byte becomes a bit set):** bit 0 right mouse (today's 1), bit 1 Help (today's
2), bit 2 left mouse, bit 3 Del. Values 0-3 keep their meaning. Web choices (Board settings → Boot menu, "Open the
menu at start-up when…"): Off; Right mouse button held (default); Left mouse button held; Help key held; Del key held;
Right mouse button or Help. Left mouse = CIA-A PRA bit 6 (port 0 fire), read like the right button (settle, two
reads). Del = raw key $46 in the power-up stream / grace window.

**ROM keys:** a per-ROM `key` 0 (none) or 1-10 (F1-F10, raw $50-$59) in the config items (blob: the item's flags
byte, bits 4-7 = key number; bits 0-1 stay hidden/library). Unique per board (the web refuses a duplicate; the adapter
takes the first if a blob has two). The start-up check reads the keyboard stream when any item has a key: an F-key
held (seen in the stream, or pressed in the grace window) → it tells the adapter (PEEK_SAY code + key number) → the
adapter boots that ROM once: like the banner's hand-over, the chosen image goes in around FINAL and is released; the
default is untouched. If both a menu trigger and a ROM key are held, the menu wins. An F-key whose ROM isn't on the
board (removed) is ignored: the default boots.

**Web:** Board settings → Boot menu gains the trigger choices; each ROM row's ⋯ menu gains "Start-up key…" (a small
dialog: None / F1-F10, keys used by other ROMs on this board shown as taken), stored in devices.rom_menu items
`key`; the card row shows `F3` as a small tag; the menu job wire item gains `f` (0-10); the main board's parse_menu
accepts `f` and the new trigger values and writes them into the blob. Help: the boot-menu topic mentions the trigger
choices and ROM keys (under 280 words).

## Tasks
1. Adapter + peek.S: trigger bits (left mouse, Del), ROM keys in the blob, the check's keyboard read for any watched
   key with the grace, PEEK_SAY for a ROM key, the adapter's boot-once hand-over from the check; tests (config parse,
   peek flows in test_menu_run incl. menu-wins, unknown key ignored, mouse-only triggers stay fast, Del, left mouse);
   build; WinUAE model (add a `keyhold`/`lhold` script use if needed).
2. Main board: parse_menu `f` per item and trigger values 0-15; tests.
3. Web: trigger choices, Start-up key dialog with uniqueness, row tag, wire `f`, help; tests.
4. Bench (A500+ via PiKVM: F-keys via the HID API; left mouse via send_mouse_button left held through a reset).
