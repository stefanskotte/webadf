# Boot menu: boot from ROM: over Wi-Fi — design and plan

> **For agentic workers:** REQUIRED SUB-SKILL: superpowers:subagent-driven-development. Steps use `- [ ]`.

**Goal:** the Amiga's boot menu also lists the ROM: library's Kickstarts that fit the machine and are not on the board;
choosing one fetches it over Wi-Fi while the menu stays on screen, then boots it once (Boot once's rules: a once image,
gone at the next reset). Option 2 of the user's choice (2026-11-28), on top of Boot once (plan 2026-11-28-boot-once.md,
merged).

**Constraints (Global):**
- Only ROMs for the machine: the web lists library ROMs whose recognised `bus` equals the board's; 16-bit boards only
  (as Boot once). The adapter also refuses a fetched image it can't serve (rom_entry_servable).
- Adapter: no new .bss/.data; USB-DPRAM accesses byte-wise/aligned; `-mno-unaligned-access` for files touching it.
  The menu program (banner/menu.S) should not need changes: the status line and redraws already exist.
- Older parts fail cleanly: link proto 4 for the new HELLO field; a main board that doesn't know it never answers a
  fetch, and the menu shows "Fetch failed" after its no-progress timeout. Old adapters ignore library items? No: the
  config blob gains a flag bit; old adapters must not misread it — check menu_config's item flags parsing; if old
  firmware would show library items as missing images, that is acceptable (they are skipped: no entry matches).
- Host tests for every rule; the WinUAE model must build; the web's tests and tsc pass.

## Design

**Config blob ('WMN2' items, menu_config.c):** item flag bit 1 = *library* (bit 0 is hidden). A library item names a
ROM by crc+size with its name; it matches no stored entry. Total items ≤ 32 (board images first, then library ROMs in
the library's order, capped).

**Adapter model/render (menu_model.c, menu_render.c):** rows = the board's entries as today, then one row per library
item whose crc+size is not on the board (no ★/▸ markers; note column shows `from ROM:` unless the item has its own
note). Keys/mouse as today. Boot (Return, double-click, Boot button, the countdown never — the countdown only boots
board ROMs; if the highlight is on a library row when it runs out, it boots the default... simpler: the countdown boots
the highlighted row only if it is a board ROM, else it stops) on a library row = **fetch**: the menu stays, the status
line shows `Fetching <name> over Wi-Fi…` then `… NN%`, Esc cancels the fetch (back to choosing), a second Boot is
ignored while fetching. Set default on a library row does nothing.

**Adapter fetch state (menu_run.c / romswitch.c / link.c):**
- The fetch is a field of the menu run: wanted crc+size, bytes received, start time.
- HELLO gains, at its end, `want_crc u32, want_size u32` (0, 0 when none); HELLO proto 4.
- While the menu shows and a fetch is wanted, WRITE_BEGIN/DATA/END with the once flag for exactly that crc+size are
  accepted (everything else still answers BUSY). Progress (bytes/size) feeds the status line (a redraw of that line only,
  through the existing dirty-line mechanism). On WRITE_END of the wanted image (CRC checked as ever), the menu ends with
  MA_BOOT of the new entry's index (the store rescanned; the menu's own entry copy updated so the hand-over finds it):
  restore, hand over, boot once.
- No progress for 60 s, or WRITE failure: the status line says `Fetch failed` and the menu goes back to choosing.
- Flash writes stall the adapter's loop for a few ms each: the menu channel is handshaked, the 68000 waits; record
  `busy_us_max` as today.

**Main board (rom_jobs.c / net_main.c / rom_client.c):** the watch reads HELLO; on a want (proto ≥ 4, 16-bit), it
downloads `GET /api/device/rom/by-ref/<crc>-<size>` (WROM, as the sha route), verifies (crc, size, sha256 from the
`X-Rom-Sha256` response header), uploads with the once flag (the same code as the `boot` job's upload; WRITE_* during
the menu), and does not restart (the adapter hands over itself). One fetch at a time; a want that disappears (Esc)
stops the upload at the next frame. Errors are logged; the adapter's timeout covers them.

**Web:**
- `GET /api/device/rom/by-ref/<crc>-<size>`: device-authenticated like `/api/device/rom/<sha256>`, finds the ROM in the
  device's org library by crc32+size, only if its bus matches the board's; 404 otherwise; same WROM body; header
  `X-Rom-Sha256`.
- Menu job args: library items `{c, s, n, o, h:0, l:1}` after the board's, for this board's bus, not on the board, up
  to 32 total; the main board passes them through (parse_menu accepts `l`), the blob gets flag bit 1.
- Re-send the menu job when the library changes (a ROM added, renamed or deleted in ROM:) for each of the org's ROM
  boards, as the after-add re-send does (auto job, createdBy null, superseding a pending menu job).
- Help (boot-menu topic): one sentence: library ROMs appear in the menu and are fetched over Wi-Fi.

## Tasks

### Task 1: adapter — library rows and the fetch
Files: menu_config.c/.h, menu_model.c/.h, menu_render.c, menu_run.c/.h, romswitch.c, link.c, sim tests
(test_menu_config, test_menu_model, test_menu_render (golden may change only if the default render changes — it
must not), test_menu_run). Tests first: blob with library items parses; rows (board then library, library items
matching a stored image skipped); Boot on a library row starts a fetch (status line), Esc cancels, countdown never
fetches; HELLO want fields; WRITE during the menu accepted only for the wanted image with once flag; progress redraws;
WRITE_END -> MA_BOOT of the new entry -> hand-over serves it as a once image; no progress 60 s -> Fetch failed, back to
choosing; Set default on a library row does nothing. Build adapter + WinUAE model.

### Task 2: main board — answer the want
Files: adapter_link.c/.h (HELLO want fields, proto 4), net_main.c (watch), rom_jobs.c (shared upload), rom_client.c
(by-ref download), rom_console (show want), mainboard/test. Tests: want seen -> download by-ref -> upload once, no
restart; want gone mid-upload -> stop; proto 3 adapter -> nothing; download 404 -> logged, nothing uploaded; parse_menu
accepts `l`.

### Task 3: web — by-ref route, library items in the menu job, re-send on library change
Files: src/app/api/device/rom/by-ref/... route + test, src/lib/rom/menu-config.ts buildMenuArgs (+ job-wire), the
library change hooks (src/lib/rom/library.ts register/rename/delete or the ROM: driver), help topic, tests.

### Task 4: bench (A500+ via PiKVM)
Menu shows library ROMs; choose one -> Fetching… NN% -> boots once; reset -> default, once image gone; Esc during a
fetch; a 32-bit ROM never listed. Record in BRINGUP.md; merge; deploy.
