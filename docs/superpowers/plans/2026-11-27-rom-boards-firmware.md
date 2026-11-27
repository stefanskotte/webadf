# ROM boards: adapter and main-board firmware Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** the wifirom main board and adapter do what webadf now asks: report the adapter's ROMs, and run the jobs the
poll delivers (add, remove, arrange, restart / menu, fetch), so the ROM board card and Files control the A500+.

**Architecture:** the adapter gains link commands ARRANGE (order + default in one settings write) and READ (flash
bytes for copy-back), keeps an order list in its settings, stops saving the default on RESTART, and reclaims removed
space automatically. The main board's network core polls with `romAck`, runs one job at a time over the adapter link,
and reports a `rom` object in `POST /api/device/status`. Host tests (plain C on the Mac, against the sim's flash
emulation) cover the adapter's store logic; WinUAE covers the switching; the A500+ is the final check.

**Tech Stack:** C (pico-sdk 2.3.0, RP2350), the adapter firmware `wifi-rom/firmware/adapter`, the main-board firmware
`wifi-rom/firmware/mainboard`, the sim `wifi-rom/firmware/sim` (+ WinUAE fork `~/Devel/winuae-alice`, branch
`wifirom-model`, build dir `build-wifirom`), `cc`/`make` for host tests.

**Spec:** `docs/superpowers/specs/2026-11-27-rom-boards-design.md` (sections "Adapter firmware changes", "Main board
firmware changes", "What the board reports", "The job queue"). The web side is shipped (master 939418a0); its exact
contract is in `src/lib/rom/state.ts` (status `rom`), `src/lib/rom/job-wire.ts` (job args), `src/app/api/device/poll/route.ts`
(`romAck` / `romJob`), `src/app/api/device/rom/[sha256]/route.ts` and `src/app/api/device/rom-upload/route.ts` (WROM).

## Global Constraints

- Never disturb the running Amiga: the adapter serves from SRAM; flash writes, reads and compaction never touch the
  table being served. Only RESTART changes what the Amiga runs.
- RESTART never changes the default. The default changes only by ARRANGE, by SELECT, and by the Amiga's own menu.
- Power-loss safe (issue #11): at every instant the store scans to a valid list and the default/running image stays
  bootable; settings stay A/B with sequence + check.
- Images are identified by `{crc32, size}` on the wire (lowercase 8-hex crc); indices are only positions in a list.
- The menu order is one order: ARRANGE's order is what LIST returns, what the banner's 1-9 keys and stepping use.
- Old settings sectors (`WSET`, and the older `WSEL`/`ROLE`) must still read; images not named in the order follow in
  store order.
- Link protocol version (HELLO byte 0) goes from 1 to 2. `link.py` and `mb.py`'s `rom` console follow the new commands.
- Status `rom` object exactly as `src/lib/rom/state.ts`: `bus` 16|32, `adapters` per port "ok"|"absent"|"unpowered"|"error",
  `free` bytes (reclaimable counts as free), `running`/`default` index into `images` or -1, `images` ≤ 32 in menu
  order `{size, crc, ver, rev}` (ver/rev null if not a Kickstart), `jobAck`, `job {seq, ok, error, index}` or null.
- Board job contract (from the web side's final review): run one job at a time; **never poll while a job runs**;
  report the result in a status POST **before** the next poll; then send `romAck=<seq>`; `restart` jobs are delivered
  once; a job may be refused by the board with `ok:false` + a short `error`.
- Main board poll body buffer: `BODY_MAX` 4096.
- 32-bit boards: both adapters hold the whole image; add/remove/arrange go to both; restart is not sent by the server.
- Never kill processes by name; stop servers by port.

## Review Focus

1. A power cut during compaction or an add: the store must scan clean and boot the default (host test cuts power at
   every flash operation of a compaction and of an add, then rescans).
2. ARRANGE naming an image the adapter doesn't have (stale web list): refused cleanly, settings unchanged.
3. The Amiga's menu choosing a default while a job runs: the next report shows it; ARRANGE from an older draft is
   rejected by the web before it gets here, but the adapter must still apply whatever ARRANGE says atomically.
4. A `fetch` of a 512 KB image over the 1 MHz link while the Amiga runs: no late reads, the copy's crc matches.
5. The network dropping mid-`add` (download or upload): the job reports `ok:false`, nothing half-written is bootable,
   and the next job still works.

---

### Task 0 (web): a board that hasn't reported yet is not "Amiga is off"

User report: a freshly paired ROM board shows the red "Amiga is off" because `romBoardOnline` treats a missing
`romState` as `amiga_off`. Fix: a third state for "online, no report yet".

**Files:**
- Modify: `src/lib/rom/board.ts` (`romBoardOnline` → `{ ok: false, reason: 'no_report' }` when `romState` is null and
  the board is online), `src/lib/rom/card-look.ts` + `src/components/devices/rom-board-card.tsx` (no red strip for
  `no_report`; keep the neutral "Waiting for the board to report its ROMs."), `src/lib/rom/jobs.ts` and the Files
  drivers' refusal words (`no_report` → "The board hasn't reported its ROMs yet"), `src/lib/files/rom-files.ts`.
- Test: `src/lib/rom/board.db.test.ts`, `src/lib/rom/card-look.test.ts`, the relevant job/driver tests.
- [ ] Tests first (null romState + recent lastSeenAt → `no_report`; card shows no strip; a job is refused with the new
  words; an adapter "unpowered" report still → `amiga_off`). Implement; `pnpm test`, the touched db tests, `pnpm build`;
  commit `fix(rom): a board that hasn't reported yet isn't "Amiga is off"`.

### Task 1: Host test harness for the adapter's store

**Files:**
- Create: `wifi-rom/firmware/sim/test/Makefile`, `wifi-rom/firmware/sim/test/test_store.c`,
  `wifi-rom/firmware/sim/test/flash_host.c` (16 MB RAM-backed flash with XIP view, erase/program, and a power-cut
  hook: `flash_host_cut_after(int ops)` makes the Nth erase/program stop half-way and longjmp out)
- Modify: whatever `rom_store.c` needs to build on the host (it already builds in the WinUAE model via
  `sim/include` stubs; reuse those).

**Interfaces:**
- Produces: `make -C wifi-rom/firmware/sim/test` builds and runs `test_store`, exit code 0 = pass, one line per test.
  Helpers: `host_add_image(const uint8_t *payload, uint32_t size)` (writes a WROM container the way the link's
  WRITE_* path does, header last), `host_reset_flash()`.
- [ ] **Step 1:** write tests for today's behaviour: scan of 3 added images; delete hides one; select + rescan keeps the
  selection; a cut during an add leaves the earlier images and no half image. **Step 2:** run, expect build fail.
  **Step 3:** implement the harness. **Step 4:** all pass. **Step 5:** commit `test(adapter): host tests for the image store`.

### Task 2: Settings v2 with the menu order; ARRANGE; LIST and the banner follow it

**Files:**
- Modify: `wifi-rom/firmware/adapter/src/rom_store.{c,h}`, `romswitch.c` (stepping, keys 1-9, banner "ROM n of m"),
  `link.c` (LIST order, new ARRANGE 0x08), `romserve.c` (status print), `wifi-rom/firmware/tools/link.py`
- Test: `wifi-rom/firmware/sim/test/test_store.c`

**Interfaces:**
- Settings record v2 (A/B sectors, little-endian words): `[0]'WST2' [1]seq [2]sel_off [3]sel_crc [4]role [5]n
  [6..6+n) order offsets [6+n] check` with check = ~xor of all previous words; `n` ≤ 32. `WSET` (v1) and the old
  format still read (order = none). Writes are always v2.
- `int rom_store_order(rom_entry_t *e, int n)` — sorts the scanned entries into menu order in place (named ones in
  order, the rest after in store order) and returns n; `rom_store_scan` callers that need menu order call it.
- `bool rom_store_arrange(const uint32_t *offsets, int n, const rom_entry_t *def)` — one settings write; false (and
  nothing written) if any offset isn't a live image.
- Link `0x08 ARRANGE`: payload `n u8`, then n × `{crc u32, size u32}`, then `has_default u8` + `{crc u32, size u32}`;
  resolves each `{crc,size}` to a live entry (ST_ARGS if any doesn't resolve or repeats). Answer: empty.
- LIST (0x02) returns entries in menu order. HELLO proto byte = 2.
- `link.py arrange <i> <j> …` (indices from LIST) and `link.py arrange --default <i>`.
- [ ] Tests first: v1 settings read with order empty; arrange then rescan gives the new order; unknown image →
  false, settings untouched; cut during the settings write → previous settings still valid; images added after an
  arrange appear last. Implement, pass, build the adapter (`cd wifi-rom/firmware/adapter/build && ninja`), commit
  `feat(adapter): menu order in settings, ARRANGE`.

### Task 3: RESTART leaves the default alone; READ for copy-back

**Files:**
- Modify: `wifi-rom/firmware/adapter/src/romswitch.c` (`finish` on a restart: no `rom_store_select`; the banner's own
  hand-over still saves), `link.c` (new `0x09 READ`), `link.h`, `wifi-rom/firmware/tools/link.py` (`read <i> <file>`)
- Test: `wifi-rom/firmware/sim/test/test_store.c` (READ bounds), WinUAE model run

**Interfaces:**
- `0x09 READ`: payload `crc u32, size u32, pos u32, len u16` (len ≤ 1024) → the payload bytes `[pos, pos+len)` of that
  image (not the header), from flash. ST_ARGS if the image isn't live or the range is outside it.
- WinUAE: `WIFIROM_SCRIPT` `restart <n>` then a power-on (new script action `poweron`, or check the A/B settings in the
  flash file after the run) shows the default unchanged; the menu (`restart menu` + key) still saves its choice.
- [ ] Tests first (READ bounds via a host call of the handler's core if separable, else via WinUAE log); implement;
  WinUAE run per the interface; commit `feat(adapter): RESTART keeps the default, READ`.

### Task 4: Automatic space reclaim (compaction), power-safe

**Files:**
- Modify/Create: `wifi-rom/firmware/adapter/src/rom_store.c` (+ `rom_compact.c` if it grows), `link.c` (WRITE_BEGIN
  compacts first when the end lacks room but removed images free enough), `romserve.c` (optionally compact when idle
  after removes)
- Test: `wifi-rom/firmware/sim/test/test_store.c`

**Interfaces:**
- `bool rom_store_compact(void)` — makes removed images' space reusable. Design is the implementer's (write it down at
  the top of the file), within: never erase a live image's only copy; header last on every new copy; clear the old
  copy's magic only after the new copy's CRC verifies; settings (default offset, order offsets) updated in one A/B
  write after each move that changes an offset the settings name; the serving image's identity in `romswitch_t`
  (`serving_offset`/`serving_crc`) follows its move.
- `uint32_t rom_store_free(void)` — bytes an add can use now or after compaction (used by status `free`).
- [ ] Tests first: after removing images, an add that didn't fit at the end now fits; the order and default survive
  compaction; **a power cut after every single flash operation of a compaction** (loop the cut point from 1 to the
  op count) then rescan: every live image present exactly once with a good CRC, default valid. Implement until all
  pass. Commit `feat(adapter): reclaim removed images' space, power-safe`.

### Task 5: Main board: report the adapters (`rom` in status), poll with `romAck`

**Files:**
- Modify: `wifi-rom/firmware/mainboard/src/rom_client.{c,h}` (poll with `romAck`, parse `romJob`, BODY_MAX 4096,
  drop the single-`desired` parsing), `net_main.c` (status every 60 s and after changes), `adapter_link.{c,h}`
  (ARRANGE, READ, protocol 2)
- Create: `wifi-rom/firmware/mainboard/src/rom_report.{c,h}` (builds the `rom` JSON from link HELLO/LIST of both ports)
- Test: `wifi-rom/firmware/mainboard/test/test_report.c` + `Makefile` (host: JSON builder from fake HELLO/LIST data)

**Interfaces:**
- `typedef struct { int seq; char kind[8]; char args[1024]; } rc_job_t;` `rc_result_t rc_poll(rom_client_t*, const char
  *token, uint32_t since, uint32_t rom_ack, rc_job_t *job)` — RC_OK with `job->seq > 0` when a job came.
- `int rom_report_json(char *out, int cap, const rom_board_t *b, uint32_t job_ack, const rc_job_result_t *res)` where
  `rom_board_t` holds per-port presence/HELLO/LIST; images merged across a pair (must match; else adapters[] "error").
- The network core asks both ports HELLO+LIST every 5 s while idle (the console core must not use the link at the
  same time: a mutex around link calls), and sends a status when the list, running or default changed.
- [ ] Host tests first for `rom_report_json` (16-bit board; empty board running/default -1; pair with matching lists;
  pair mismatch → "error"; unpowered port). Implement; build `wifirom_main`; commit `feat(mainboard): report the
  adapters to webadf`.

### Task 6: Main board: run the jobs

**Files:**
- Create: `wifi-rom/firmware/mainboard/src/rom_jobs.{c,h}`
- Modify: `net_main.c` (poll loop: job → run → status → ack), `rom_client.c` (GET `/api/device/rom/<sha>` streamed
  into PSRAM; POST `/api/device/rom-upload` streamed from READ), CMake (floppy `sha256.c`, `hardware_psram`)
- Test: `wifi-rom/firmware/mainboard/test/test_jobs.c` (host: arg parsing and port fan-out decisions with a fake link)

**Interfaces:**
- `rc_job_result_t rom_job_run(const rc_job_t *j)` → `{seq, ok, error[48], index}`:
  - `add {sha256,size,bus}`: download into PSRAM (8 MB, `__uninitialized_psram` buffer), check WROM header + payload
    crc + sha256 of the payload; `link_upload` to port A (and B on a pair; if B fails, delete A's copy); `index` =
    position of the new image in the next LIST.
  - `remove {crc,size}`: DELETE on each port holding it (by LIST lookup).
  - `arrange {order[], default}`: ARRANGE on each port.
  - `restart {crc,size}` / `{menu:true}`: RESTART on port A (16-bit only).
  - `fetch {crc,size}`: READ the image from port A in 1 KB pieces, POST it as a WROM container to `rom-upload`.
- Errors are short words for the web (`"no room"`, `"download failed"`, `"crc mismatch"`, `"adapter error"`, …).
- [ ] Host tests first (parse each job's args; fan-out per bus; error words). Implement; build; commit
  `feat(mainboard): run ROM jobs from webadf`.

### Task 7: On the A500+ (controller)

- [ ] Flash the adapter (main board → debugprobe via `mb.py --bootsel` + `picotool load -x`, `swd.sh flash`), then the
  main board back to `wifirom_main`. Restart the Amiga into a ROM via the link once to recover from the flash.
- [ ] In webadf (browser): the card lists the adapter's ROMs with ★ and running; add a ROM from ROM: (the Amiga keeps
  running); Restart now → the A500+ boots it (PiKVM screenshot); ★ unchanged; Arrange + Save → the Amiga's menu shows
  the new order; remove; copy a board ROM back to ROM:; Amiga off → "Amiga is off".
- [ ] Record results in `wifi-rom/BRINGUP.md`; commit; merge to master; push.
