# Boot menu: the ROM: folder, paged — design and plan

> **For agentic workers:** REQUIRED SUB-SKILL: superpowers:subagent-driven-development. Steps use `- [ ]`.

**Goal:** replace the boot menu's inline library rows (plan 2026-11-28-menu-fetch.md, merged) with a folder: the board's
ROMs, then a row `ROM:`; entering it lists the whole ROM: library for this machine, loaded page by page from the server
as the user moves down the list (no limit). Choosing a library ROM: on the board -> boot it at once (as a board row);
else fetch it over Wi-Fi as today (once image).

**User's decisions (2026-11-28):** the folder lists *all* library ROMs for the machine, those on the board included
(marked `on board`); no limit: fetched as you move down the list.

**Constraints (Global):** as the menu-fetch plan: only ROMs for the machine (the server filters by the board's bus;
16-bit only); adapter: no new .bss/.data (the library cache lives in the table's scratch area beside menu_run_t, which
has plenty: say so with a static assert on the room used), USB-DPRAM byte-wise; older parts fail cleanly (link proto 5;
a main board that never answers a page request -> the folder shows `Loading…`, then `Couldn't load ROM:` after the
same 60 s no-progress rule); host tests; WinUAE model builds; web tsc/vitest.

## Design

**Menu (adapter menu_model/menu_render/menu_run).**
- Top level: board rows as today, then one folder row `ROM:` (16-bit boards only) — drawn like a row with a folder
  marker (a small bitmap like ★/▸; note column `folder`), never highlighted first, never booted by the countdown.
  Return/double-click/Boot on it enters the folder. The countdown stops when the folder is entered.
- In the folder: first row `◂ Back` (Return or Esc goes back to the top level, highlight on `ROM:`), then the library
  entries loaded so far, then, while more are known to exist or a page is on its way, a `Loading…` row (not
  selectable). An entry on the board (crc+size match) shows `on board` in the note column; Boot on it boots that
  board entry (MA_BOOT, as a board row); Boot on another fetches it as today (the fetch status line, Esc cancels the
  fetch first, then a second Esc goes back). Set default on a library entry on the board sets that board entry;
  otherwise nothing. 1-9 pick within the visible rows as today. Scroll arrows as today.
- Paging: entering the folder requests offset 0; when the highlight comes within 5 rows of the last loaded entry and
  more exist (total from the first page), request the next offset. One request at a time; a page answers
  `{total, offset, n entries}`; the cache keeps entries in order (a page whose offset doesn't match the next expected is
  ignored). No progress for 60 s on a request -> `Couldn't load ROM:` row (selectable: Return retries).
- Cache: in the table scratch area (not .bss): up to as many entries as fit in the scratch room (each crc u32, size
  u32, name ≤ 32 bytes + len) — state the number (thousands); beyond that, paging stops (`…` row) — practically no
  limit.

**Link (adapter link.c, proto 5).** HELLO's want gains a kind: after the fw NUL, `want_kind u8` (0 none, 1 ROM fetch,
2 library page), then for 1: crc u32, size u32; for 2: offset u32, limit u8 (main board parses from the end as
today's rule: exactly the bytes for its kind). New command 0x0C LIB_PAGE: `total u32, offset u32, n u8, n x {crc u32,
size u32, len u8, name[len]}` (≤ the frame size: 20 entries of ≤ 41 bytes fit), accepted while the menu waits for that
offset; answers OK, else BUSY/refused. (The old ROM-fetch HELLO layout of proto 4 becomes kind 1; old main boards
(proto-4 parser) must not misread a proto-5 HELLO: they take the want only when exactly 8 bytes follow the NUL — a
kind-2 want has 5 bytes, a kind-1 want 9: neither is 8, so an old main board sees no want; fine.)

**Main board (net_main.c watch, rom_client.c, adapter_link.c).** On a kind-2 want (proto ≥ 5): `GET
/api/device/rom/library?offset=<o>&limit=<l>` (device token) -> JSON `{"total":N,"items":[{"c":"crc8hex","s":size,
"n":"name"}...]}` -> LIB_PAGE. On kind 1: the existing fetch. One request at a time; a vanished want stops.

**Web.**
- `GET /api/device/rom/library?offset&limit` (device-authenticated, like by-ref): the org's library ROMs whose bus equals
  the board's reported bus (16-bit boards only; else `{total:0, items:[]}`), in a stable order (name, then id),
  `limit` ≤ 20, names via menuName (Latin-1 transliterated, ≤ 32 chars). Tests (paging, bus filter, org scope).
- Stop sending library items (`l:1`) in the menu job (buildMenuArgs back to board items only; keep the firmware's `l`
  parsing for compatibility). Keep the library-change re-send (board ROM names come from library names).
- Help (boot-menu topic): the folder, paging, on board vs fetched; under 280 words.

## Tasks
1. Adapter: folder model/render, library cache + paging, LIB_PAGE, HELLO kinds, proto 5; tests (model: folder rows,
   Back/Esc, on-board entries boot, fetch from the folder, paging thresholds, out-of-order pages ignored, timeout row,
   retry; render: the default render without the folder must not change the golden CRC — the folder row adds to it
   only on boards that show it: update the golden only if unavoidable and say why; run: LIB_PAGE accepted only when
   waiting for that offset; fetch from the folder; a reset in the folder).
2. Main board: kind parsing, page request -> HTTP -> LIB_PAGE; tests.
3. Web: the library route, buildMenuArgs without library items, help; tests.
4. Bench (A500+ via PiKVM): folder shows, pages load on scroll (add test ROMs if the library is short: say so, the
   bench may need > 20 library ROMs — check what's in ROM: first), on-board entry boots, other entry fetches, Back/Esc.
