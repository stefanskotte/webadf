# webadf — session handoff

**Written 2026-08-29, updated 2026-08-30 after plan 3b, updated again 2026-08-30 after
plan 4a, updated again 2026-08-31 after plan 4b.** Everything a fresh session needs to pick
this up cold. Read this first, then the spec, then the plan you are resuming.

---

## What this project is

A web app that stores an Amiga floppy-disk library and mounts disks to real Amiga
hardware over WiFi. You upload ADFs; each unique disk is stored once, keyed by its
SHA-256; you browse them and press mount; a custom board emulates the floppy drive.

**Live:** https://webadf.vercel.app · **Repo:** `stefanskotte/webadf` (private)

---

## Where things stand

**Written 2026-08-29; table re-checked row by row against git and the board on 2026-09-25.**

| | Status |
|---|---|
| **Plan 1 — foundation & library** | ✅ merged to `master`, in production |
| **Plan 2 — device plane** | ✅ tasks 1–4 done; **6–8 superseded** by plan 3a, not pending |
| **MFM encoder (`adfmfm`)** | ✅ **done** — byte-identical to Greaseweazle across all 61 archive disks (9,760 tracks) |
| **Plan 3a — device protocol** | ✅ done, merged to `master`, pushed |
| **Plan 3b — device UI** | ✅ **done, all 7 tasks, merged to `master`** |
| **Plan 4a — firmware protocol plane** | ✅ **done, merged to `master`, pushed.** Firmware compiles and has a green host suite. |
| **Plan 4b — captive portal** | ✅ **done, all 8 tasks.** Compile-time WiFi/pairing-code defines are gone, replaced by an AP-mode portal. Merged to `master` and pushed. |
| **Plan 5 — hardware bring-up** | ✅ **done on rev A2.** Portal, TLS, pairing, mount/eject, OLED, LED; the Amiga reads (WB3.1 boots), writes, and a second drive (DF1) works via SEL0 gating; see 3x, 3y, 4b–4e |
| **Super-admin plane** | ✅ **done, all 6 tasks, merged to `master` and live in production.** `/admin`: overview, user list with cascade delete, invites |
| **TOSEC identity scan** | ✅ **done, 12 tasks, merged to `master`.** `/admin/scan`: DAT import, hashing, matching, backfill |
| **OpenRetro enrichment** | ✅ **done, all 9 tasks, merged to `master` and live in production.** Enriches 6.6% of the real archive against TOSEC's 45.9%; see 3d |
| **e2e cleanup** | ✅ **done, merged and live 2026-09-01.** A run no longer leaks; 4,600 accumulated rows and 73 live invite codes swept; see 3e |
| **User-defined collections** | ✅ **done, all 9 tasks, merged to `master` and live in production.** A rail on `/library`, drag to file and to reorder; migration 0011 applied; see 3g |
| **Library covers, type pills, contrast** | ✅ **done, merged and live 2026-09-01.** Grid shows real cover art; grid and table both show a TOSEC-derived type; the grey ramp now passes WCAG AA |
| **Firmware updates (OTA) — CLOSED** | ✅ **done and closed 2026-09-25.** Registry (3ai), server half 2a (3aj, merged 2026-09-22) and board half 2b (3ak, merged 2026-09-23): select boards, press Update, confirm with the password, the board downloads a signed image into its other slot and confirms on boot. Used for real to ship 1.1.4 (seq 8) and 1.2.0 (seq 9). **Operator ruling 2026-09-25: the password-to-update flow is the finished feature** — no auto-update opt-in, no further increment |
| **Firmware release registry** | ✅ **done 2026-09-22.** The version identifies a build and is refreshed on every heartbeat; `firmware_releases` + `/admin/firmware`; Devices says which boards are behind; see 3ai |
| **Shell polish** | ✅ **done 2026-09-02.** The "/" hint, both navs centred on the viewport, zebra-striped file tree, and a navigation bar + scrim; see 3i |
| **Mobile responsive** | ✅ **done 2026-09-02, all surfaces.** Usable at 390px; nav becomes a bottom bar, touch drag no longer eats scrolling; see 3j |
| **Delete a title or a disk** | ✅ **done 2026-09-04.** Confirmation dialog, deliberate eject, blob never destroyed; see 3o |
| **Disk space on the browse page** | ✅ **done 2026-09-04.** Read from the allocation bitmap, agreeing with xdftool on 46 of 46 real disks; see 3p |
| **Create a blank ADF** | ✅ **done 2026-09-03.** A real formatted disk from a button, named inline; migration 0013 applied; see 3n. File add/edit/delete is NOT part of it |
| **Create ADF is one menu** | ✅ **done 2026-09-04.** One dropdown with FFS and OFS items replaces the sticky select plus button; the filesystem is no longer remembered between disks; see 3t |
| **Files inside an ADF** | ✅ **done 2026-09-04.** Add, delete, rename, replace contents, make and remove directories, through the browse page; every operation checked against xdftool rather than against our own reader; see 3u |
| **Drop a folder in, drag to rearrange** | ✅ **done 2026-09-05.** Drop from the OS into a staging area that checks fit in BLOCKS before writing; one commit, one blob; drag or keyboard to move entries between folders; see 3v |
| **Deleting the last disk no longer 404s** | ✅ **done 2026-09-05.** Navigates on the server's own `gameDeleted`, replaces rather than pushes, and goes where the breadcrumb points; see 3w |
| **Drag and drop inside an ADF** | ✅ **done 2026-09-05, all 11 tasks, merged to `master` and live.** Drop a folder from the OS to stage and batch-commit it as one blob; drag or keyboard-move an entry between directories; a cycle refusal our own reader cannot see the need for; see 3v |
| **Edit a title by hand** | ✅ **done 2026-09-03.** Per-group authority, and a scan never silently undoes an edit; see 3m |
| **Unified breadcrumb** | ✅ **done 2026-09-03**, and 2026-09-04 it follows the collection you came from; see 3l and 3r |
| **Image layout shift** | ✅ **done 2026-09-03.** The game page's cover and screenshots reserve their space; the library grid never had the bug; see 3k |
| **Typeahead search** | ✅ **done, all 7 tasks, merged to `master` and live in production.** A Spotlight-style pill in both shells; migration 0012 applied; see 3h |
| **Read-only ADF filesystem reader** | ✅ **done, all 10 tasks, merged to `master` (`src/lib/adffs`).** Reads 80.3% of the archive (49/61) against TOSEC's 45.9% and OpenRetro's 6.6%; see 3f |
| **Demozoo identification** | ✅ **done 2026-09-14, all 16 tasks, merged to `master`.** Complements TOSEC for non-games: weekly import, nightly matching, automatic links, suggestions, review queue, screenshots; see 3af |
| **Write-back piece 3 — the time machine** | ✅ **done 2026-09-21, merged to `master`.** History panel on every disk page: what changed per version, Browse read-only, Restore as a new version. **Restore passed on hardware 2026-09-22** (DB-confirmed rewind of v10 as v12); see 4l |
| **Write-back piece 2b (board)** | ✅ **done 2026-09-19, verified on hardware.** Amiga saves upload, close and land on the server as history versions, including offline and eject-right-after; keep-alive connection (4k). Two paths never yet run on the board: a multi-file save burst over keep-alive, and `up_forces_wprot`; see 4i–4k |
| **Write-back piece 2a (server)** | ✅ **done 2026-09-18, 5 tasks + final fix wave, merged to `master`.** Disk history tables, browser edits and renames recorded as versions, `POST /api/device/write` + `/close`, live write-protect; see 4g |
| **HFE v1 disks** | ✅ **done 2026-09-24, merged and live; bench-proven 2026-09-25.** Upload keeps the `.hfe`, the board plays it read-only, "Extract as ADF" when every sector decodes. Long-track HFEs (fw 1.2.0, 14 KB tracks, per-board `trackMaxBytes`): **Turrican boots on the Amiga**; extract round trip passed byte-exact. Only the weak-bit bench item is owed (needs a weak-bit HFE). A cylinder-17 hang after a disk swap is parked; see 3al, 3al-a |
| **NFC tap-to-mount** | ✅ **merged and live 2026-09-26 (master 0f6fbd1); firmware 1.3.0 (seq 10) confirmed on the board.** Tap a tag → the board mounts that disk from its own org's library (swap; same tag = no-op; 1 s rate limit). Claude writes tags: `pnpm nfc:write "<disk>"` arms the board through the poll, you tap a blank tag, the read-back is reported. HW-147C/Si512 reader on I2C1 (0x28). **Firmware 1.3.1 (seq 11, 2026-09-26): a tap needs 3 s of absence; a write never lands on a tag already on the reader.** Bench: write + tap-mount + same-tag proven; see §3am. **Fob button (2026-09-26, b6c4e7c):** an NFC icon on every library card and disk row writes that disk to a tag from the web (dialog picks disk and board, 2:00 countdown, read-back shown; withdraws on close/cancel/leave); shown only when a board reports a reader |
| **HD floppies, read-only** | ✅ **merged; firmware 1.4.1 verified on hardware 2026-09-27** (A500, Kickstart 3.1); see 3an |
| **HD disks: writes, history, editing, blank disks** | ✅ **merged 2026-09-28; firmware 1.5.1 (seq 31) on the board.** Bench steps 4-7 and the rev B `short 0` retest owed; see 3ao |
| **Multi-disk "Next disk" + Next-disk NFC card + preload** | ✅ **bench-proven 2026-09-29 (all 3ap steps).** ⚠️→✅ **Step 4 lost a file header on Locale (block 597): the swap did not wait for the Amiga to finish writing. Fixed in firmware 1.6.1 (swap waits for the drive light), bench-proven 2026-09-29; see 3ar. Open: a restore under a running Amiga (3ar).** 🟡→✅ **merged 2026-09-28 (`92ec133`), web live; firmware 1.6.0 (seq 32) published and targeted, installs when the Amiga is on and idle.** Bench acceptance owed; see 3ap |
| **Disk sets** | ✅ **merged 2026-09-29 (`aa3520d`), live; migration 0028 applied.** A title with several disks, arranged by a person: upload suggestion, title-page Disk set section (add, reorder, move out, undo). See 3aq |
| **Drive chips in the header** | ✅ **done 2026-09-25, merged and live.** Every paired board as a chip beside the wordmark: status dot, name, mounted disk; caret menu with Go to disk (the game page), Disk is Protected/Writable, and Eject (no confirm, below a divider). Pending states while a mount or eject converges. 1 chip + "+k" at 1280, 2 at 1536, 3 at 1920; below 1280 a single "Drives" list. Fed by `liveStateRows` (now carries the mounted game/title/disk no/format, all in `liveFingerprint`); `src/lib/drive-chips.ts`, `src/components/shell/drive-chips.tsx`. Unverified: 640–700 px the Drives button overlaps the pill (the search box already does, 640–767 px, on master). **2026-09-26 (`b40699c`): the chips are centred in the gap between the wordmark and the pill** (`src/components/shell/header-start.tsx` measures the pill's width; equal gaps at 1280/1536/1920, with and without Admin), and the "+k" chip shows one number at ≥1920 (a Tailwind breakpoint-order bug had shown "+2 +1") |
| **Five minors, 2026-09-25** | ✅ **merged and live.** Update confirm is a real modal (role=dialog, Escape, focus, Enter submits); the 50-board cap (`MAX_UPDATE_BATCH`) shows in the update bar; re-extracting an EDITED extract is a 409 `already_extracted` with a link; the not-extractable reason is visible text; a refused HFE's bytes are deleted when nothing references them (a two-round-trip race is documented in `releaseRefused`) |
| **Hardware** | rev A scrap (mirrored), **rev A2 in hand and working**. **Rev B is Shanshe's KiCad project, merged 2026-09-26 (PR #1, `22d3556`) and now the primary PCB** -- the generated-board toolchain (`generate_pcb.py`, `verify_board.py`, `export_gerbers.py`, renders) is gone. `pnpm hw:verify` (`wifi-floppy/hardware/hw_verify.py`) runs KiCad ERC/DRC + parity and checks the netlist against the firmware and §4c. **PR #2 (2026-09-26, `d871430`): `hw:verify` PASSES** -- 1k pull-ups to +5V on all eight host-driven lines (WGATE, WDATA, MTR, DIR, STEP, SIDE, SEL0, SEL1), power flags fixed, J2 moved 0.1 mm to clear U1's RF keepout (keepout zones verified unchanged; J2 now sits right at its edge); the assembly BOM (DNP flags, LCSC numbers) is for the operator to complete when sourcing; GP20 (NFC reset) is not wired. See the rev B entry in §4 |

**Current branch (2026-09-25):** `master`, clean and pushed; everything in the table is merged
and live. The board runs firmware `1.2.0+ge8ac726` (seq 9). **No increment is in flight.**

**Owed at the bench:** NFC tap-to-mount acceptance (§3am). **Still open, none started:** the HFE weak-bit bench item; the two hardware-untested write-back
paths (2b row); the super-admin audit log; the rev B respin (with Shanshe); NFC (designed later,
tag writing is a Claude-driven USB tool). **Suite on master 2026-09-25: 1,101 vitest, build clean,
362/362 Playwright (1.1 h), run alone on the database.**

*Historical (2026-09-03 onward), kept for the record:* the write-protect flip on a mounted disk
was built in 4j. The suite counts below are from 2026-09-14; the full suite is now **349
Playwright tests, ~1.1 h** (2026-09-24) — run it on port 3100 with a dev server you start
yourself, logged to a file.
**Suite on `master`:** 821 vitest (1 skipped), `pnpm build` clean, **256 Playwright** — 247 desktop at
1280×720 and 9 mobile at 390×844 (measured 2026-09-14 before the Demozoo merge: a full run
passed 250; the 6 failures were a missing `adf-archive/` in the worktree and two TOSEC tests
whose real-demo fixture Demozoo now links, fixed with Games set names, and those three spec
files then passed 16/16). `playwright.config.ts` has two projects. **A git worktree has no
`adf-archive/`** (it is gitignored): symlink the main checkout's before running e2e there.

**Known flake shape, so nobody debugs it twice:** the first two or three tests of a cold run can
time out at the 30s per-test limit while Turbopack compiles a route for the first time —
observed as `apiRequestContext.post: Test timeout` on `/api/ingest/complete`, and as
`signUpFresh` never reaching `/library`. Both pass in isolation and on a warm re-run. Before
concluding a regression, **re-run the failing spec alone**; if it passes, that was this.

**A third, and it cost two hours on 2026-09-03: a killed run ORPHANS its dev server.**
`playwright.config.ts` sets `reuseExistingServer: true`, so the next run adopts whatever is
holding port 3000 -- including a wedged process that never answers HTTP. The run then waits
forever with **no output at all**, which reads exactly like a slow cold compile. The tell is
`ps -o etime,time`: hours of elapsed against under a second of CPU, and no
`chrome-headless-shell` process ever started. **After killing a run, kill `next dev` and
`next-server` too**, and check `lsof -iTCP:3000` is free before restarting.

**Its sibling: do not start a spec while the previous run's teardown is still going.**
`globalTeardown` sweeps every test user by email domain, and it keeps running after the last
test reports. A spec launched into that window has its freshly signed-up user deleted
underneath it, which shows up as several tests in one file failing in ~500ms each — a cascade
that looks alarming and is nothing. Observed 2026-09-03. Wait for the teardown line
(`teardown: removed N test users...`) before re-running anything. Firmware: `pnpm firmware:test` green (2,467 checks, 13
binaries), `pnpm firmware:build` produces a `.uf2` — **and now requires
`PORTAL_AP_PASSWORD` set in the environment, or the configure step fails by design**; see
"Plan 4b" below for the full command.

*(2026-08-31 text, superseded: plans 4a and 4b have since run end to end on a real board —
see the table above.)*

### Before you touch the device UI

The rulings taken during 3b are in `docs/decisions/2026-08-30-device-ui-rulings.md`. Read it
before touching the mount action or the queries — it records why the multi-device picker is an
inline expansion rather than the dropdown the spec originally specified, and that is the
decision most likely to look arbitrary later. Both points are also summarised under "What to
do next" below, because both have been rediscovered the hard way once already.

### What 3a and 3b built

Desired-state reconciliation, not a job queue. `devices` carries what a human asked for and
what the device reported, separately and on purpose. Three device endpoints —
`GET /api/device/poll` (25 s long-poll), `GET /api/device/image/<sha256>` (WFMF, encoded on
demand), `POST /api/device/status` — plus human-facing mount, eject and write-protect. Two
pages that previously 404'd, `/devices` and `/games/[id]`, now exist.

## The thing that changed mid-flight — read this before anything else

The target hardware was redesigned during plan 2. It is no longer an ESP32 dongle
presenting USB mass storage to a Gotek. It is now a **self-designed RP2350 board**
(Pimoroni Pico Plus 2 W core) in `wifi-floppy/` that **emulates the floppy bus
directly** with PIO. There is no Gotek in the path at all.

Recorded as spec decisions **D14, D15, D16** (commit `2d81dd8`). **D5 is superseded**;
D10's *mechanism* is superseded but its "one disk at a time" property still holds.

What that invalidated:

| Old assumption | Reality |
|---|---|
| Serves raw ADF (901,120 B) | Serves **pre-encoded Amiga MFM**, ~2 MB, `WFMF` container |
| Device fetches a presigned Vercel Blob URL | Device fetches `GET /api/device/image/<sha256>` **from webadf** |
| Server does no encoding | Server **must implement an Amiga MFM encoder** |
| Long-poll returns a blob URL | Poll returns the image *identity*; the image is a separate fetch |

The format is defined by `wifi-floppy/firmware/src/image_loader.c` and documented in
`INTEGRATION.md`. The firmware and hardware trees were moved into this repo precisely
so the format and its encoder cannot drift apart.

---

## What to do next, in order

### 0. Two invariants in the 3b code that look like cruft and are not

Not a task — a warning, first because both are one refactor away from being undone:

- The multi-device picker is an **inline expansion, not a dropdown**, though spec §4
  originally said dropdown. A dropdown was built and measured to have a wrong-target bug —
  the open popup covered the next row's Mount button, so clicking what looked like disk 2's
  Mount silently mounted disk 1. `modal={true}` does not fix it (`MenuPositioner`'s `z-50`
  is unconditional) and neither does any placement. Do not "restore" the dropdown.
- `listDevices`'s org-scoped join on `games` is **preventing a live cross-tenant leak**.
  The production database holds three devices whose `desired_game_id` belongs to another
  organization — leftover e2e data, and that column has no foreign key. Removing the
  predicate puts a foreign title on the page. There is a test for it; do not weaken it.

### 1. Plan 4a — done. Read this before touching firmware.

Plan 4a shipped (merged to `master`):
mbedTLS with a provisioned bearer token per D16, the full §10 device-contract state
machine, two-slot PSRAM with fetch-before-transition, and both recorded firmware defects
fixed (`TRACK_SLOT_BYTES`/`TRACK_MFM_MAX` collapsed into one `TRACK_MAX_BYTES`; `bits` now
bounded before the `(bits + 7) / 8` arithmetic in `image_loader.c`). `http_fetch.c`/`.h`
— the old plaintext, path-addressed, credential-less fetcher — are deleted.

Full detail, including what got deferred and the rulings taken along the way, is in
`docs/superpowers/specs/2026-08-30-device-firmware-protocol-design.md`'s "What plan 4a
delivered" section and in "Before you touch the firmware again" below.

**Build and test commands (see also "Commands" at the bottom):**

```bash
# Both of these, copy-pasteable, from the repo root. The two exports are
# required for the BUILD, not the tests: plan 4b made PORTAL_AP_PASSWORD a
# hard CMake FATAL_ERROR (an empty WPA2 PSK cannot be reported back to a
# console-less board at runtime, so it is refused at configure time), and
# homebrew's arm-none-eabi-gcc ships no newlib and will not link.
export PATH="/Applications/ArmGNUToolchain/15.3.rel1/arm-none-eabi/bin:$PATH"
export PORTAL_AP_PASSWORD=<any WPA2 PSK, 8-63 chars>
pnpm firmware:build   # also needs pico-sdk >= 2.3.0 checked out (PICO_SDK_PATH).
                      # If configure behaves oddly, rm -rf wifi-floppy/firmware/build.
pnpm firmware:test    # plain C under clang, no toolchain/SDK/env vars needed --
                      # 506 checks across 13 binaries (measured, plan 4b final)
```

**`src/lib/adfmfm/firmware-parser.ts` no longer mirrors the bit-count-overflow defect** —
it was fixed in the same change as the firmware fix, and the mirror was updated with it.
Older guidance (in this file and in the design spec) said never to "fix" that mirror; that
instruction was correct only while the firmware was actually broken, and is now inverted.
Do not reintroduce the wrapped-`bits` behaviour into the mirror.

### 2. Plan 4b — done. Read this before touching provisioning.

Plan 4b replaced the compile-time `WIFI_SSID`/`WIFI_PASS`/`WEBADF_PAIRING_CODE` defines
with an AP-mode captive portal. **`WEBADF_HOST` stays compile-time, deliberately** — it
changes only if the deployment itself moves, and making it portal-editable would let anyone
who reaches the AP point a board at a server of their own choosing, which is a real attack
surface nobody needs.

**How it works:** a board with no stored credentials, or one that fails to associate three
times in a row, raises a WPA2 access point named `wifi-floppy-XXXX` (the board's last two
MAC octets). Joining it and opening any page serves a config form asking for SSID, password
and a webadf pairing code. Credentials are verified before anything is written to flash: the
AP drops, the board attempts association with what was typed, and only success triggers a
flash write — on failure the AP comes back with the reason, distinguishing a wrong password
from a network that was not found. Storage is `config_store`, a dedicated CRC-protected
flash sector below `token_store`'s; erasing it also erases the device token, since re-pairing
always issues a new one. A rejected pairing code, a revoked token, or a device deleted in the
web UI all now return the board to the portal rather than requiring a reflash — see
`docs/decisions/2026-08-31-device-portal-rulings.md`'s "Ruling 8" section for how that last
behaviour was added, and for a real fleet-wide regression it introduced and was then
corrected to avoid.

**The portal is not a one-way door.** If the board still has a usable configuration in flash
(it got there by failing to associate three times, not by a rejected pairing code), the AP
comes down after **five minutes with no client traffic at all** and the stored credentials
are re-tried; if those fail their three attempts again, the AP comes back, and so on. That
is what stops a power cut which drops the router and the board together — board boots first,
burns 45 s of attempts while the router is still starting — from parking a board in AP mode
until someone turns up with a phone. The window is inactivity, not a wall clock: any DHCP,
DNS or HTTP packet restarts it, and it is never even evaluated while an HTTP connection is
open, so nobody filling in the form is cut off. With nothing stored to re-try, the wait is
indefinite by design. Constant is `PORTAL_IDLE_TIMEOUT_MS` in `src/portal_net.h`.

**Two spec sections were corrected in place** (not just amended in the delivered-section
addendum) by the final pre-merge review: **§2**, because `main.c`'s `DC_HALTED` recovery
ejects a mounted disk before dropping to the portal, so the old absolute "a board that is
already serving a disk never drops into the portal" was false — §2 now states the rule as
"never *spontaneously*, with one deliberate ejecting exception" and names it; and **D-4b-1**,
for the bounded wait above. §2 is the invariant plan 5 will be read against, so read it
there, not here.

**New build prerequisite:** `PORTAL_AP_PASSWORD` (the provisioning AP's WPA2 PSK) must be
set in the environment, or CMake's configure step fails by design — an empty PSK cannot be
reported back to a console-less board at runtime, so it is refused at build time instead.
The full build incantation is now:

```bash
export PATH="/Applications/ArmGNUToolchain/15.3.rel1/arm-none-eabi/bin:$PATH"
export PORTAL_AP_PASSWORD=<your AP password>
pnpm firmware:build
```

Full detail — what shipped, what changed shape mid-plan, and what plan 5 still owes — is in
`docs/superpowers/specs/2026-08-30-device-provisioning-portal-design.md`'s "What plan 4b
delivered" section and in `docs/decisions/2026-08-31-device-portal-rulings.md`.

### 3. Plan 5 — hardware bring-up, the only piece left

Once boards arrive. **Nothing in plan 4a or plan 4b has run on real hardware** — no TLS
handshake, no SNTP sync, no floppy-bus timing, and none of the AP-mode portal's lwIP/cyw43
glue has ever been exercised outside the host suite and the cross-build. Treat every claim
about TLS, timing, the floppy bus, or the portal's radio behaviour as desk-checked and
host-tested only, not hardware-verified, until plan 5 says otherwise.

**SUPERSEDED 2026-09-10 -- READ 3y FIRST.** A rev A2 board has now provisioned itself,
registered with production and run the poll loop. Every bullet below except the floppy-bus
and Android ones is ANSWERED there, and answering them took three fixes (an lwIP timeout-
pool panic, an unparseable root CA bundle, and the logger's own two in 3x). The list is
kept as written because it is what the bullets were before the board ran, and because 3y's
answers only mean something against it. Specifically open, carried forward verbatim from
plan 4b's ledger:

- Whether `netif_default` is really restored to STA (not left NULL) after the provisioning
  AP tears down, and TLS to webadf actually succeeds afterward — the entire point of a
  Critical fix in plan 4b that has never been run.
- Whether the confirmation page physically leaves the radio before AP teardown.
- STA DHCP lease acquisition/renewal after the AP netif has been removed.
- Real phone captive-portal behaviour against the portal's 2-lease DHCP pool
  (`DHCP_POOL_SIZE`) and its 3 concurrent HTTP slots (`MAX_HTTP_CONNS`), including
  MAC-randomization retry storms and the ~30 s idle reclaim.
- Whether the iOS and Android captive-portal probe URLs actually trigger the sign-in sheet
  on real devices.

### 3b. Super-admin plane — DONE, all 6 tasks

**Branch `feat/super-admin`, complete and green: 256 vitest, 107 Playwright, `pnpm build`
clean.** Not merged to `master` yet. Rulings, deviations and mutation results are in
`docs/decisions/2026-08-31-super-admin-rulings.md`; the spec carries a "What this plan
delivered" section.

An operator-only plane at **`/admin`** — an overview of unscoped counts, a paginated user list
with a real cascade delete, and invite issue/revoke. Identity is an env-var email allowlist
(`SUPERADMIN_EMAILS`), deliberately outside the database so a database compromise cannot grant
it. There is an **Admin** entry in the app's top nav, rendered only for an allowlisted user.

**The bootstrap sequence, and it is security-relevant in this order:**

1. ~~The operator signs up and claims `sfs@enhance-it.dk`.~~ **DONE 2026-08-31** — the account
   exists (role `owner`), so the unique constraint on `user.email` protects that address
   permanently. This had to come first: `emailVerified` defaults to false and nothing enforces
   it, so an *unclaimed* allowlisted address is a prize.
2. ~~Revoke the invite codes that leaked into a session transcript.~~ **DONE 2026-08-31** —
   `M3W4V3BA` was consumed by step 1; `56DTUDMA`, `HXGMH4ZK` and `K69GXH72` were deleted.
3. ~~`vercel env add SUPERADMIN_EMAILS production` → `sfs@enhance-it.dk`, then redeploy.~~
   **DONE 2026-08-31.** The variable is set (Secret, Production only), the branch was merged
   fast-forward to `master`, and the push deployed to production —
   `webadf.vercel.app` → `webadf-eo0n3qmtc`, `target: production`. **The operator has confirmed
   `/admin` works for `sfs@enhance-it.dk` in production.** An unset variable would have denied
   everyone rather than allowing them, so this always failed closed.

`.env.local` needs `SUPERADMIN_EMAILS=admin@example.test` for local dev and e2e — a *different*
value from production, deliberately (Ruling 1). A single shared value would either put a test
account in production's allowlist or leave the e2e unable to sign in as an admin.

**Two things worth knowing before you touch it:**

- **`src/lib/superadmin.ts` is the only file that may read `SUPERADMIN_EMAILS`**, and
  `src/lib/admin-queries.ts` is the only place unscoped queries live. Every other query in this
  codebase goes through `orgFilter()`; these deliberately do not, and the quarantine is what
  makes that visible in review rather than invisible in a diff.
- **A non-admin is redirected to `/library`, never 404'd.** The response must not confirm
  `/admin` exists. That is also why the nav link is gated server-side rather than rendered for
  everyone and hidden with CSS.

### 3c. TOSEC identity scan — DONE, on `feat/tosec-scan`, not merged

Identifies stored disk images by content hash against imported TOSEC data and corrects the
catalog's filename-derived titles. Spec: `docs/superpowers/specs/2026-08-31-tosec-identity-scan-design.md`.
Plan: `docs/superpowers/plans/2026-08-31-tosec-identity-scan.md` (11 tasks + a 12th added mid-flight).

**The measured result, which is the point of the whole increment: TOSEC recognises 28 of the
operator's 62 archive disks — 45.2%.** 55,932 entries are loaded from all seven Amiga `[ADF]` sets.

**Do not quote the database's own miss rate.** The blob corpus is dominated by e2e-generated
content with convincing TOSEC-style filenames, plus 129 blobs whose bytes were never in the object
store. Over that corpus the figure is 9.7% and it means nothing. Measure against a real archive
and exclude `unreadable`.

**The misses invert the spec's own argument about what to build next** — they are Workbench,
system and utility disks (`Install3_1_4.adf`, `Locale.adf`, `WHDLoad185.adf`, `Real_Amiga_Install.ADF`),
not games. Those are OFS/FFS disks a filesystem reader *can* read. See the spec's "What this
increment delivered" before planning the disk-content reader.

**Operator runbook:**

1. Download the Amiga TOSEC DATs. The complete pack holds 4,743 files for every system; only the
   seven `[ADF]` sets can ever match an ADF. The pack ships **Logiqx XML** despite every filename
   ending `_CM`.
2. `/admin/scan` → choose files. The input takes **several DATs at once**; they import
   sequentially and one bad file is skipped rather than aborting the run.
3. **Import everything first, then press Run now ONCE.** Each import clears every blob's match
   verdict, so sweeping between imports repeats a full re-match for nothing.
4. Press **Run now** until `unchecked` reaches 0. Each pass is bounded (~240 s) and resumable;
   the nightly cron at 03:00 continues on its own.

**`CRON_SECRET` is set in Vercel production** (2026-08-31). The cron route fails closed without it.

**Two known gaps, both found by the final review's own re-review and deliberately not fixed:**

- **A permanently-failing blob makes the sweeper hot-loop forever.** Phase 2 catches a per-blob
  error, logs it and moves on — deliberately *without* stamping `match_checked_at`, because a
  match failure is usually transient and stamping would misclassify it as decided. But once every
  other blob has drained, `todo` degenerates to just that blob, and every `sweep()` — cron and Run
  now alike — retries it for the whole 240 s budget and never reaches `done: true`. Nothing is
  corrupted; it simply never finishes and hammers the database nightly. The fix, if it ever fires,
  is a bounded retry or a distinguishable `match_state = 'error'` after N attempts. Watch for a
  `tosec-sweep: match failed for blob <sha>` line repeating in the logs.
- **`recordStatus()` in `src/lib/mount.ts` resolves a disk to its game using `disks.orgId` alone**,
  not double-scoped against `games.orgId` the way `src/lib/queries.ts` is. Since the merge now
  *preserves* org-drifted disks rather than letting the cascade delete them, the population of
  such rows grows rather than shrinks. `listDevices`' defensive join still stops a foreign title
  rendering, so this is the same already-tolerated class as the recorded "3 leftover devices",
  not a new leak — but it is worth a hardening pass.

**Things that will bite you here:**

- **NEVER re-derive `games.id` or `disks.id`.** `disks.id` descends from `games.id`, and
  `devices.desiredDiskId` is plain text with no foreign key that `readDesired` joins on. Re-keying
  makes that join return nothing, and in this protocol "no disk desired" **is eject** — a metadata
  scan would silently eject disks from real hardware, which disk-change spec §1 rule 1 forbids.
  Duplicates are merged on `(sortTitle, year)` instead, and `e2e/tosec-scan.spec.ts` has a test
  whose whole job is to catch a regression here.
- **Never clear a blob's hashes.** Both match resets touch only `match_checked_at`/`match_state`/
  `tosec_entry_id`. Hashing means re-reading every blob out of the object store; a content hash
  never changes.
- **`applyMatch` must run before the blob is stamped**, not after. Stamping first and failing
  leaves a blob permanently marked matched with the catalog never rewritten, and the sweeper's
  cursor never revisits it.
- **A human-edited game is never retitled *or merged away*.** `MACHINE_SOURCES` is `['filename',
  'tosec']`; anything else — including `NULL` — is protected, and two protected duplicates abort
  the merge rather than choosing between two human decisions.
- **`seedDisk()` must set `metadataSource: 'filename'`** to mirror real ingest. It once did not,
  and the resulting NULL is a row shape the app never produces, which silently made every
  TOSEC correction impossible in tests.
- **`stableId('tosec', setName, romName)` collides across tests reusing a set name.** That
  silently dropped one test's fixture via `onConflictDoNothing`. Give each test a distinct set name.
- **4 of 221 Amiga DATs contain duplicate rom names** (`Games - SPS` has 672 in 6,016), so the
  importer dedupes by id before upserting. Without it Postgres aborts the whole import.
- **Running the e2e suite globally invalidates the scan state.** `admin-scan.spec.ts` drives a
  real DAT through `/api/admin/tosec`, and `importDat()`'s reset is unscoped BY DESIGN (see the
  comment on that reset) -- it clears `match_checked_at`/`match_state`/`tosec_entry_id` on every
  blob with a verdict, not just the ones that DAT actually touches. So every suite run hands the
  whole blob corpus back to the sweeper: `unchecked` jumps from 0 to the full count, and the
  operator will see the scan "un-finishing" itself with no scan of their own having run.
  `cleanupTosec()` removes the e2e-seeded `tosec_entries` rows afterward, but it cannot restore
  the verdicts that reset threw away -- those are only recovered by pressing Run now again.

### 3d. OpenRetro enrichment — DONE, on `feat/openretro`, not merged

Enriches games with OpenRetro's publisher, developer, players, tags, chipset, prose and images,
matched by the SHA-1 the TOSEC scan already stores on every blob. Enrichment is **phase 3 of the
existing sweeper**, so it inherits the budget, cursor, cron and admin page.
Spec: `docs/superpowers/specs/2026-08-31-openretro-enrichment-design.md`.
Plan: `docs/superpowers/plans/2026-08-31-openretro-enrichment.md` (9 tasks).

**The measurement this increment exists to produce, and it is a disappointing one:**

| | disks recognised | rate |
|---|---|---|
| **TOSEC** | 28 / 61 | **45.9%** |
| **OpenRetro** | 4 / 61 | **6.6%** |

Measured exactly as TOSEC's 45% was — hash every local ADF in `adf-archive/`, look the SHA-1 up
directly. **OpenRetro knows nothing TOSEC does not**; it is a strict subset on this archive. The
4 disks are all Project-X (1992)(Team 17) and resolve to a single game. 33 disks neither knows.

**Why, and it is structural rather than bad luck.** A variant's `file_list` holds 418,539 files
across the real sync but only 19,483 are named `*.adf`; 190,425 have no extension at all, because
they are the individual files inside a WHDLoad install. OpenRetro's strength is file-level WHDLoad
content, not whole-disk ADF dumps. Only **14,850 of 175,282 distinct sha1s are ADFs**, so 92% of
the index could never match anything this app is able to store — the importer now filters to
`*.adf` for exactly that reason, which cut the table from 194,913 rows to 14,866 and the import
from 120 s to 13 s while losing no coverage.

**The lever nobody has pulled: match on TOSEC identity, not content hash.** 28 archive disks carry
a canonical TOSEC title and year, and OpenRetro holds 3,697 named games. Matching on identity
rather than digest would plausibly reach most of them instead of four. It trades exactness for a
title match, so it needs its own design and its own ambiguity rules — but it is the single change
that would make this increment pay for itself. The operator was shown the 6.6% and chose to ship
as built and record it, rather than expand scope here.

**Measured storage cost:** the one reachable game stored **7 images totalling 1,498,148 bytes
(1.43 MB)** — a 393 KB cover plus a title screen and five screenshots, averaging 214 KB each.
That is the `?size=400` resize doing its job; at full resolution the cover alone was ~1 MB.
Extrapolating, a library where OpenRetro recognised everything would cost roughly 1.5 MB per
title. The admin page shows the running total in MB so it never becomes a surprise.

**Two caveats that will mislead someone later:**

- **`openretro_images.sha1` does NOT verify the stored bytes.** It is OpenRetro's digest of the
  FULL-SIZE original, while what is stored is the `?size=400` resize — different bytes entirely.
  That inverts this codebase's usual rule, where `blobs.sha256` is re-read and re-hashed to prove
  the store holds what it claims. Here the digest is an identifier only, and anything that tries
  to "verify" an image against it will fail every row.
- **The e2e suite really does fetch from openretro.org**, despite no test asking it to. The specs
  seed their own data and never reach a third party — but `/api/admin/scan` sweeps the WHOLE live
  database, which now holds the real 3,697-entry import, so any spec that presses Run now enriches
  the real blobs and fetches their images. It is self-limiting (they are stamped afterward and
  images are never re-fetched) and it cost 7 images once. Re-importing `Amiga.sqlite` resets every
  enrichment verdict and will make it happen again.
- **The same `/api/admin/scan` sweep also runs the Demozoo match and screenshot phases, and
  the screenshot phase really does fetch from media.demozoo.org** (see 3af) — same shape as the
  OpenRetro caveat above: any e2e spec that presses Run now over the live database walks the
  Demozoo phases too, within the existing 60/hour politeness cap. 28 images were stored this
  way on 2026-09-14.

**Operator runbook:**

1. Run FS-UAE Launcher once and let it sync, producing `Amiga.sqlite`.
2. `/admin/scan` → **Import OpenRetro metadata**. One file; a full import takes ~13 s.
3. Press **Run now** until `enrich-unchecked` reaches 0. Image fetching is capped at 40 per run
   by design, so a first pass over a large library takes several runs or several nights.

**Things that will bite you here:**

- **`_type` is the STRING `"1"`/`"2"`, never the number.** A `=== 1` comparison matches 0 of
  21,440 rows. The plan's own fixture wrote numbers, so its test passed while the real file
  yielded nothing at all — the reader was only correct once it was run against `Amiga.sqlite`.
- **`game.data` is zlib-DEFLATE (`789c`), not gzip.** A gunzip-based reader throws.
- **`game.uuid` is a 16-byte BLOB; `parent_uuid` inside the JSON is a hyphenated string.**
  Without converting between them every variant silently orphans and nothing ever matches.
- **Screenshots 6-8 are `__screen6_sha1`**, with a leading double underscore. 415 games have them.
- **`?size=400` resizes server-side** (381,535 bytes versus 1,029,484). **`?width=` is silently
  ignored** and serves full size; `?w=` returns 500. Getting the name wrong costs 3x the storage.
- **The Blob store is PRIVATE.** `access: 'public'` is refused outright — "Cannot use public
  access on a private store" — and making it public to suit cover art would make every ADF in it
  publicly addressable, which is the boundary `/api/device/image` exists to enforce. Images are
  stored private and streamed by `/api/images/<sha1>`; no presigned URL ever reaches the DOM.
- **A broken `<img>` is still a visible element.** The first version of the image e2e passed
  while every single image fetch was failing. A test that asserts on an image must also assert
  the route serves the bytes.
- **`hol_url` is on the parent record** (3,634 of 3,697 entries), so a later Hall of Light
  increment gets an exact id and needs no title matching at all.
- **`metadataSource` is never written by enrichment.** It owns row IDENTITY, which is still
  TOSEC's; stamping it `openretro` would lock TOSEC out of correcting the title forever.
  `factsSource`/`proseSource` record what enrichment wrote without claiming the row.

### 3e. The e2e suite now cleans up after itself — DONE 2026-09-01, merged and live

**`e2e/global-teardown.ts`, wired into `playwright.config.ts`.** Before it, one suite run left
~70 users, orgs, games and disks in the live database permanently, and **4,600 rows had
accumulated since 2026-08-23**. A full run now leaves the database exactly as it found it.

**Backfilled once:** 4,601 test users, 66 games, 4,201 invites, 72 blobs and 72 stored objects
removed; 485 stale admin sessions cleared. The operator's account and its 5 games were verified
intact before and after. Baseline is now 2 users, 5 games, 10 disks, 10 blobs, 0 live codes.

**The security-relevant half was the invite codes, not the row count.** Registration is
invite-only — that is what bounds the ingest existence oracle (D13) — and **73 unconsumed,
unexpired codes were live**. Neither population was reachable by any cascade: 4,144 were minted
under placeholder org ids that no `auth.organization` row matches (`mintInviteCode` uses
`e2e-seed-org`, because its callers have no org yet), and 14 belonged to the kept
`admin@example.test` account, which survives on purpose so its invites survived with it. The
teardown matches on **"the org does not exist"** rather than a list of known placeholder names,
so a future helper inventing its own id is caught automatically.

**Things worth knowing:**

- **The safety boundary is the email domain and nothing else.** Every account the suite creates
  is `@example.test`; the operator's is not. **Never widen that predicate.**
- It reuses **`deleteUserCascade`** from `src/lib/admin-delete.ts` — the app's own cascade,
  already covered by `admin-delete.spec.ts` — so the teardown cannot drift from real behaviour.
- **Blobs are handled separately and deliberately**, because that cascade refuses to touch a
  global content-addressed table (26 blobs are shared across orgs, and there is a test for it).
  Only blobs *nothing* references anywhere are reclaimed; the rule is a pure tested function in
  `src/lib/blob-gc.ts`, not a SQL predicate no test can exercise. **That function is also what a
  future "blob garbage collection" increment should build on.**
- **Stored objects are removed before their rows.** A removed object with a surviving row shows
  up as `unreadable` and a human can see it; a deleted row whose object survives is invisible
  forever, because the sha is the only handle on it.
- **A test was passing only because of the leak.** `admin-guard.spec.ts`'s "paging forward"
  clicks Next and needs a second page of users; 4,600 leftover accounts guaranteed one, so the
  spec never created what it asserted on. Fixing the leak broke it. It now seeds `PER_PAGE + 5`
  rows itself. **If another spec starts failing after a clean run, suspect this shape first.**
- The one-time backfill took **32 minutes** (4,601 sequential cascades over neon-http). A normal
  teardown handles ~120 users and adds a few seconds.

### 3f. Read-only ADF filesystem reader — DONE 2026-09-01, `feat/adf-filesystem-reader`

**`src/lib/adffs/`** — a pure, read-only AmigaDOS OFS/FFS reader for 901,120-byte ADF images (62
vitest tests across 8 files), plus `/disks/[id]/files` (a Browse link on each disk row) and
`GET /api/disks/[id]/files/[block]` to serve one file out of a disk. `archive.test.ts` runs the
reader over the operator's real 61-disk `adf-archive/` and asserts the measured result exactly.

**The measured result, which is the point of the increment: 49 of 61 disks readable (80.3%),
against TOSEC's 45.9% and OpenRetro's 6.6%.** 25 OFS, 24 FFS, 6 INTL, 0 DIRC; 2,430 files in 427
directories, max depth 4, zero cycles. The reader and the catalog are complementary rather than
redundant — `Install3_1_4.adf`, `Workbench31 - wbench31.adf` and the `BestWB` disks are all TOSEC
misses with a perfectly readable filesystem and a self-describing volume name, while the 12
failures are games and demos with custom bootblocks, which is the expected shape.

**Two traps, so nobody re-litigates them:**

- **The root-block checksum is what rejects Project-X.** All four Project-X disks have
  `T_HEADER` at offset 0 and `ST_ROOT` at offset 508 on a disk with no filesystem at all — block
  880 is the middle of the game's data — and store `0x31313131` (ASCII `"1111"`) where the
  checksum belongs. Structural checks alone would report a filesystem with a blank volume name on
  a cracked game. Validity is DOS signature AND root type AND secondary type AND root checksum
  correct — drop the last clause and Project-X passes.
- **The boot-block checksum must NEVER gate validity.** Only 19 of the 49 disks with a sound
  filesystem have a valid one; enforcing it would discard 61% of exactly what this reader exists
  to read. Non-bootable data disks and disks with custom boot code routinely fail it, so the
  reader classifies OFS/FFS/INTL/DIRC from the boot block without ever checking its checksum.

**Worth a cross-reference:** `disks.tosecName` holds the UPLOADED filename until the identity
scan runs and overwrites it with the canonical one (see 3d and the "Show each disk's real
filename" backlog entry below) — the `/disks/[id]/files` page shows it as the disk's title, so a
reader of that page may reasonably wonder why a Workbench disk is labelled with someone's upload.

**Read-only by decision, not by omission.** Writing needs bitmap and hash-chain maintenance this
reader deliberately skips; the write increment is already in the backlog with its constraints
recorded, including that an edited disk deliberately has no TOSEC identity.

### 3g. User-defined collections — DONE 2026-09-01, merged to `master` and live

Two per-tenant tables (`collections`, `collection_games`), six API routes, and a rail on
`/library` beside the existing grid — cards drag into a collection, collections drag into
order, and games drag into order inside one. **Migration 0011 is applied to the live
database.** Spec: `docs/superpowers/specs/2026-09-01-collections-design.md`. Plan:
`docs/superpowers/plans/2026-09-01-collections.md`.

**`mergeDuplicates` now repoints `collection_games`, delete-then-update, and that is the
point of the increment.** `src/lib/tosec-apply.ts` DELETES `games` rows when a TOSEC scan
collapses two titles into one; `collection_games.game_id` cascades, so an unrepointed
membership row is destroyed silently, and a collection is the one thing in this app nobody
can regenerate. **`collection_games` is now the SECOND table whose game id has to join that
batch** — `devices.desiredGameId`/`mountedGameId` were the first — so the pattern, not the
table, is what to carry forward: **anything new holding a `games.id` belongs in that
statement list, and it is the first place to look, not an afterthought.** The DELETE must
precede the UPDATE: a collection holding both the survivor and the absorbed game makes a bare
repoint violate the composite primary key, and because `db.batch()` is atomic that aborts the
whole merge and the sweeper retries it on every pass forever.

**`collection_games.gameId` cascades DELIBERATELY, and that is the opposite of the
`disks.gameId` ruling.** Losing a collection entry when its game is genuinely gone is correct.
Losing a *disk* is not: `readDesired` joins on `devices.desiredDiskId`, and a disk that
vanishes is indistinguishable from an eject. The cascade here is a safety net under the
repointing above, not a substitute for it — within one batch the UPDATE runs first and the
cascade finds nothing left.

**A reorder rejects unknown ids, duplicates AND omissions** (`src/lib/collection-order.ts`,
proven in vitest). That is what makes it safe for the endpoint to accept a whole
client-supplied list: a reorder can never change membership, only its order.

**`dnd-kit` is this repo's first drag-and-drop dependency** (`@dnd-kit/core`, `/sortable`,
`/utilities`). One `DndContext` in `src/components/collections/collection-provider.tsx` wraps
both the rail and the grid, because a card is dragged from one to the other and two contexts
cannot see each other's draggables.

**Three things about that dependency were found only by driving a real browser, and all three
are invisible to vitest and to `pnpm build`:**

- **An `<a href>` is natively draggable, and dropping a link on the page makes Chrome navigate
  to it.** Pressing a card and moving started the browser's own link drag *alongside*
  dnd-kit's, and filing a game took the person out of the library and onto that game's page.
  Every card carries `draggable={false}`. Note this contradicts D-4-6's aside that native
  HTML5 drag would have sufficed for adding alone: native drag is not neutral here, it is an
  active adversary.
- **dnd-kit `stopPropagation`s the click that ends a drag, but never `preventDefault`s it.**
  Its `PointerSensor` installs a document-level capture listener on activation, so React's
  delegated `onClick` — and therefore `next/link`'s own handler — never runs at all, while the
  browser still follows the href. **An `onClick` on the card cannot fix this and neither can
  `next/link`;** the fix has to be another document-level capture listener, which is what
  `collection-provider.tsx` installs (armed on drag start, disarmed a task after drag end or
  cancel, so it never eats an unrelated click).
- **`DndContext` needs an explicit `id`.** Without one, dnd-kit derives its hidden
  description element's id from a MODULE-LEVEL counter that lives as long as the server
  process, so the server rendered `aria-describedby="DndDescribedBy-10"` while a fresh client
  started at 0 — a React hydration mismatch on every `/library` load.

**Smaller rulings, so nobody re-litigates them:**

- **The two membership statements in `mergeDuplicates` are deliberately NOT org-scoped.**
  `collection_games` has no `org_id` (D-4-5), so they match on `game_id` alone. Safe because
  `mergeDuplicates` picks its duplicates within one org and `addGameToCollection` refuses to
  file another org's game. Mirrors the `disks` repoint in the same loop, for the same reason.
- **`?collection=` is resolved against `listCollections(orgId)` before it reaches
  `listGames`,** which trusts its caller entirely — `collection_games` has no `org_id` to
  scope on. An unknown or another tenant's id falls back to the unfiltered library and never
  404s: a stale link should not break the page.
- **The collections delete in `deleteUserCascade` sits in the `orgIds` loop, not
  `soleOrgIds`,** so deleting one member destroys a co-member's collections. That matches the
  existing treatment of games, disks and devices; it is flagged only because collections
  cannot be regenerated.
- **Narrow concurrency window in the merge:** a user adding the survivor to a collection
  between the DELETE's snapshot and the UPDATE would trip the primary key and abort one sweep
  pass. It **self-heals** on the next pass, so it is not the forever-loop D-4-1 warns about.
- The `inArray(col, db.select())` subquery form was hand-verified against the live neon-http
  driver, standalone and inside a `db.batch()`.
- `PATCH /api/collections/order` was live-verified to reach the static `order/route.ts` rather
  than being read by `[id]/route.ts` as a rename of a collection named "order".

**Suite at merge:** 408 vitest, `pnpm build` clean, lint at the pre-existing 3-error baseline,
**154 Playwright passed (19.6 min)** — the whole suite, not just the new file. **Merged to
`master` and pushed to production 2026-09-01.**

**e2e:** `e2e/collections.spec.ts`, 10 tests, including both halves of the merge hazard (both
games in one collection; only the absorbed one), the three reorder rejections with membership
asserted unchanged after each, and a real pointer-driven drag. **Every fixture creates its
collections under a real signed-up org** — a collection filed under a placeholder org id would
be unreachable by both the spec's cleanup and `global-teardown`, which is the shape that let
4,144 invite codes accumulate.

### 3h. Typeahead search — DONE 2026-09-02, merged to `master` and live

A Spotlight-style pill in both shells' headers. Typing finds a title by any fragment of its
name, publisher, genre or description, or a collection by name, and the keyboard takes you
there. One org-scoped `GET /api/search` returning two groups; **search navigates, it never
filters the library grid.** Spec:
`docs/superpowers/specs/2026-09-02-typeahead-search-design.md`. Plan:
`docs/superpowers/plans/2026-09-02-typeahead-search.md`.

**`disks.orgId` can diverge from its game's org, so a join on `gameId` alone is not scoped**
(D-5-5). Nothing in the schema prevents the drift; only the write path keeps it true. Search
is now the **third** place that rule is load-bearing — `listGames` and `withDerived` were the
first two — so **the rule is the point, not the site: any new join to `disks` carries
`eq(disks.orgId, orgId)` alongside the `gameId` predicate.** Get it wrong here and the query
still returns the right org's games, with another tenant's disk counted into them. That is
the one mistake in this increment that fails silently, and it is why `e2e/search.spec.ts`
ends on a drifted-disk test that asserts `diskCount: 0` rather than a count of a disk that
now claims to belong elsewhere.

**Ranking is done in SQL, not in TypeScript, and that is a deliberate deviation from spec
§9.** `ORDER BY (CASE WHEN title ILIKE … THEN 0 ELSE 1 END), sort_title, id`. Ranking in JS
would mean fetching N candidates ordered by `sortTitle` and re-sorting them in the client —
which lets the `LIMIT` truncate away the very name-match that should have ranked first. The
SQL form is correct at any size. The trailing `id` is not decoration: a non-unique `ORDER BY`
paired with a `LIMIT` has already produced two bugs in this codebase.

**The endpoint is not an existence oracle.** There is no 404 and no status that distinguishes
"you have no such title" from "that title belongs to someone else" — both are an empty array
with a `200` (D-5-6). `/api/ingest/check` is a deliberate GLOBAL oracle, but D13 covers
**digests**; titles are not digests and no equivalent decision covers them.

**`q` is not lowercased** — the second deliberate deviation, from §4. `ILIKE` is already
case-insensitive, so lowercasing changes no result and only invites the next reader to think
matching is case-sensitive somewhere. Trim, collapse whitespace, cap, escape the LIKE
metacharacters (`\`, `%`, `_`) — no case change. A lone `%` therefore matches nothing rather
than the caller's whole library, which is its own e2e test.

**`pg_trgm` is installed by migration 0012, and honestly: it buys nothing at current scale.**
At 9 games Postgres will choose a sequential scan regardless and it will be instant. It ships
now so that adding it later is not a migration run *during* a performance problem. **The
migration is committed but NOT YET APPLIED to the live database** — see the checkpoint note
below before merging.

**Debounce alone is not enough; the abort is what stops a stale result winning.** 150 ms of
debounce still leaves a fast typist with several requests in flight, and they resolve in
arrival order, not in the order they were sent. `search-box.tsx` aborts the previous request
on every keystroke **and** compares each landing response against `currentQueryRef` before
painting it, because aborting is not instantaneous and an older query's answer can still
arrive after a newer one starts. Both guards, not either.

**Smaller rulings, so nobody re-litigates them:**

- **`search-box.tsx` deliberately does NOT import from `@/lib/search`.** That module reaches
  `@/db`; this is a client component, and the import would drag the database into the browser
  bundle. The two result shapes are redeclared and kept in sync by hand.
- **`EMPTY_RESULTS` is frozen two levels deep**, not allocated fresh. It is shared across
  every empty-query call for the life of a warm lambda, so an unfrozen shared object would
  let one future `results.titles.push(...)` corrupt every org's "no results" response.
- **The empty-state line is gated on a completed response for the current query**, not on
  "results are empty". Without that gate `search-empty` renders on the very next React commit
  — before the debounce has even elapsed, let alone before a request is made — so it flashes
  on every search and, worse, **a completely broken `/api/search` would still render it**, and
  a test asserting only that the line appears would pass having proven nothing.
- **`/` focuses the box UNLESS focus is already inside an input, textarea or contenteditable.**
  Otherwise it steals the key from the collection rename and create-collection fields on
  `/library`. There is a test for it.
- **Every path that dismisses the panel funnels through one `reset()`.** Missing the abort on
  even one of them leaves a stale request free to land later and repopulate a panel the user
  believes is closed — `router.push` does not unmount `SearchBox`, which lives in the layout.
- **`games.description` is matched but never advertised.** It is written only for blobs
  OpenRetro recognises. It costs nothing in the `or(...)` and improves on its own as
  enrichment lands.
- **`collection_games` has no `org_id` by design (D-4-5).** The `gameCount` subquery is
  correlated on a `collections.id` that has already passed through `orgFilter()`, so it can
  never be keyed on a collection this caller does not own. `listCollections` scopes the same
  subquery the same way.

**The e2e tests were hardened after a review, and one of them was asserting something
impossible.** Four passed while proving nothing: the ranking test's attribute-match fixture
sorted second alphabetically anyway, so deleting the ranking clause entirely would not have
failed it (it is now `Apidya`, which sorts first); the empty-state test asserted a line that
rendered before any request was made, so a completely broken `/api/search` would have
satisfied it; and `contrast.spec.ts`'s `probe()` skipped translucent layers, measuring the
PLAIN panel instead of the highlighted row — a higher, wrong ratio for exactly the row a bug
is most likely to ship on, since highlight defaults to index 0.

**The fourth is the one worth reading before you touch that test.** The out-of-order test
raced nothing (two `fill()`s inside the 150 ms debounce cleared the first timer before it
fired), and when that was corrected it still could not pass — because **the abort makes a
stale response undeliverable, so `waitForResponse` on the superseded URL can never fire.**
Once the page aborts, Chromium emits `requestfailed` with `net::ERR_ABORTED` and **never a
`response` event**; `route.fulfill()` still resolves, but it resolves into a dead request.
That is the guard working, not a flake. **So `currentQueryRef` — the belt-and-braces guard
behind the abort — is not reachable from an e2e test at all**, and pretending otherwise is
what cost a 30-second timeout. The test now asserts the abort *directly*, on its failure
reason, raced against the response so that removing the `AbortController` fails in 8 s with
`responded:200` rather than hanging. **Verified by mutation: with the abort deleted, the test
fails.**

**The pattern, so it need not be rediscovered:** a typeahead test that does not force the race
window open with `waitForRequest` is not testing the race; a fixture that would satisfy the
assertion for the wrong reason is not a fixture; and an assertion nobody has watched fail is
not yet a test.

**Suite at merge:** 418 vitest, `pnpm build` clean, lint at the pre-existing 3-error baseline,
**170 Playwright passed (23.7 min)** — the whole suite, not just the new file. **Migration 0012
is applied to the live database.** **Merged to `master` and pushed to production 2026-09-02.**

**e2e:** `e2e/search.spec.ts`, 11 tests — the middle-of-string fragment that is the whole point
of D-5-2, ranking, both keyboard paths, the abort, the empty state, cross-tenant, the lone `%`,
and the drifted disk. `e2e/contrast.spec.ts` gained a twelfth for the highlighted row.

### 3i. Shell polish — DONE 2026-09-02, merged to `master` and live

Four operator requests. **The "/" search shortcut already worked** — it focuses without typing
a slash into the box it opens. What was missing was any sign of it on screen and any test that
it focused at all: only the negative case (not hijacking another input) was covered, so it
could have been broken outright with a green suite. There is now a `/` badge in the pill
(`sm:`-only — it advertises a key, and a phone has none) and two tests.

**Both navs are centred on the VIEWPORT, and getting there took three attempts, all measured.**
`mx-auto` centres only within the space its siblings leave over, so the wider right-hand group
pushed the pill left by a different amount in each shell. A `1fr/auto/1fr` grid centred it
exactly but forced equal side columns, wrapping "Back to library". Absolute centring collided
with the search box by 15px in the admin shell. What shipped is absolute centring **plus a
32px narrower search pill**, measuring 0.0px off centre in both shells with equal vertical
centres. The admin email is capped and truncated — a long real address would have broken that
header at any width.

**The file tree's zebra wash is WHITE, not grey, and that is not a style choice.** Its metadata
columns use `--muted-2`; darkening alternate rows by even 0.03 alpha drops `--faint` to 4.49:1,
under WCAG AA. Washing lighter reads as the same alternation while raising `--muted-2` to
5.37:1. **Striping also required flattening the tree into its visible rows first** — striping
per level puts two same-shaded rows side by side at every expanded directory boundary.

**Navigation now shows a bar and dims the page**, because Next's docs name the symptom exactly:
a dynamic route without `loading.tsx` blocks on the server response before rendering, so the app
"appears unresponsive" — which was every route here. **Each `<Link>` reports through
`useLinkStatus()` rather than a global click listener**, because `/library` already runs one for
dnd-kit and a second on the same drag handles is a production-only bug in waiting; the reporter
renders `null`, so it adds no DOM and cannot shift a layout. The 150ms delay before anything
appears is a CSS `transition-delay`, not a timer — a timer meant setting state from an effect,
which this repo's React 19 lint rules reject.

### 3j. Mobile responsive — DONE 2026-09-02, merged to `master` and live

The app rendered on a phone and could not be used on one: **four responsive utilities existed in
our own code**, and everything else was written at one width. Spec:
`docs/superpowers/specs/2026-09-02-mobile-responsive-design.md`, whose §8 records the six places
that spec was wrong and was corrected during implementation.

**`playwright.config.ts` now has two projects, and that is the load-bearing part.** Until now
every spec ran at Playwright's default 1280×720 because no viewport was ever configured, so the
responsive rules had no test that could fail. `desktop` deliberately sets NO viewport so it keeps
inheriting that default; `mobile` is pinned to 390×844 with `hasTouch` and matches only
`e2e/mobile.spec.ts`.

**Every rule is written as the mobile value unprefixed with `sm:`/`md:` restoring the desktop
value, never the reverse.** A regression at 1280 is the signal that a rule was written backwards.
**No existing spec was edited** — that was the agreed tripwire and it never fired. The
mobile-only groupings use **`sm:contents`**, so above the breakpoint the wrapper generates no box
and the desktop row lays out exactly as before rather than being re-derived.

**Touch drag is where the real hazard was.** `PointerSensor` keys on `pointerdown` with **no
`pointerType` check**, so adding a `TouchSensor` beside it double-activates on a phone. It is
**replaced** by `MouseSensor` at the same 8px distance, with touch getting
`delay: 250, tolerance: 8` (`tolerance` is required on dnd-kit's delay form). **The delay is on
the touch path ONLY** — `collections.spec.ts` moves immediately without holding, so a delay on
the mouse path breaks every drag test.

**`touch-action: none` stays on the rail grip and is deliberately absent from the grid cards.**
`AbstractPointerSensor.handleMove` suppresses scrolling only via
`if (event.cancelable) event.preventDefault()`; once a browser commits a gesture to a scroll its
`touchmove` stops being cancelable, so the grip needs it to guarantee the first post-hold move is
still cancelable. On the cards, whose listeners cover the whole card, `none` would kill scrolling
of the entire library — the 250ms/8px hold separates the gestures instead.

**The nav bar's backdrop is NOT a glass token.** Those are white surfaces for dark text; the
pill's labels are the light `--on-dark` ramp, and the bar sits at the bottom of the viewport
where the fixed gradient has run to `#eef1f2` — white glass there leaves the labels near 1.5:1.
`--nav-scrim` and `--nav-scrim-hairline` carry the dark band down with the bar.

**The file tree was the worst break in the app:** fixed columns totalling more than the card was
wide, so the name column computed **negative** at depth 0 and Download was clipped away entirely.
Two lines below `sm`, and deliberately no horizontal scroll — Download is the row's only action.
**The directory toggle must stay the only `<button>` in a row** (`adf-browser.spec.ts` scopes
`getByRole('button')` to it).

**Verified, and its limit:** the touch test is **mutation-proven** — reverting the touch path to
a distance-only constraint makes the card pick up instead of the page scrolling, and the test
fails on it. **Nothing has run on a real phone.** Emulated touch is not a finger and `hover:` has
no analogue on one.

### 3k. The game page's images now reserve their space — DONE 2026-09-03

Reported by the operator as "clicking a title shifts the layout". Measured on production with
a `layout-shift` PerformanceObserver rather than guessed: **CLS 0.0063 over two entries**, the
sources all being the screenshot strip sliding sideways (x 250→410, 410→565, 581→737) as each
thumbnail decoded.

**Two defects, one cause: `<img>` elements with no declared dimensions.** The cover was
`h-auto`, so it reserved ZERO height until the bytes arrived and then shoved the whole facts
card down ~275px — the big jump. The screenshots were `w-auto`, so each occupied nothing until
it decoded and then pushed its neighbours right.

**Nothing in the schema records image dimensions.** `openretro_images` has sha1, kind, size and
source, no width/height, so the browser cannot be told the true aspect ratio and has to be
given a reserved one: the cover is `aspect-[4/5]` (a measured cover is 400×509 = 0.786 against
the box's 0.8), the screenshots are `w-[168px]` (naturals 472–500 × 400, ratios 1.18–1.25, so
1.27 contains the widest without cropping). `object-contain` on both, so a disagreeing image
letterboxes by a few pixels instead of cropping or moving the layout.

**The library grid never had this bug**, because `cover.tsx` has always painted into a fixed
`aspectRatio: '1.23 / 1'` box. The detail page was the one surface that did not follow that
pattern — which is the rule to carry forward: **an image in this app goes in a box whose size
is known before the bytes are.**

**If exactness ever matters more than a reserved ratio**, the fix is width/height columns on
`openretro_images` plus a backfill, not a bigger guess. Deliberately not done as part of a
layout fix.

Proven by mutation: reverting to the old markup makes the reserved cover box report a height of
**0** before load, and `e2e/openretro.spec.ts`'s "the images reserve their space" test fails on
it. That test holds every `/api/images/**` response and asserts the boxes are already full-size
— note it must `goto` with `waitUntil: 'domcontentloaded'`, since the default waits for the very
images it is holding.

### 3l. Unified breadcrumb — DONE 2026-09-03

One clickable trail above the title, replacing two conventions that were never navigation:
`eyebrow` as a plain string, which nine pages filled in six mutually inconsistent ways, and a
hand-written back link in the `actions` slot, already spelled two different ways and about to
invent a third.

**`PageHeader`'s `eyebrow` is now `string | Crumb[]`** — the seam the backlog identified. A
plain label still renders exactly as before, so the seven top-level pages are untouched; the two
drill-down pages pass a trail. `src/components/shell/breadcrumb.tsx`.

**The trail carries ancestors only; the `<h1>` is the current page.** Repeating a title at
12.5px directly above the same words at 34px reads as a rendering bug. The one exception is a
crumb that says WHICH of something you are looking at — "Disk 2" — where the heading is showing
a different fact entirely (the volume's name).

- `/games/[id]`: `Library`
- `/disks/[id]/files`: `Library / <the entry's title> / Disk N`

**The root is hardcoded "Library", by the operator's ruling, and that is the collection
decision.** `?collection=<id>` is a real second axis on `/library`, but a game can be in many
collections and `collection_games` is many-to-many by design, so the trail **cannot be derived**
from a game id — carrying it would mean threading a `?from=` param through every link. So a
person who opened a title from inside a collection returns to the whole library, and the trail
says so honestly instead of guessing at one of the collections that title belongs to. There is a
test that opens a title from inside a collection and asserts the trail neither names it nor
navigates to it.

**The `kind` segment was considered and deliberately left out.** `game-kind.ts` derives it, but
it is `null` for the ~54% of the archive TOSEC does not recognise, it is not somewhere you can
navigate, and `getGameDetail` does not carry it — it would cost an extra query per render to
show a word that is usually absent.

**The middle crumb is named for the entry, never typed as "Game".** That rule came from the back
link this replaced, and it is kept rather than rediscovered: `games` is the table's vocabulary,
and it is simply wrong on a Workbench or utility disk, which is most of what the file browser is
for.

**One existing spec was edited, deliberately.** `adf-browser.spec.ts` located the back link by
regex — `getByRole('link', { name: /^←/ })` — so a grep for the literal text missed it and the
suite caught what the grep did not. The affordance moved, so its four guarantees moved with it
onto the trail rather than being deleted: there is a way back, it is named for the destination,
it navigates there, and that page's heading is the title.

**Suite:** 418 vitest, **181 Playwright passed (24.9 min)**, build clean, lint at the 3-error
baseline.

### 3m. Editing a title by hand — DONE 2026-09-03

`PATCH /api/games/[id]` and `POST /api/games/[id]/reset`, with an editor on the game page. Spec:
`docs/superpowers/specs/2026-09-03-edit-title-details.md`. Two operator rulings shaped it:
**authority is per GROUP, not per row**, and **an edit is reversible**.

**The mechanism already existed; this is the UI that uses it.** `MACHINE_SOURCES` gates every
sweep write, so stamping a source column `'human'` makes that group immune. Three groups:
**identity** (`title` + derived `sortTitle`, `year`, `publisher` → `metadataSource`), **facts**
(`developer`, `players`, `genre`, `chipset` → `factsSource`), **prose** (`description`,
`history` → `proseSource`). **An edit stamps only the groups it actually changed** — saving an
untouched form stamps nothing, and there is a test for that, because otherwise merely opening
the editor would freeze a row forever.

**THE TRAP, and it was measured against live data before a line was written.** `metadata_source`
is never NULL (`'filename'` at ingest), so NULL there really does mean a human. But
**`facts_source` and `prose_source` were NULL on 7 of the 9 live games**, where NULL means
*never written*. The obvious guard — `inArray(factsSource, MACHINE_SOURCES)` — would have
**excluded every never-enriched row and silently stopped OpenRetro enriching ~78% of the
archive**. Their guard is `IS NULL OR IN MACHINE_SOURCES`; see `machineOwned()` in
`openretro-apply.ts`. **The "including NULL" rule in `tosec-apply`'s comment is correct for
`metadataSource` and inverted for the other two.**

**`applyEnrichment` is now three statements, not one.** It guarded everything on
`metadataSource`, which made the per-group columns decorative — a typo fix in a TITLE froze that
game's facts and prose too. `publisher` stays guarded on `metadataSource` even though OpenRetro
writes it: it is TOSEC's column first, and a person correcting it means it.

**Two bugs this increment introduced and then fixed, both found by looking at the page:**
- A hand-written description was saved, stamped, protected — **and never rendered**, because
  `GameFacts` gated on `=== 'openretro'` and recognised no other author.
- Fixing that made the page print "Metadata and images from OpenRetro" under a sentence a person
  typed. **The attribution is now conditional on something actually coming from them**, which is
  the whole point of having it.

**Reset restores, it does not merely release.** It reads this game's own matched entry
(`blobs.tosecEntryId` / `openretroEntryId`) and writes the values back, because a control saying
"use scanned data" must not mean "your mistake stays until some future sweep". **`applyMatch` is
deliberately not reused** — it applies across every tenant holding those bytes and can MERGE
games, far more than undoing one edit asked for. Identity resets to `'tosec'`/`'filename'`, never
NULL, which in that column would leave the row frozen.

**Editing a title writes `sortTitle` too** (via `makeSortTitle`, so human rows sort like machine
ones). It also makes that row permanently the merge survivor, and two human-edited rows in one
duplicate set never merge. That is correct, and the UI does not imply otherwise.

**Suite:** 432 vitest, **189 Playwright passed (25.9 min)**, build clean, lint at the 3-error
baseline.

### 3n. Creating a blank ADF — DONE 2026-09-03

`POST /api/disks/create` and `PATCH /api/disks/[id]/volume-name`, with a **Create ADF** button
and an FFS/OFS selector on `/library`. Operator's rulings: **the disk is real the moment you
press the button** (no draft card), and **FFS by default, OFS selectable**.

**This is the FIRST WRITE PATH in `src/lib/adffs`.** `formatVolume()` writes boot, root and --
the part that never existed -- the **bitmap**. `index.ts` used to say the module does not
maintain bitmaps; that is now true of the READER only.

**THE VERIFICATION IS THE INTERESTING PART, because unit tests structurally cannot do it.**
The reader ignores the bitmap, so a disk with an exactly INVERTED bitmap round-trips through
`readVolume` perfectly and corrupts only when a real Amiga writes to it and believes an
occupied block is free. The code that would catch that bug is the code under test.
`pnpm adffs:verify` (`scripts/adffs-verify.ts`) is the second opinion, mirroring what
`adfmfm:diff` does with Greaseweazle: it hands a disk to amitools' **xdftool**. The decisive
check is not that xdftool READS our disk — **it is that xdftool WRITES a file into one**, which
means it allocated a block out of our bitmap and believed it, and that our reader still reads
the result. Ten checks across OFS and FFS. **Not in `pnpm test`: xdftool is not a dependency
and is not in CI.** Run it by hand after touching `format.ts`.

**A by-product worth knowing: our reader had never been tested against anything but its own
fixtures**, and it reads amitools' disks correctly — names, filesystems, files and directories,
zero warnings.

**Two things xdftool does that were deliberately NOT copied:** it writes `"DOS"` into the root
block's `next_hash` field, which is meaningless on a root block, and it stamps dates in local
time. Ours leaves the field zero and stores UTC.

**A rename rewrites the disk, and every consequence follows from content addressing:** new
bytes, new sha-256, a NEW blob, and `disks.sha256` repointed. **`disks.id` never changes** —
`readDesired` joins on `devices.desiredDiskId`, and a re-keyed disk makes that join return
nothing, which in this protocol IS an eject. The old blob is never deleted; other tenants may
still be entitled to those exact bytes. `setVolumeName` patches the root block rather than
re-formatting, because re-formatting to change a name would erase every file on the disk.

**A bug found and fixed during implementation:** the first version repointed any device whose
desired OR mounted sha matched. That is wrong — a device whose MOUNTED sha is the old one but
whose desired sha is something else has already been told to change to a different disk, and
repointing would silently redirect it. It is `desired` only, and it bumps `desiredVersion`,
which is what the long poll is gated on.

**`games.authored` is a real column (migration 0013, applied), not an inference.**
`metadataSource: 'human'` is true of ANY hand-edited title including a real uploaded game, and
renaming one of those from a card would rewrite a game's volume — with no answer to "which
disk?" on a multi-disk title. The flag also serves the backlog's requirement that the TOSEC
coverage rate exclude user-made disks, or the rate falls every time the operator makes one and
reports their own work as a gap. **That exclusion shipped 2026-09-04** — see 3q.

**The inline rename field sits INSIDE the card's `<a href>`**, which is also a dnd-kit
draggable, and is safe for the same reason the collection remove button is: every pointer event
is stopped before it reaches the anchor or the drag listeners.

**NOT in this increment: adding, editing or deleting FILES.** That needs allocation from the
bitmap, hash-chain insert and relink on delete, OFS data-block headers and extension blocks. It
was split off deliberately — creating a blank disk is where the bitmap work lands and is the
smallest thing that has to be exactly right.

**Suite:** 444 vitest, **195 Playwright passed (25.8 min)**, build clean, lint at the 3-error
baseline.

### 3o. Deleting a title or a disk — DONE 2026-09-04

`DELETE /api/games/[id]` and `DELETE /api/disks/[id]`, behind a confirmation dialog. Operator's
rulings: **the whole title from a library card, plus per-disk on the game page**, and **eject
first, then delete** rather than refusing while mounted.

**THE BLOB IS NEVER DELETED.** It is global and content-addressed, and other tenants may hold
the same bytes — destroying the object would break their library. What goes is this org's
**entitlement**, which is what makes the blob reclaimable by `blob-gc.ts` later.

**And the entitlement only goes when nothing else needs it.** The same image can back two disks
in one library — a duplicate upload is ordinary — and dropping the claim on the first delete
would break the survivor's download AND its device fetch, because the entitlement IS the
boundary those paths check. There is a test for exactly that.

**The eject is deliberate, not incidental, and this is the subtle part.** `disks.gameId`
cascades, so the row would vanish either way and `readDesired`'s LEFT JOIN would quietly return
nothing — which in this protocol IS an eject. But **the long poll is gated on
`desiredVersion`**, so without a bump the board sits for 25 s and never learns. `clearDesired`
is used precisely because it bumps. Compare the write-protect backlog entry: same protocol
question, opposite answer, because there the flag changes and the bytes do not.

**No typed-name gate, unlike `delete-user-dialog`.** That gate exists because deleting a user
destroys someone else's library irrecoverably. This is the person's own disk and an ADF can be
uploaded again, so the protection that fits is naming what will happen — the title, the
ejection, and that the image survives for anyone else who has it.

**The dialog is portalled to `document.body`, and it has to be.** `.glass-card` sets
`backdrop-filter`, and **a filtered ancestor becomes the containing block for fixed-position
descendants** — so `fixed inset-0` resolved against the card and the overlay rendered ~145px
wide with its text one word per line. A dnd-kit drag transform on the same ancestor does the
same thing. Any future modal rendered from inside a card needs the same treatment.

### 3p. Disk space on the browse page — DONE 2026-09-04

`readUsage()` in `src/lib/adffs/usage.ts`, shown on `/disks/[id]/files` as
`2 KB used of 880 KB · 878 KB free` with a bar that turns amber past 90%.

**THE ONE PLACE THIS READER TRUSTS THE BITMAP.** Everything else in `adffs` ignores it by
design — a disk with a wrong bitmap reads perfectly — so this is the only path where a bad
bitmap produces a wrong ANSWER rather than no answer. Hence it returns **null rather than a
guess** when the volume marks its own bitmap invalid (`bm_flag != -1`, meaning AmigaDOS would
rebuild it on mount), when the bitmap pointer cannot be a block, or when the bitmap claims every
block free **including its own** — an uninitialised block that would report an almost-full disk
as empty. This is the figure a person acts on when deciding whether a file fits.

**Measured before it was written and verified after.** All 46 readable volumes in the operator's
archive have a valid flag, a pointer of 881 and a self-marking bitmap, so "unknown" is not the
common case. The counts agree with amitools' xdftool on used AND free for **46 of 46** real
disks. The +2 against a naive bit count is the two boot blocks, outside the bitmap but certainly
not free space.

**`syntheticVolume` writes NO bitmap**, so a test fixture reports "unknown" and cannot exercise
this — use `formatVolume` for a disk that has one. There is a test pinning the refusal path on a
synthetic disk, which is the property that actually matters.

### 3q. Self-made disks no longer count as TOSEC misses — DONE 2026-09-04

The loose end 3n left open. A disk somebody made hashes to something no DAT contains, so the
sweeper stamps `match_state = 'none'` — correct — but counting it as a MISS made the coverage
rate on `/admin/scan` fall every time the operator created a disk, reporting their own work as
a gap in the archive.

`scanStatus()` gains `authoredNone`, and the page subtracts it exactly as it already subtracted
`unreadable`, capped so the two corrections cannot overlap into a negative count.

**EVERY disk on the blob must be authored, not just one.** Blobs are global and
content-addressed: if the same bytes also back a real uploaded disk in ANY organization, then it
genuinely is an archive disk TOSEC failed to recognise, which is precisely what this rate
measures. The SQL is `not exists (… g.authored = false)`, not `exists (… authored = true)`, and
the difference is the whole correctness of it.

**The page names what it left out** (`· 1 self-made disk excluded`) rather than quietly
reporting a nicer number. A rate that silently deducts things is one nobody can check.

**A flake worth knowing about, found in the test for this:** it failed once and then passed
unchanged, because it assumed a single `POST /api/admin/scan` would reach the new blob. **The
sweeper works to a budget against a shared live database**, so how far it gets depends on what
else is unchecked at that moment. The test now sweeps until the blob is actually decided and
asserts that verdict before looking at the page. Any test that depends on a sweep reaching a
specific row needs the same treatment.

### 3r. The breadcrumb follows the collection you came from — DONE 2026-09-04

3l hardcoded the root to "Library"; that answered the question as it was asked, before anyone
had seen a trail in use. Opening a title from inside a collection now reads
`Library / Sports Games / Sensible World of Soccer / Disk 1`, and the collection survives both
steps down AND the step back up.

**It is CARRIED, not derived, and it cannot be otherwise.** A game is in many collections and
`collection_games` is many-to-many, so nothing downstream can work out which one you came from.
`?from=<collectionId>` rides the link; `src/lib/trail.ts` holds the whole rule.

**AND NOT THE BROWSER'S HISTORY, which was measured rather than assumed.** On production,
`document.referrer` is **EMPTY** after a Next client-side navigation from `/library` to
`/games/[id]`. `history.length` does increment, but browsers do not expose history entries to
read — so nothing can NAME the place it would go back to, only go there blindly. A `?from=` is
the only mechanism that survives a reload, a shared link and a new tab, and the only one that
can render the destination's name. **Do not "simplify" this to a Back button or a referrer
check.**

**An untrusted `?from=` is resolved against this org's own collections before its name is
rendered** — exactly the proof `/library` already performs on `?collection=`. `collection_games`
carries no `org_id` (D-4-5), so an unchecked id would print **another tenant's collection name**
on the page: a cross-tenant leak through a breadcrumb. A test forges one. An unknown or foreign
id degrades to plain "Library", never a 404.

**Library stays first and stays clickable inside a collection.** A collection is a view of the
library, not a replacement, and someone who filtered their way in still wants the way out.

**Two existing tests changed deliberately.** *"the trail does not invent a collection it cannot
know"* pinned the hardcoded root and is replaced by the guard for the fallback that still must
hold. And `collections.spec.ts`'s `cardGameIds` derived ids with a string replace on the raw
href, which glued `?from=` onto every id — it now takes the **pathname's last segment**, so the
next link to gain a param will not break it.

**Suite:** 464 vitest, **206 Playwright passed**, build clean, lint at the 3-error baseline.

### 3s. Hardware: the board check, and silkscreen for U2 — DONE 2026-09-04

The first PCB came back **mirrored** and was scrapped; a corrected revision was ordered
2026-09-04, so plan 5 cannot start before the week of 2026-09-08. Everything below is about not
paying for that mistake twice.

**`pnpm hw:verify` (`wifi-floppy/hardware/verify_board.py`) runs before any fab order.** It
checks two things: that no footprint is a *reflection* of its canonical KiCad land pattern, and
that the exported Gerber is correctly Y-flipped (Gerber is Y-up, KiCad Y-down). **Mutation-proven
2026-09-04:** reflecting the SOT-23 reference makes all six FETs fail with `REFLECTION + 180 deg`
and the run refuses with *DO NOT FAB*.

**A bug in that checker that made it worse than useless for new references.** `pads_from_mod`
matched only `(pad 1 smd rect (at x y)` — unquoted, one line, smd only. Everything KiCad emits
today quotes the pad name, puts `(at …)` on its own line, and says `thru_hole` for a header, so
against a modern file it matched **nothing** and would have compared an empty pad set and
reported a cheerful pass. It parses either format and any pad type now.

**TWO LIMITS THE CHECK STATES ABOUT ITSELF**, because a check whose limits are undocumented gets
trusted past them:
- **A mirror-symmetric land pattern cannot fail a chirality test** — a reflection of it is
  indistinguishable from a rotation. C_0603, C_0805, D_SMA and the 1x04 header are all in that
  class and say so per part. **The 2x17 floppy header is NOT symmetric**, so it is genuinely
  chirality-checked, which makes it the most valuable reference of the five.
- **U1 has no upstream reference** and must be checked by hand against the module drawing.

**U1 is a Pimoroni PIM726, and the part number is a REQUIREMENT, not a preference.** The
firmware targets `pimoroni_pico_plus2_w_rp2350` and `psram_image.c` is a 2.03 MB store in that
board's PSRAM — a pin-compatible module without PSRAM fits the footprint perfectly and then
fails to run. Confirmed by the operator 2026-09-04. No check in that folder can catch it.

**Only U2 carries silkscreen** (operator's call): the buffer IC is the one part that can be
fitted the wrong way round without it being obvious. Caps and SOT-23s are deliberately bare.
**Only the short edges are drawn** — the pads reach the 7.5 mm body's long edges exactly, so a
full rectangle would put ink on twenty pads. The short edges clear by 0.385 mm; the pin-1 dot
sits 0.735 mm outside the pad field.

**THE BOARD IS GENERATED.** Edit `generate_pcb.py`, never `wifi_floppy.kicad_pcb` — a
regeneration discards hand edits. Three scripts held absolute `/home/claude/…` paths and could
not run on the operator's machine at all until 2026-09-04; they resolve against their own
directory now. The Gerber exporter needs `shapely`, which will not install into a PEP 668 system
Python: there is a gitignored `hardware/.venv`, so run
`./.venv/bin/python export_gerbers.py`.

### 3u. Adding, editing and deleting files inside an ADF — DONE 2026-09-04

`src/lib/adffs` is no longer read-only. `addFile`, `deleteEntry` (files AND directories,
recursive), `renameEntry` (files AND directories), `replaceFile` and `makeDirectory`, all pure
functions over a `Uint8Array` returning new bytes or a typed error, never mutating and never
throwing. Behind them a real bitmap allocator. Above them three routes under
`/api/disks/[id]/files` and upload / new folder / rename / delete on the browse page.
Spec `docs/superpowers/specs/2026-09-04-adf-file-operations-design.md`, plan
`docs/superpowers/plans/2026-09-04-adf-file-operations.md`, twelve tasks.

**THE FIXTURE BUILDER HAD NO BITMAP, AND THAT IS WHY IT WAS TASK 1.** `syntheticVolume()` wrote
none at all, so amitools' `xdftool` rejected every fixture in this module with
`Bitmap Block Count Mismatch` on all four shapes tried, at the first command. Our own reader
accepted them because it ignores bitmaps. **Every fixture-based test in `src/lib/adffs` had
therefore been validated against a disk shape no Amiga tool would mount** — which is exactly the
foundation a writer would have been built on. The production path was never affected:
`formatVolume()` always wrote a correct bitmap, and the reader's 80.3% on the real archive comes
from `archive.test.ts`, which uses real disks.

**Two mutation proofs, both reproduced independently by a second reviewer.** Making `free()` a
no-op fails exactly the two delete-then-refill checks; dropping `rechecksum` from `allocate`
fails exactly 38. `pnpm adffs:verify` is now 89 checks covering every operation on OFS and FFS.

**The plan's own sharpest check was vacuous and had to be resized.** A ~700-block file needs 710
blocks with extensions, leaving 1046 free of 1756 — so with `free()` broken, xdftool simply
refilled from elsewhere and the check passed. It is a 950-block payload (964 blocks) now,
leaving 792 free: a 172-block shortfall that a broken free cannot satisfy.

**The verify script could not see failures at all.** `execFileSync` puts the real `FSError:`
text on the exception's `.stdout`, not in its message, so `String(e)` never matched. **Sixteen
checks were incapable of failing** — the 12 `lists it` checks and the 4 fixture `opens` checks
from task 1. Fixed; this is also why task 1's mutation produced a different error than predicted.

**A LATENT BUG IN THE SHARED WRITERS, found by task 7 and predating it.** `writeFileHeader` and
`writeExtensionBlocks` never cleared their 72-slot pointer tables, so a REUSED block kept the
previous file's pointers. Unreachable while fixtures started from an all-zero buffer, but
reachable through `addFile` alone once blocks recycle: add a 100-block file, delete it, add a
small one. `allocate` hands out any freed block and `free` never zeroes content. Fixed
unconditionally in both writers and pinned by two isolated regression tests.

**THE DEFECT ONLY e2e COULD FIND: the TOSEC identity warning fired on EVERY disk.** The dialog
gated on `disks.tosecName`, whose comment claimed it meant "this disk matches TOSEC". It does
not — it holds the uploaded filename until a scan overwrites it (see the cross-reference in 3f),
and `/api/disks/create` stamps `${volumeName}.adf` into every blank disk. A disk created seconds
earlier displayed "This disk currently matches Empty.adf in TOSEC". Beyond breaking four tests it
inverted D-W-3: the operator would be warned on every edit of their own disk that an identity
they never had was about to be lost. **Now gated on `blobs.matchState === 'matched'`**, joined by
sha256 — `'none'` and `null` are not matches. The e2e test for it passed even WITH the bug, and
now stamps `matchState` itself, proven by a negative control.

**Two operator rulings, both recorded in the spec:**
- **D-W-3.** Any disk is editable; one with a real TOSEC identity warns first. Losing the
  identity is the intended outcome, not a failure.
- **D-W-4.** Editing a disk a device has MOUNTED is refused with 409, naming the device — not
  propagated. That is what keeps this increment free of any protocol question on hardware that
  has never run. Both `mountedSha256` and `desiredSha256` are checked.

**Two rulings I made against the plan, because the spec outranks it:** the plan's allocator
skeleton let `isFree` and `free` read the bitmap pointer raw, which gave a path where a corrupted
`bm_pages[0]` of 880 made `rechecksum` overwrite the ROOT block — D-W-5 binds all three functions,
not just `allocate`. And the plan never implemented directory rename at all, though the spec's
scope says "rename a file or directory" and its own self-review claimed full coverage; task 8 was
extended to close it.

**A TRAP THAT COST HOURS, and it is the one already in this file.** An orphaned `next dev` on
port 3000 produces cascading `ERR_CONNECTION_REFUSED` that reads exactly like a code regression.
Running suites back to back also exhausts connections and makes `/api/ingest/presign` hang for
30s, failing whole spec files. **Both were misdiagnosed as real regressions before being run
alone on a clean port.** Check `lsof -iTCP:3000` before every run, never start a run while
another is going, and never background a dev server from a tool call — it dies with the call.

**Suite:** 517 vitest, `pnpm build` clean, lint at the 3-error baseline, `pnpm adffs:verify` 89
checks, `disk-files-edit.spec.ts` 7/7 and the mobile project 7/7 on a clean environment. The
last full-suite run predates the final fixes and is not the number to quote.

### 3t. Create ADF is one menu, not a select plus a button — DONE 2026-09-04

The library header's control was a native `<select>` (FFS/OFS) sitting beside a **Create ADF**
button. It is now a single dropdown menu with two items, **Create ADF (FFS)** and
**Create ADF (OFS)**, built on the same Base UI `dropdown-menu.tsx` the collection rail already
uses. Operator's call 2026-09-04, following the note in 3n that the two-control shape needed
revising.

**The change that matters is not cosmetic: a `<select>` keeps its value.** Picking OFS once made
every later disk OFS until somebody changed it back, and nothing on screen restated that choice
at the moment you pressed Create. The filesystem is now part of the click instead of ambient
state. The guard is `create-adf.spec.ts`'s "the filesystem is chosen per disk" test, which makes
an OFS disk and then an FFS disk and reads the filesystem off the BYTES of each.

**Seven call sites clicked `create-adf` and expected a disk to exist afterwards.** On a menu
trigger that click only opens the menu, so all of them — six in `create-adf.spec.ts`, one in
`admin-scan.spec.ts` — now go through a new **`createAdf(page, filesystem)`** helper in
`e2e/helpers.ts`. Anything that makes a disk through the UI should use it rather than clicking
the trigger, because forgetting the second click leaves a menu open and no disk made, which
fails later and somewhere else.

**What was given up, and the test that covers it.** A native `<select>` gets the OS picker on a
phone for free: correctly sized, always on screen, impossible to get wrong. A Base UI menu
inherits none of that. `mobile.spec.ts` now opens the menu at 390×844, asserts the popup sits
inside the viewport horizontally, asserts the item is at least 32px tall, taps it, and checks
the document did not widen. **Base UI does NOT clamp an over-wide popup back on screen** —
proven by mutation, forcing the content to 600px fails the horizontal bound rather than being
collision-corrected. Do not assume the primitive protects you at narrow widths. `align="start"`
is load-bearing for the same reason: the trigger is the leftmost thing in the header's actions.

**Suite:** 464 vitest, `pnpm build` clean, lint at the 3-error baseline, **208 Playwright** — 202 desktop and
6 mobile.

**One failure in that run, and it was not this change:** `game-edit.spec.ts`'s "handing identity
back restores what the scan found" hit its 280s timeout waiting for `edit-details` to appear,
then passed **alone in 18.3s**. It is a sweep test, it never references the Create ADF control,
and this is the flake shape already recorded above. Re-run it alone before treating it as a
regression.

### 3w. Deleting the last disk no longer 404s — DONE 2026-09-05

Reported by the operator: create an ADF, click into it, delete it, and the page 404s.

**The server was already reporting the cause in the response the client was reading.** Creating
an ADF makes a title with exactly one disk, so deleting that disk empties the title and
`deleteDisk` removes the title too, returning `gameDeleted: true`. `DeleteDiskDialog` parsed
that same body for `ejected` and ignored `gameDeleted`, then called `router.refresh()`
regardless — re-running `/games/[id]` for a game that no longer existed, which is `notFound()`.

So the fix keys on what the server SAYS rather than on `kind`: navigate only when the response
reports the title itself is gone. Deleting one disk of a multi-disk set still refreshes and
leaves you on the title page, and a second test pins that so the fix cannot over-correct.

**REPLACE, NOT PUSH.** The deleted title's URL must not stay in history or Back returns to the
404 this exists to avoid. There is a test for that too.

**Where it goes is the breadcrumb's own answer**, not a guess: `libraryHref()` now lives in
`src/lib/trail.ts` beside `libraryTrail` and both use it, so the redirect destination IS the
Library crumb the person can see, carrying the `?from=` collection they arrived through.
Spelling that URL out twice is how the two would quietly stop agreeing.

**The library grid deliberately passes nothing and keeps refreshing:** there the page is the
library, which outlives any card on it.

### 3v. Dropping files onto a disk, and dragging them around inside it — DONE 2026-09-05, on `feat/adf-drag-drop`, not merged

Builds directly on 3u's write layer. Two gestures, shipped together in one increment (operator's
ruling, 2026-09-05, recorded below): dropping files and folders from the operating system onto a
disk, and dragging an entry already inside a disk onto a folder to move it — plus a
keyboard-reachable "Move to…" for the second, since a drag-only feature excludes keyboard users.
Spec `docs/superpowers/specs/2026-09-05-adf-drag-and-drop-design.md`, plan
`docs/superpowers/plans/2026-09-05-adf-drag-and-drop.md`, 11 tasks.

Dropping never writes directly. It fills an always-visible staging list (`DropStaging`,
`src/components/disks/drop-staging.tsx`) showing every dropped file and folder, what it will be
named (AmigaDOS names are 30 characters and fold case, so an over-long or colliding dropped name
is the ordinary case, not an edge case), whether it fits, and any collision — before a single
byte reaches the disk. One **Add** commits the whole batch as ONE new blob (`applyBatch`,
`POST /api/disks/[id]/files/batch`), reusing `applyDiskEdit` so it inherits the 409-when-mounted
refusal and the 404-never-403 tenancy boundary for free. Inside a disk, an entry drags onto a
folder row (`file-tree.tsx`, dnd-kit, the same `MouseSensor`/`TouchSensor` pair
`collection-provider.tsx` already paid for) or moves through "Move to…" — both paths call the
identical `moveEntry`/route, so a cycle refusal or a mounted-device 409 reads the same whichever
way the move was started.

**A deviation from the spec, recorded rather than hidden: folder ROWS are not native OS-drop
targets.** The spec describes every folder row as a drop target, with the destination pre-set
from whichever row a drop landed on. That mechanism does not exist and was not built — a native
`drop` event and dnd-kit's own drag context are two unrelated systems with no shared event, and
nothing inside a native drop handler says which rendered row the pointer was over when it fired.
What ships instead is the same CAPABILITY by a different mechanism: `DropStaging` renders a
destination `<select>` (`data-testid="drop-destination-select"`, drop-staging.tsx) listing the
disk root and every directory on the disk — built from `collectDirectories`, the identical walk
`FileTree`'s own "Move to…" menu already uses, not a second one that could disagree with it —
defaulting to the root. Every manifest path is prefixed with whichever destination is chosen
before the batch is posted. A drop itself still only ever lands on the page's one drop strip;
choosing where it goes is a separate, explicit step rather than an implicit one inferred from
pointer position.

**Fit is computed in BLOCKS, never bytes, because a byte total lies (design §3.1).** Every file
costs one header block plus `ceil(size / perBlock)` data blocks plus one extension block per 72
data blocks beyond the first — so 900 zero-byte files cost 1,800 blocks (900 header + 900 data)
to hold zero bytes of content, and a byte-only comparison against free *bytes* would wave every
one of them through. `blocksForPlan` (Task 2) is the one function both the client staging area
and the batch route call, so the two can never disagree about whether something fits — proven in
`disk-drag-drop.spec.ts` by staging exactly that 900-file drop against a blank FFS disk (1,756
free blocks) and reading `drop-total-blocks`/`drop-free-blocks`/`drop-capacity-warning` back with
the real numbers, then hitting the batch route directly with an equally-oversized manifest and
getting the identical refusal, with numbers, in the JSON body — **before `applyDiskEdit` is ever
reached, so `disks.sha256` never changes.**

**A move refuses a destination inside its own subtree (D-DD-6), and our own reader cannot see why
this matters.** `moveEntry`'s `ancestryOf` check is not redundant with `dir.ts`'s existing
hash-chain cycle guard — it is strictly worse to rely on that guard here. Measured by hand
(`write.ts`'s own comment on `moveEntry`): with the ancestry check disabled, moving a directory
into one of its own descendants unlinks the whole subtree from the real root's chain onto its own
now-orphaned descendant, and `readVolume` from `ROOT_BLOCK` afterward reports `{ warnings: [],
root: [] }` — **no warning, no error, the corrupted directory just isn't there.** The disk reads
as empty and healthy; the only way to see the cycle at all is to start a walk AT the orphaned
block directly, which no normal read path ever does. `disk-drag-drop.spec.ts` proves the refusal
fires on the real bytes (`PATCH .../files/[block]` with a descendant as `toParent` → 400,
`disks.sha256` unchanged) and that the UI never offers the destination in the first place
(`subtreeBlocks` drops it from both the drag targets and the "Move to…" `<select>`).

**`FileSystemDirectoryReader.readEntries()` hands back at most 100 entries per call (design
§3.4) — a naive single call truncates a large dropped folder at exactly 100 items, silently.**
`readDroppedItems` (`src/lib/drop-reader.ts`, Task 7) loops until an empty page comes back.
`disk-drag-drop.spec.ts`'s does-not-fit test doubles as this trap's own regression guard: its
900-file synthetic drop only produces a capacity refusal (901 staged rows, 1,801 blocks) if all
nine pages of 100 are actually read; break the loop back down to one call and the test would see
100 items, ~200 blocks, no overcapacity warning, and a disabled-commit assertion that fails.

**Playwright cannot perform a real HTML5 file drop from the operating system — no browser exposes
that to test automation, for the same reason a script cannot construct a `DragEvent` carrying a
real `DataTransfer` full of files.** `e2e/drag-drop-helpers.ts`'s `synthDrop` instead builds fake
`FileSystemEntry`-like objects (their `readEntries` deliberately paged at 100, matching the real
contract) and dispatches a plain, cancelable `Event` named "drop" with a hand-attached
`dataTransfer` — sufficient because React's synthetic event system copies `dataTransfer` straight
off whatever native event it is given, with no check that it is a genuine `DragEvent`. **What
this does NOT prove:** `webkitGetAsEntry()` itself is never exercised — there is no real OS file
system underneath any of it — so a browser- or OS-specific bug in how a genuine external drag
populates `DataTransferItemList`, or in the real File System Access implementation behind it,
would not be caught by any test built on this helper. The internal move tests (drag onto a
folder, and the mobile press-and-hold) use real pointer/touch input the whole way, since that
gesture is dnd-kit reacting to ordinary mouse/touch events, not an OS drop.

**`xdftool` does not check parent pointers, and this was already known from Task 5 — anyone
adding a future operation that touches them must not assume `pnpm adffs:verify` alone covers it.**
`xdftool`'s `list`/`write`/`delete`/`type` commands build their tree purely by walking hash
chains; amitools assigns each node's in-memory parent from that walk and never reads the on-disk
parent field back to confirm it agrees — which is exactly why `moveEntry`'s cycle guard above
cannot be "verified" by xdftool listing the result correctly, the same blind spot this project's
own reader has. `checkParentConsistency` (`scripts/adffs-verify.ts`) shells out to amitools'
`Validator`/`DirScan` library directly (not the `xdfscan` CLI, which crashes on this machine
under Python 3.8+ — a removed `time.clock()` call) as a second, structurally independent opinion
that actually reads that field. Both OFS and FFS move checks in `pnpm adffs:verify` end with
"amitools agrees every parent pointer is consistent"; a validator that cannot be reached fails
loudly rather than being silently skipped. This check exists ONLY for `moveEntry`'s move ops —
the batch route's `mkdir`/`add`/`replace` never touch a parent pointer, so they are not covered by
it and did not need to be.

**Four operator rulings, recorded in the spec:**
- **D-DD-1.** The drop zone is the source and the disk is the destination, stacked vertically —
  a side-by-side pane would need its own phone layout; stacked, one layout serves both.
- **D-DD-2.** Dropping stages; it never writes. An 880KB disk means a dropped folder often will
  not fit, and staging turns a failure after the fact into a refusal with real numbers before it
  — and lets several drops commit together as one blob.
- **D-DD-4.** Over-long names are shortened visibly; collisions are never resolved automatically.
  A collision offers skip, replace or rename per row and blocks the commit until resolved — the
  operator's own disks must never be silently overwritten. `disk-drag-drop.spec.ts` proves both
  halves: the commit stays disabled with an outstanding collision, and **replace** genuinely
  replaces (same header block, per D-W-6, new content).
- **The together-in-one-increment scope call.** Dropping-in and dragging-around were built as one
  increment rather than two, because they are the same gesture pointed in two directions sharing
  one drag context and one set of drop targets — a page that accepted drags from outside but not
  within would read as broken, and building them separately risked exactly that half-finished
  state shipping first.

**Suite:** 566 vitest (549 at the original 11-task ship, plus the whole-branch review's own fixes
and their tests above), `pnpm build` clean, lint at the 3-error baseline (unchanged; nothing in
this increment's files), `pnpm adffs:verify` 119 checks including both OFS and FFS's amitools
parent-consistency validation. Per this task's own instructions only its own Playwright specs
were run, not the full suite: `disk-drag-drop.spec.ts` 6/6 on `--project=desktop`, and the
`mobile` project 8/8 (7 pre-existing plus this task's own drop-strip/press-and-hold-drag test) —
both clean on a freshly-confirmed port 3000, no re-runs needed. The operator runs the full suite
separately.

### 4. Backlog, not blocking anything

**Setup page online: bench failure and fix, 2026-11-15 (branch `feat/wifi-setup-online-fix` off master; unmerged, no firmware published).** Bench (1.25.0+g17a6f5ec, master 0e799d5d + shared-ip): the second *Add a network* left every DNS lookup failing (`tls: DNS call refused (code -101)`, ERR_MEM) for the whole ten minutes, and a Save on the page did nothing. Two causes, both verified in the sources:
- **The UDP pcb pool (lwIP default 4) was full.** DHCP client 1 + SNTP 1 + the portal's DHCP and DNS servers 2 = 4; LWIP_DNS_SECURE's random source port makes every DNS lookup `udp_new()` its own pcb (dns.c `dns_alloc_random_port`), and with none it fails ERR_MEM. At power-on the portal never ran beside the station's users. Fix: `lwipopts.h` budget -- MEMP_NUM_UDP_PCB 8 (1 + 1 + DNS_TABLE_SIZE 4 + 2), MEMP_NUM_TCP_PCB 8 (HTTPS 2 + Transfer 1 + portal HTTP 3 + 2 spare; lwIP kills a live connection when this runs out). Sys timeouts unchanged (the portal adds none). `portal_net.c` static-asserts its share; `test_lwip_budget.c` pins the arithmetic; `run.sh` fails if src/ gains a `udp_new()` the budget does not count. Logged now: pool use (udp/tcp pcbs used/size/err, heap) when DNS or `altcp_tls_new` cannot allocate, when a portal socket fails, and when the portal opens. Static SRAM +732 B against master (UDP 128, TCP 468, the ALTCP pool that follows TCP 132) -- 16 B below the build before the Wi-Fi networks work (ruling F2).
- **A Save was never serviced while it waited.** `wifi_online_step` ran after `dc_step`; a Save cuts the long poll short, and a poll cut short rounds straight to the top -- so every next poll was cut short too and the Save never reached the code that handles it (the bench's "portal lines in ~60 s batches" were the passes where something else -- a failed request's backoff -- broke the cycle). Fix: `wifi_portal_step` runs at the TOP of every pass; the poll backoff sleep ends on a portal event; a request's DNS (10 s) and connect (15 s) waits give way to one (`tls_set_yield`, TLS_ERR_YIELDED, "... gave way to the setup page").
- **Save / Done on the online page (operator, Android phone):** Save is now the Add a network form's own filled button ("Save this network"); Done sits apart below a rule, plain, under "Finished adding networks? Done closes this setup page; the board stays on “<current>”." Styles sit in the online form, not the shared head, so the one-window checking page stays 1884 B.
- **Leave before the firmware's own reboots (bench: after the TBYB buy reboot, and after 1.24.2's revert, the router gave AUTH+LINK but never KEYED for ~6 min):** `net_radio_sta_leave` (cyw43_wifi_leave, bounded 1 s wait for the DISASSOC; a no-op when nothing is held) via `leave_before_reboot` on core1 before: the trial's proven reboot (the buy), the trial giving up (revert), an update's apply reboot (`fwu_reboot`), and the no-network fallback. NOT covered: core0's serial-console reboots (`wf server`, `reboot`: core0 cannot touch the radio), the portal's setup-failure reboot (a failure path, station already down), and crash/watchdog resets. Driver glue only, not host-tested; the bench must show "wifi: left the network before rebooting" and the next boot joining at once.
- **Review of 7f3de257 fixed:** `portal_event_pending` now says only what core1 can act on now (a Save or Done; a Remove only while no page is mid-send -- a phone that stops ACKing mid-page held one for ~30 s, and every request gave way at once every pass meanwhile); a request that gave way does not again for 200 ms (`yield_gate.h`) and the backoff sleep runs at least 200 ms; a DNS lookup a connect gave way to is reused by the next connect to the same host instead of piling duplicate requests into lwIP's table (lwIP cannot cancel one; `g_dns_token`'s generation moves to the new attempt). The buy reboot's leave is capped to what is left of the revert deadline minus 5 s (`fw_trial_leave_budget_ms`, 0 inside the margin). An update's apply reboot now sends its last report, then leaves, then asks core0 to reboot. Static SRAM +748 B against master: exactly flat against the build before the Wi-Fi networks work (ruling F2).
- **Watch on the bench:** the `portal: AP ... up ... udp pcbs n/8, tcp pcbs n/8` line on open (expect udp about 4/8 with the station's users); no `DNS call refused` / `lwip: ... could not allocate` while the page is open; the board stays online (poll, status) the whole ten minutes with a phone on the setup Wi-Fi; Save and Done answered within a second or two; after an update's buy reboot the board rejoins within its first round (`portal: submit page delivered`, `wifi: checking ...`), also with the router's internet unplugged (look for `gave way to the setup page`); Transfer/PaulaNET unaffected while the page is open.

**Wi-Fi networks from the web app, 2026-11-15 (operator ruling; branch `feat/wifi-networks-settings` on `feat/wifi-networks` 99a87b57; unmerged, never run on a board; migration 0060 NOT applied to production).** Board settings > *Wi-Fi networks*: the saved names (each row *Connected now* or *Saved*), *Remove* (not the network in use, not the last one), *Add a network* (opens the board's setup page for 10 minutes while it stays online), *Close setup page*, *Waiting for the board* + *Cancel*, the board's answer in words. Older firmware: one line, no controls.
- **Wire.** Board -> server: status tail `,"wifi":{"nets":["<hex>",...],"cur":i,"ack":N,"res":"ok"|null,"setup":S}` (names as hex octets, never a password; 345 B worst, `wifi_ctl.h` WIFI_REPORT_MAX), sent only when it changed and left out (still owed) from a report too full for it -- the lastBoot/upKey rule; **DC_STATUS_BODY_BYTES not raised** (1712; with every realistic tail at max plus lastBoot the longest wifi tail fits, `a_real_report_carries_the_longest_wifi_tail`). Server -> board: a CURSOR `devices.wifi_seq`; poll body `"wifi":{"v":N}` to a board sending `&wifiAck=` (wake on inequality; poll body worst 1651/1664), board fetches `GET /api/device/wifi` -> `{"seq","op":"open|close|remove|none","ssid"}` (<=105 B). Every request (re-request, retry, cancel = op none) is the next seq. Server sends `none` for a seq it heard acked (a restarted board acks from 0) and for an open older than 2 min (`WIFI_OPEN_TTL_MS`). Board acks in the poll and the tail; results ok/none/unknown/disk/only_one/in_use/not_saved/write_failed/subnet. Capability: `wifi_nets` non-null; a report naming another firmware without the tail clears it (`wifi_firmware`).
- **Board.** Open: refused with a disk in the drive (config_store's guard) or a home network on 192.168.4.0/24 (`subnet`); otherwise the AP comes up beside the associated station on the station's channel (`net_radio_ap_start` reads WLC_GET_CHANNEL), the station stays netif_default, all portal sockets now bound to the AP netif (also at power-on: a DHCP server must never answer the home LAN). Page: no pairing code (dropped if sent), no Remove for the network in use, Done button, "closes in about N minutes". Save: AP down, kept TLS released, join the new network (15 s), save it if it worked (`prov_add_network`, token kept, page 0 stays the current network), then rounds back from the previous network (`wifi_rejoin_run`), page back with the result for >= 2 min. No saved network answers after 3 rounds: restart into the normal start (unless Amiga writes wait: it keeps trying). Remove from the web: `prov_forget_other_network`. All in `main.c` wifi_online_*; pure logic `wifi_ctl.c` (test_wifi_ctl.c, 253 checks). Static SRAM +556 B (end 0x2006cd78 -> 0x2006cfa4; g_portal_view 264 now shared with the power-on page).
- **Tests.** Host suite green; device build clean; vitest 4435 passed; e2e via `scripts/e2e-local.sh` (throwaway Postgres migrated from zero -- the production DB has no 0060): wifi-networks 2/2, devices-page + drive-numbers 46/46, second-drive + devices-card-layout + devices-firmware 40/40; help.spec 4/5 (the known beside-a-control failure, fixed on master in 8749df8c, not in this base).
- **Operator rulings 2026-11-15 (all seven proposals accepted):** R1 a disk in the drive refuses Add a network and Remove (web disables them, "Eject the disk first"); R2 the network the board is on cannot be removed from the web or the online page (the power-on page unchanged); R3 no saved network answering after a check restarts the board into its normal start (never with a disk in a drive or saves waiting -- see I3 below); R4 a web request lapses after 2 minutes if the board was offline (open, and since M4 remove too); R5 the OLED shows nothing new during a check; R6 the section's buttons act at once, not through Save to board; R7 the help topic "Wi-Fi networks" in Drives.
- **Review of 3bf330b2 fixed (no Criticals):** I1 the stored ack only rises (`greatest`) and a result is taken only with an ack above the stored one -- a restarted board's "ack 0 / res null" and its re-ack as none no longer re-send or wipe; the board also leaves the tail out until it has handled its first wifi.v (`g_wifi_synced`). I2 a failed join holding nothing now lets a pending DISASSOC land (`net_join_ops_t.settle`, `j_settle`: pend_disassoc or a BADAUTH join state, bounded 1 s) -- the wrong-password-then-home case of the 99a87b57 mechanism, modelled in test_net_join.c. I3 Save is held (page says why, refuses before joining; main.c checks again before leaving) with a disk in DF0/DF1, Amiga saves waiting, or DF1 Network on; the restart fallback never runs with a disk in a drive or saves waiting. M1 a cancel the board answered after it had opened its page says so and points at Close. M2 the poll's wifiAck is the cursor SEEN (no back-to-back polls while the board waits 5 s to re-fetch). M3 AP up and the station back as default route in one lock hold. M4 a remove lapses after 2 min. M5 four saved no longer blocks Add ("you can change a password, or remove one"). M6 the time away: "usually under a minute; up to about 3 minutes if no saved network answers, then the board restarts" (page, steps, help). M7 the 192.168.4.x check uses the station's netmask. M8 .bss: the four leaf request path buffers in device_client.c are now one (`s_leaf_path`), so static SRAM was 784 B BELOW the base at ba66653b (748 B below after the next fixes) -- ruling F2 kept.
- **Review of ba66653b fixed:** the tail gate could hide the networks for ever (a board getting only 204s -- new, nothing mounted -- never saw wifi.v; an older server never sends it): a 204 to a poll carrying wifiAck=X now counts as seeing X (dc_step), and the tail is owed only at the synced transition (no report every pass while unsynced). A Save held after its page said "Checking" now comes back with the reason and the name (PORTAL_ERR_HELD; the checking page reloads itself after 8 s). A cancel's answer is worded by the op it withdrew (new column `wifi_cancelled`, in 0060 -- regenerated, still unapplied); a lapsed request says "didn't pick the request up within 2 minutes (offline, or busy uploading the Amiga's saves)". Static SRAM 748 B below the base.
- **Bench owed (cannot be proven off hardware):** AP+STA on the RM2 (does the AP beacon on the station's channel, does the station keep its link and TLS while the AP is up, cyw43 power save); the phone joining wifi-floppy-XXXX while the board stays online; the online page's Save (join-check-return, the board ending on its old network, the page coming back); Done/Close/the 10-minute close; web Remove with the result; the restart fallback; PaulaNET through a check (Amiga network drops up to ~1 min); OLED shows nothing new during a check (left as is). Also (review I4): `cyw43_ll_wifi_ap_init` writes `ampdu_ba_wsize=2` and `WLC_SET_CHANNEL` to the STATION interface while associated, and the driver handles EV_DISASSOC/DEAUTH_IND without checking `ev->interface` -- measure station throughput after a check (the AMPDU window is not restored: the driver has no public iovar call for it, so not a one-liner), that the station link survives the AP going up and down, and a phone leaving the setup Wi-Fi (its DEAUTH must not drop the station).

**Quick boot SHIPPED to production 2026-12-01/02 (spec docs/superpowers/specs/2026-12-01-quick-boot-design.md; merge cf3bb2cf; migration 0067 applied):** one disk kept in the board's flash (8224K, 2560K), in DF0 at every power-on before Wi-Fi, read-only, until Remove on the card. Asked for by Pillock (no keyboard, HDD boots before Wi-Fi), approved by him 2026-12-01 21:49. Built as two halves against the spec's Protocol CONTRACT (poll `qb`/`qbAck`/`qbOn`/`qbT`, body `quickBoot`), two review rounds (one critical: a cut-short poll never ran the job's step -> TLS reopened forever and OTA blocked; fixed) plus a review of the fixes. **Firmware is TEST only: seq 149, 1.26.0+g4ad38da3** (semver 1.26.0 because romnet's TEST seq 148 already is), on the bench board. **Bench 2026-12-02 (A500, Kickstart 3.1, board on Amiga power):** Set Workbench 3.1 disk 1 -> stored in ~50 s; DF0 ejected; power-on -> Workbench booted from the slot, **qbT 1320.1949 (disk in DF0 at 1.32 s, Kickstart's first DF0 access at 1.95 s: 0.63 s margin)**, server adopted it read-only, card "Quick boot · read-only" with the switch locked. Remove -> slot erased; Set again -> stored in ~1 min; polls normal (25 s) after both. A power cycle with the board on USB does NOT restart the board (no quick boot) -- unplug its USB for the bench. **Still owed on the bench:** power-on with Wi-Fi blocked; a save to the disk refused; mount another disk + reset boots it, power cycle brings the slot back; Remove + power cycle -> DF0 empty; HD disk as quick boot; OTA with the slot full; Kickstart 1.3 timing (the margin may be smaller). Then a release (bump FIRMWARE_SEMVER past 1.26.0 or ride romnet's 1.26.0). Known items: spec "Known" section. Self-host: master has user-facing commits past the newest web-* tag -- ask the operator about a web release + OMV.
**Found on that bench, fixed f9860e8e (not quick boot):** a floppy standing by for the wifirom (romnet standby, `xferStandby=1`) fetches no send queue, so its `xferAck` stayed 0 while sendVersion was 7 and the server answered every poll at once (~3 polls a second). The server no longer wakes a standing-by board for the send cursor; the end of standby still wakes it. Affects only firmware with standby (TEST 148/149). One intermittent unit-test failure was seen once in a full run around this push and not reproduced in three runs; which test is unknown.

**MCP server: Claude, or another agent, works with your library (2026-12-27, feat/mcp-server, issue #24; SHIPPED 2026-12-28: merge bb9398df, migration 0074 on production first, tag web-1.5.0, OMV updated).**
- Gates: full e2e 1027 passed / 0 failed / 4 skipped, vitest 4965, build with and without BETTER_AUTH_URL, and a real Claude Code
  (`claude mcp login`, then create a disk, write a file, read it back) against a local production build.
- Same merge: Files, the first click on a row of the pane not in use picked nothing when that list was scrolled (activating the
  pane scrolled its cursor row into view between mouse-down and click); live since 2026-10-29, now held for a mouse activation.
- The first full e2e run failed 26. 15 of a 19-test repeat also failed on plain master: tests behind decided changes (ROM:, no board
  mark in STASH:, simpler device card, one-disk titles, Up row), all brought up to date. The suite is green again: keep it so.

- Design and rules: `docs/superpowers/specs/2026-12-27-mcp-server-design.md`. `POST /mcp` (`src/app/mcp/route.ts`), sign-in by
  better-auth 1.7.32's MCP add-on (`src/lib/mcp/auth-plugins.ts`), Allow page `/connect`, tools `src/lib/mcp/server.ts`
  (they call the site's own route handlers as the person, `src/lib/acting.ts`).
- UI: the "Connect with your agent" card on the Library's front page (until the first agent is connected, or dismissed),
  Settings > Connected agents (address, Claude Code command, Disconnect), help topic `agents`, self-hosting.md section 11.
- A new route handler that takes an id must check it belongs to the org itself: an agent now reaches it too if a tool
  calls it. `src/lib/mcp/mcp.db.test.ts` tries every id-taking tool with another person's ids: add new tools to its list.
- **Deploy order: migration 0074 first, then the code.** It also gives `account.issuer` the default 1.7.1 wrote, so a
  rollback to the old code still lets everybody sign in. Do not drop that column.
- An agent's token cannot reach ROM: or WIFIROM: paths, sharing, pairing, board firmware, the account or admin.

**romnet.device 1.3: AbortIO on a request in the task's hands (2027-01-01, fix/romnet-abortio; NOT released, not on the driver disk).**

- 1.2 took any NT_MESSAGE request off "its list" and replied, also one the task had already taken off (a write during the
  knock's 2 ms sleep, a LISTEN during the probe): removed twice, answered twice. Found by reading; no crash known from it.
- Now the lists are searched; a request in none is only marked, and the task ends it (`put_back`). The file channel's READs
  and WRITEs are off their lists while worked on.
- `opentest` starts with the abort test. WinUAE, no wifirom: 1.2 answers the LISTEN twice (FAIL), 1.3 once (PASS; KS 2.04
  on a 68000, KS 3.1 on a 68020). It exits 10 on FAIL: `failat 30` in a script.
- OWED before release, on an Amiga with a wifirom: opentest, romnet0 up with traffic, a file each way with Transfer. Then
  pin dist/ and the driver disk. Not tested: aborting a network write in its 2 ms window.

**romnet.device 1.2: no 8 s wait without a Wi-Fi ROM (2026-12-27, master 58767e77; driver disk 6cbc1fe1).**

- With no ROM board, 1.1 took 8 s to say so on every `AddNetInterface romnet0`. 1.2 takes 2 s, measured on the real A500.
- In production, and in web-1.5.0 for self-hosters.

**romnet with no Wi-Fi ROM: the Amiga crawled (2026-12-27, fix/romnet-no-board; romnet.device 1.1, Transfer 2.17, driver disk b49cae29).**
Found on the A500 (no wifirom): romnet0 up, or Transfer 2.16 running, and a RAM: copy took 10x or never ended. A session nobody
answered left `more` set, so the 1 ms timer ran 9 ms sessions under Disable() for ever.
- Driver: sessions that get nowhere back off (`rn_link.h`, up to 5 s) and writes are refused meanwhile; unit 0 is refused when no
  wifirom answers a probe (10 tries over ~1 s), LISTEN answers RNS_ERR_NOBOARD. Transfer then says "(no Wi-Fi ROM found)" and uses TCP.
- The review caught a worse one: `stop_task` spun while exec holds Forbid() around Close, so the last close hung the Amiga. In 1.0
  too, but only on quitting Transfer with no romnet0; the first fix made it happen at every start. Now it Wait()s.
- Proven in WinUAE (~/Devel/winuae-gdb-src/build/winuae, A500 68000, KS 2.04 and 3.2, no wifirom; the user wants WinUAE, not FS-UAE):
  RAM: copy 6 s with none/2.17, unfinished with 2.16; `opentest` (new, romnet/) 6 rounds of open/LISTEN/close, no memory lost.
  File scenarios 15 of 16; `latin1` fails there with 2.16 too (the emulator's host folder).
- Released: merge c72e6714, tag web-1.4.5, OMV updated.
- **A500 bench passed (2026-12-27, 68000, KS 3.1, IDE disk, no wifirom, eth0 and romnet0 both started in S:User-Startup).** Before:
  1.0 said "romnet0: up" and Transfer 2.16 from WBStartup sat at "Starting..." for 2 min, keys dead. After Install from the disk:
  "Listening on port 6800 (no Wi-Fi ROM found)", then "Board connected"; three copies of C: to RAM: 23 s without Transfer, 24 s with it;
  quits cleanly. `AddNetInterface romnet0` is refused (errno 6), but took ~8 s there, not the ~1-2 s expected: every boot of an
  Amiga with that line and no wifirom waits that long. Fixed in romnet.device 1.2 (2 s on the A500, above). Install run while the OLD driver is loaded reports "a wifirom"
  (NetProbe counts a driver in use as present), so there it can add the romnet0 line for a board that is not there.
- NOT tested: a wifirom fitted (WinUAE's model of it has no romnet), a file sent to 2.17 on the A500, opentest on the A500.
- The Amiga programs can be pinned from CI's artifacts (net-drivers `romnet`, receive `Transfer`): no Docker needed.

**The Library scrolls only its titles (2026-12-30, feat/library-pane-scroll).**
Operator: the collections and the top stay in place, so a title can be dragged to a collection from anywhere in a long list.
- A page marked `data-fill-view` gets exactly the window's height (layout.tsx) from 768 px wide and 640 px high (`pane` variant,
  globals.css); a phone and a very low window scroll as a whole page, as before. The rail has a scroll of its own.
- `library-pane.tsx` keeps its scroll on the history entry (`__libraryScroll`), because browsers restore only the page's own: Back and
  a reload return to the place; another view, page, sort or grid/table starts at the top. It must NOT set the scroll on a first load
  that is already scrolled: doing so moved the pager from under a click made before React woke the page (6 of 10 e2e runs).
- A dragged card is now a copy on <body> (`CardDragOverlay`), as rows already were: the scroll box would cut a moved card off at its
  edge. Drop targets scrolled out of their box are ignored (`containersInSight`): dnd-kit measures them as if still under the header.
- e2e run green locally: library-pane (new), the library-*, collections, disk-sets, shell, states, header-overlap, archive-drop*,
  create-adf, transfers-panel, live-state, nfc-fob-button, breadcrumb, c5-layout, contrast, connect-agent, mobile, c7-phone specs.
- A hydration warning on the New collection field after a Playwright screenshot is the screenshot's doing; master shows it too.
- Released: merge 8565a3aa, tag web-1.5.1 (with the Connected agents help text; no migration, no compose change), OMV updated.

**PaulaNET learns when to start a reply (2026-12-29, feat/paulanet-timing, firmware 1.31.0).**
With the accelerator's MapROM on (Kickstart in fast memory) every PaulaNET read failed: DHCP stuck, the track arrow flickering,
0 of 3 starts; with it off 3 of 3. Cause: the driver looks for the sync only in the first 2 ms of its read, trackdisk starts that read
1,500 us after SIDE plus CPU time (almost none from fast memory, 1.6-3.1 ms from ROM on a 68000), and the board started at a fixed 2,360 us.
- `src/pnet_probe.{h,c}` (pure, host-tested): ten starts, 750 us on in steps of 300. A round (Amiga write to Amiga write) is good when
  its write acknowledges our frames after at most two reads; it is missed otherwise, or when the head steps above 77 (the driver's
  third try). From a start that works it tries outwards, takes the middle, then stops; three misses in a row start it again.
- **Do not judge by how SIDE pulses.** Three versions did, and scored every missed read good or every good one missed: Kickstart 3.1
  pulses SIDE to 1 and back after every operation, and one more time after a read, found or not. Nor by replies without frames:
  they repeat every 2.5 ms, so any start finds a sync in them.
- Bench (A500, 68030 card, KS 3.1, build 1.31.0+g0227ef61): MapROM on 3/3, DHCP 6-10 s after the reset, desktop 7.5-9 s (before: never,
  48 s); off 3/3, desktop 21 s as before. Learned 1,350-2,250 us with it off; 1,350-1,650 us with it on (the build before, same rule).
  Switched on and off without restarting the board. 100 of 100 pings of 1,400 bytes each way of the setting.
- Log: `pnet: probe learned ... works a-b us` and good/missed rounds per start. Learned per power-on, not stored.
- NOT benched: a plain 68000, other Kickstarts, the combined board. Host-tested only.
- A board whose network is stuck never installs an update (DF1 is never quiet for 10 s): hold the Amiga in early boot, or set DF1 off.
- Released: fw-1.31.0 = 1.31.0+g0227ef61 (seq 176), merge 5773253a; OMV imported it. That merge's firmware CI failed on the TEST only
  (gcc's -Wsign-compare in test_pnet_probe.c; the Mac's clang passes it), fixed with the Library pane merge.

**The remembered Wi-Fi channel, and the key made here (2026-12-27, feat/channel-memory, firmware 1.30.1).**
Online ~2.05 s after start (1.28.0: ~4.5 s). Released as fw-1.30.1 = 1.30.1+g8ade2b5d (seq 169), merge fe6203b6; OMV imported it.

- **The WPA2 key (`net_pmk.c`).** Measured: the radio chip spent ~2.2 s of every join deriving it. This core does it in
  ~0.3 s and hands over 64 hex digits. Not stored; four networks' keys are kept in RAM. The Wi-Fi ROM main board gets
  this too (same source; it builds, not benched).
- **The channel (`chan_store.c`, flash sector -11, its own magic and CRC).** Saves a further ~0.65 s. Per saved network,
  written only when it changed, by core0 under the drive record's idle rule. Remembered at -70 dBm or better, forgotten
  below -76, so two access points of one name do not leave the board on the weaker one. Floppy and combined board only.
- **Fallback, inside the same attempt (`net_join.c`, `hint`/`unhint`).** Channel empty: full search after ~0.06 s. Thrown
  out or refused: full search. Silent for 1.5 s: dropped (up to ~1 s), full search. Joined but no address: the attempt
  ends as before and the channel is forgotten. Nothing stored, torn or damaged: full search.
- **Bench:** clean build 12/12 starts online. Fallback spikes (wrong channel in flash, give-up at 20..130 ms): 44/44
  joined, 33 of them by falling back. A real router changing channel, a refusal and the no-address case were not
  benched; the last two are host-tested in the join loop only.
- **The disk before Transfer (`first_poll_done`, main.c; A500 bench 2026-12-27).** In DF1 Network mode the board fetched
  Transfer's queue and then tried the still-starting Amiga for 10 s before its first poll: the disk fetch began at
  13.2 s, in the drive at 19.0 s. Now 2.3 s and 7.9 s (5.1 s of it the download). Not changed: later on, a try at an
  Amiga that does not answer still holds the poll, so a mount can wait up to 10 s.
- **A500 bench (board and Amiga restarted together over USB and PiKVM; a real power-on with USB unplugged
  passed later the same day, "quite near instant", not timed):** with the disk already
  in, Workbench 3.1 boots from DF0. Restarted together, the A500 looks at DF0 at ~5.5 s, finds it empty and boots its
  SD card: only quick boot is in time for a machine with a hard disk.
- **Numbers:** 1.28.1..1.30.0 are spikes and TEST builds (seq 162..168): never promote. The server refuses a lower
  version. Spike branches spike/join-channel, spike/channel-fallback: never merge.

**Online sooner after power-on (2026-12-27, feat/faster-join, firmware 1.28.0).** The operator asked for stored TLS session
tickets; measured first. Start to secure connection on the bench: 13.4 s (median of 7, 1.27 code) -> 6.1 s without
lwIP's address conflict check (8) -> **4.5 s with the first DHCP request repeated early (12 of 12, 4.45-4.54 s, always the
100 ms repeat that was answered)**. USB console restarts, not power cuts; one router (UniFi).
- `LWIP_DHCP_DOES_ACD_CHECK 0` (lwipopts.h). Cost: a device that took the board's address by hand is not noticed.
- `net_join_dhcp_*` (net_join.c, host-tested): repeats 100/300/700 ms after link up; `j_dhcp_repeat` runs lwIP's own
  request timer out (same transaction id) and puts its back-off back. Log: `wifi: link after .. address after .. (asked again N times)`.
- **Not built:** tickets (save ~0.1 s of a 0.33 s handshake, and need flash writes); remembering the channel (~2.9 s is
  scan + association; only if 4.5 s is still too slow). Spike: local branch spike/tls-tickets, never merge.
- **RELEASED 2026-12-27: fw-1.28.0 = 1.28.0+ga7893d77, seq 161**, first public firmware since 1.25.0, so it also carries
  quick boot, the DF0 write queue + writeFail and the setup page that keeps joining. Exact image on the bench board, 5 more
  starts at 4.45-4.48 s. OMV imported it the same day (its own import run by hand); no web-* tag, web code unchanged since 1.4.4.
- Review 2026-12-27: no blocker. Known: a router that passes frames only after 700 ms is asked again ~0.7 s later than
  before; a link that drops and returns within one attempt gets no new repeats; the device half has no host test. The
  Wi-Fi ROM main board shares lwipopts.h and the join code: compiled clean, not benched.

**Setup page keeps joining + failed joins reported (2026-12-23, feat/setup-keeps-joining).** Report: the bench board
several times ended on the setup page with its home Wi-Fi close by. Cause of the refused joins NOT proven (suspect: the
router holding the old association after a power cut); the setup page then stopped all joining for 5 minutes. Now
`portal_run_joining` (main.c) tries one saved network every 30 s with the AP up while nobody is on the setup network
(`portal_attended`), and gives way when somebody appears. Failed joins are counted per network with reason and stage
(air/auth/keys/address; join_log.c, RAM only by the no-flash-at-power-on ruling), sent as status `joinFail`, stored in
`devices.last_boot.join` (no migration), shown under Needs attention for a week when the page opened or 3+ failed.
- **Bench (1.26.0+gcb54dcc3, seq 152, WF_SETUP_TEST=8 spoils the first 8 joins of each start):** 6 failed joins, page up at
  91 s, two more failures, joined by itself at 194 s with the AP up, ~102 s after the page opened.
- **End to end (1.26.0+g24761619, seq 153, same switch, after the deploy):** joinFail stored in production, n 8, 177 s, page
  true. Board now on **1.27.0+g24761619 (seq 154, TEST notes, clean, NOT released)**. web-1.4.4 = 6ad84237, OMV updated.
- **Owed:** a phone joining the setup network during an attempt; a real refused start read back from `last_boot.join`.
- **Known:** a phone that auto-joins the setup network counts as somebody and holds the retries off (the 5-minute idle
  round still runs if it is silent). `not-found` takes the whole 15 s. A power cut before getting online loses the log.
- Verified: firmware host suite 88/88 (before the review fixes; the 3 touched tests rerun after, and with GCC -Werror),
  unit 4958 (17 load timeouts, those files pass with a longer limit), e2e devices-page, device-status, help 67/67.

**Current order (re-checked 2026-10-30).** The redesign roadmap (Phases A-C) is DONE (2026-10-23..27); library
sharing shipped 2026-10-28; **Files SHIPPED 2026-10-29** (merge ef711fb, §4-files below). Open, in order:
(1) **NET: volumes, phase 1 (read-only)** -- spec docs/superpowers/specs/2026-10-30-net-volumes-design.md. Step 1
(server + web against a fake board) DONE on branch feat/net-volumes (§4-net-volumes below; inert until a board sends
`reqAck`). Next, each merging on its own (spec §6): (a) Transfer 2.3 (protocol 3, FS-UAE), a plan first; (b) firmware
1.22.0 TEST build (the request queue beside xfer), a plan first; (c) the A500 bench (spec §7); (d) release, driver disk
with Transfer 2.3, README screenshots. **Phase 2 (writes)** -- spec docs/superpowers/specs/2026-10-31-net-volumes-writes-design.md:
SHIPPED 2026-10-31 -- server/web merged 5c440cfc (migration 0054 applied to production), Transfer 2.5 merged 2341529d (driver
disk 4b1cc536, 01485ce4), firmware 1.23.0 merged 4af240e6 and RELEASED seq 129 / fw-1.23.0; A500 bench 7/7 passed
(§4-net-writes). The three bench UI gaps fixed in 5b6b7ae4 (migration 0055 applied). The consistency list in §4-net-writes
is DONE 2026-11-01 (night run: staging ce5fa134, Transfer 2.7 + disk 026ed784, consistency 16a699ca with migration 0057,
help topic aa7090f2, send stalls + Transfer 2.8 + disk 184ca84b). Nothing open on the list but deferred minors.
(1c) **SHIPPED 2026-11-01 night (operator + Pillock asks):** NET: Makedir gives the drawer the Amiga's default drawer
icon -- protocol 6: Transfer 2.9 (`MKDIR <rid> <path> icon` -> CreateDir, then GetDefDiskObject(WBDRAWER) +
PutDiskObject unless <name>.info exists; a failed icon still answers DONE), fw **1.24.0 RELEASED seq 131 / fw-1.24.0**
(WEBADF 6 / READY 6, rxv=6, AR_MKDIR_ICON; below protocol 6 the board strips " icon" and sends a plain MKDIR),
server adds `drawerIcon` only at rxv>=6 (7c7dcb98; a first deploy failed on a scenarios.ts type, fixed 0b003a42).
Transfer 2.9 also saves a chosen/typed folder at once (Pillock's "files went to RAM:"). Transfer 2.10 (7ce1193b):
Project/About with the version (amiga/version.h feeds $VER too), the version in the screen title, NewLook menus
decided as hdpart does (gadtools V39+, DRIF_NEWLOOK pens, palette contrast). Driver disks: e427a3d7 (2.9) then
**4ad243e9 (2.10, current)**, e427a3d7 previous. Bench: FS-UAE write 33/33 and cx 18/18 on 2.04/3.1/3.2 (one 2.04
cx run failed its two first checks, the re-run passed: boot timing); A500: Makedir from Files -> IconTest.info
628 B, shown on Workbench (operator); About + NewLook confirmed by the operator. The A500 runs Transfer 2.10 from
SYS:Downloads/Transfer_3 (WBStartup has 2.9, updated by the operator). Next: the progress panel (spec
docs/superpowers/specs/2026-11-01-progress-panel-design.md, APPROVED by the operator); the header select-all
checkbox (Pillock; awaiting go).
(1d) **SHIPPED 2026-11-02 (night, unattended; operator asleep): the progress panel + Select all** -- merge 653fbf57,
live on production. Spec docs/superpowers/specs/2026-11-01-progress-panel-design.md (operator-approved), plan
docs/superpowers/plans/2026-11-01-progress-panel.md (7 tasks) + Task 8 (Select all, controller brief on the operator's
instruction). Subagent-driven: every task reviewed; fix rounds on Task 3 (relay re-created a move marker after Cancel --
fixed with a lock + settleMove refusing removal for a cancelled job) and Task 4 (unguarded localStorage accessor);
whole-branch review (opus) "with fixes": a Download finishing while the tab is hidden >2 min was lost -- fixed (the
store asks a watched job once on its own; a failed ask retries every 15 s, 5x; only a 404 lets go), plus expireStale
once per listing, per-job try/catch, relay reads the blob outside the lock, a placing file after Cancel queues nothing
(also for a plain copy's lone last file: controller fix 2a9aa9b8), dialog/help wording. Final runs: unit 4248, DB 386,
e2e 62 (transfers-panel, net-writes, files, net-volumes(+mobile), net(+mobile), stash). No migration (a `size` key
in a get's target; a remote_requests row kind `cancel`, status done, never served). **A500 bench PASSED 2026-11-02**:
Makedir Workbench:Monkey1 (+ Monkey1.info, protocol 6 on prod), Select all on Monkey Island Disk 1/Rooms (8 files,
642 KB), Copy -> card "1 of 8 files · 191 of 642 KB · about 1 min left", bar 29 %, pill "1 job · 29 %"; Cancel the rest
at 2 of 8 -> "Cancelled: 2 of 8 copied", card kept with a close; the Amiga held exactly sample.dat + music.dat, the
in-flight disk01.lec left nothing; then Monkey1 deleted (shown in the panel too). Finding: a whole Monkey Island disk
can't be copied in one go -- the board's send queue is capped at 32 files / 16 MB ("The board's queue holds 32 files /
16 MB"); Disk 1 has more files than that with its drawers. Deferred minors and every ruling: the ledger
.superpowers/sdd/2026-11-01-progress-panel/progress.md in the (removed) worktree is summarised here: cancelled-move count
includes delivered-unsettled rows; Queue cancel takes all job-less waiting rows; an idle visible page doesn't see a job
started on another device until reload; panel above the phone search scrim; same result text twice is announced once.
Posted to Pillock (Discord WifiFloppy thread, 2026-11-02 01:33, as screemo, on the operator's instruction): the drawer icon
(fw 1.24.0 + Transfer 2.9 via Install), the folder auto-save, Transfer 2.10, the progress panel, Select all, and the
32-file queue limit; asked him to test (A600 too).
(1e) **SHIPPED 2026-11-02: big copies (merges 934703fe, a8bb2946, 8f89658e; spec docs/superpowers/specs/2026-11-02-big-copies-disks-as-folders-design.md).**
Queue limit 1,000 files / 128 MB; DSK and TTL rows copied onto a volume as drawers named like the rows, at most 8 disks at once (no icons, no title folder; a TTL's disks go straight
into the destination; Move refused); "Up one level" row replacing the title bar's arrow; the five panel minors. No migration, firmware, Transfer or driver disk change. The final
review also fixed: queued names count as clashes; Copy waits while the other pane opens a place (it went to the parent); a failed card stays past the server's 2 minutes; rows past
24 h read as expired; the board's queue read lists 32.
**A500 bench 2026-11-02, driven through the PiKVM on production (Kickstart 40.63, Workbench 40.42):** the network was down after power-on, `AddNetInterface eth0` brought it up. Makedir `Monkey`, go in; Copy stayed disabled while the drawer was read. Copy Disk 1: drawer `Disk 1`, 36 files + 6 drawers, 812,430 bytes, names, sizes and protection bits identical to `xdftool list` of the ADF (`Disk.info` included, 306 bytes), 3 min 20 s. Copy again: clash dialog, Keep both gave `Disk 1_1`. TTL row with Skip on Disk 1: `Disk 2`-`Disk 4` directly in `Monkey`, one card, names and sizes as the ADFs. Up row: a real double-click went up one level; none at a root. Kept cancel card outlived 2 minutes.
**Cancel found a bug, fixed (eba4ae1b):** "Cancelled: 10 of 36 copied" with 11 whole files on the Amiga: the board already held `c/Makedir` when Cancel marked its row, and its done got a 409. A delivery reported for a cancelled row now counts. The second cancel was exact (14 of 971, 14 files, no partial), and so was a third after the fix (1 of 73, a larger file in flight left no partial); the late-delivery race did not recur there, so only the DB test proves the fix for that case.
**Timing, hosted:** 8 disks, 971 files, fresh: 10.4 s (`maxDuration` 60), so `COPY_MAX_DISKS` stays 8. 9 disks refused in 0.28 s. 8 disks of about 1,990 files refused `queue_full` in 1.6 s, nothing stored.
**Measured:** the rise in per-file time was the rows in Transfer's window, not queue length; fixed in 2.13 (below). The card's estimate is far out early on small files ("about 28 min left", real about 3 min). A pane's "Sending n of m" lags the card by minutes during a copy ("read 4 min ago"). A refused Copy clears the selection.
**`Disk.info` (operator, 2026-11-02):** good; Workbench hides it by default and it shows only with `dir` in the Shell, so no special case is needed. The bench is closed.
**Owed:** iOS Safari double tap on the Up row; NBSP re-announce with a real screen reader; a disk with an empty drawer on a copy over 60 s (`expireStale` could fail its `ensure`, unproven). Test leftovers on the bench Amiga, not deleted: `Workbench:Monkey` (Disk 1-4, Disk 1_1) and `Workbench:BenchTiming`.
**e2e, flaky at their limits against the production DB:** `transfers-panel:98` failed 2 of its last 3 runs, `:122` once (passed alone), `send-to-amiga:83`, `files-net:48`, `files-net-writes:137,424`.
**Known, left on purpose (rulings):** Transfer never lists volume rows (`rx_path_ok` rejects `:`), so a copy onto a volume shows no waiting list, only a receiving row and done rows up to 96; a damaged directory refuses the disk;
`volumeToVolume` still checks only the listing for clashes though help says "there or coming"; left edge goes up two levels on a double-click; "Cancels all N files" counts plain Queue rows only, as approved; poll still reads a job's rows whole once (about 140 KB/s at 1,000 rows, estimate; aggregates would cut it).
**DONE 2026-11-04 (see Small fixes below):** a job that fails while its tab is hidden, finishing more than 2 minutes before the person returns, gets no card: in `take`, for a job that was running and is absent from the answer, call `loadOne` and add it if not clean.
**Minors left:** a hidden tab keeps an old account's kept card across a sign-in elsewhere; a stale Keep both/Skip answer if the drawer lands while the dialog is open (`files-manager.tsx:1069`); an orphan `sent` listing can show a one-off timeout after M-2 (`latestFor`); a waiting write can run late when a board returns (`takeWaiting` has no age check); two tabs can overshoot the queue limit; `files-net-writes:198` fails on master and before part 1 (Copy says "Select something first" after a row click: a pane reload seems to drop the selection, unproven); `files-net:48`, `send-to-amiga:83`, `transfers-panel:98`, `files-net-writes:137,424` run close to their limits against the production DB.
**Transfer 2.11 SHIPPED 2026-11-02 (merge a9a23d50):** whole names in the window (name column 30, narrower only without room), shown on the A500 with a 30-character name; driver disk 2a5a80e5 uploaded and read back, 4ad243e9 previous. Emulator on the final binary: write 33/33 on 2.04, cx 18/18 on 3.2, send 29/29 on 3.1 (its version check was stale since 2.8, fixed). Files onto a volume stay out of the window: a build listing them was reverted (2676b420), so no waiting list or rollover on a volume copy; it was wrongly blamed for the stall, and could be retried now that the list draws cheaply. The A500's WBStartup holds Transfer 2.8 and SYS:Tools 2.10: Install from the new disk updates them.
**The copy stall: FIXED in Transfer 2.12 and 2.13 (merges 2f345c89 and this one; driver disk 6003773e current, 49d45f6e previous, 2a5a80e5 and 4ad243e9 older).** Symptom: a file sat at "receiving 0%" and copies stopped for up to 5 minutes, then recovered; also seen as "Amiga gets sluggish". Trigger, reproduced on demand on the A500 with a board USB log (`/dev/cu.usbmodem1401`, the reader must raise DTR): **Transfer's own window being the active window.** Stopped within seconds of activating it and resumed after deactivating it, twice; every earlier stall had the window active; the long clean runs had a Shell active. Cause in the code: `LISTVIEWIDCMP` brings `IDCMP_INTUITICKS`, sent only to the active window, about 10 a second, each waking `WaitSelect` into `on_signal`, which ended with a full `relist`: 96 sprintfs and a list redraw, 10 times a second, on a CPU shared with the driver and the stack. Fix 2.12: `& ~IDCMP_INTUITICKS` (test tools/receive/gui-idcmp.test.ts; holding a list arrow no longer repeats). Fix 2.13 (the operator's idea): the list draws at most every 5 s, at once for the person's own actions, from its own `lines`, rebuilt only when drawn. **Measured, A500, window active, 237 small files:** 14 min 46 s, no stall, longest gap 12.5 s, 3.1 s a file early and 3.8 s after 100 (before: 3.8 s rising to 6.7 s). WinUAE, 130 files: flat 35 ms (before: 80 ms rising to 214 ms, flat at 96 rows). **Not proven:** why load stopped the link outright rather than slowing it. WinUAE with the old build (emulated sockets, 68020) slowed but did not stall, so the full stop needs the real stack and driver. Tell that apart only if it recurs. Pillock's A600 and Chris's report may be the same stall (the operator recalls the GUI open on the A600): unconfirmed until they re-test. Wrong turns recorded so they are not repeated: the volume list and a ping from the Amiga each looked like the cause on too few samples. A window repaint was checked (covered by a Shell, the list came back), not by a drag. The reviewer's left-overs: `relist` at the end of `on_signal` marks dirty on every signal (one spare draw per 5 s during interaction, harmless); a list row can read "receiving" for up to about 6 s after it failed.
**A500 state (2026-11-03):** Install from disk 6003773e ran on the A500: Transfer 2.13 in SYS:WBStartup, SYS:Tools and C:, and it started by itself after a soft reset (a power-on not seen). A 58-file disk copied with the window active: no stall, average 4.4 s a file. `eth0` still needs `AddNetInterface` after a reset. Bench leftovers, not deleted: `Workbench:BenchTiming`, `Workbench:Monkey` (now with ModulesA500_3.2), SnoopDOS's files in `SYS:Downloads`.
**Self-host 2026-11-03: web-1.3.0** tagged on 4f448d4b (image 1.3.0 + latest), OMV pulled and healthy, disk 6003773e, firmware 1.24.0 offered. Not run on OMV: an actual copy. Operator: ask periodically about syncing; tag only after the master image for that commit is green.
**NFC 2026-11-03:** the Si512 on the bench was absent because it was not connected or seated; no firmware bug found. Once connected it answered with no reboot, the boot scan (`i2c_addrs`) staying stale until the next boot. A Next card read twice; the operator wrote and tapped a disk tag (Ray of Hope 2 mounted); present across a 20-minute watch. It went on with the board powered, so hot-plug stays a suspect. The operator is leaving it powered for days. Owed: the module's temperature. Skipped by the operator: NTAG (no stickers), round blue tags.
**Small fixes 2026-11-04 (feat/small-fixes):** a job that failed in a hidden tab keeps its card (asked for on its own, `keepCard`; Queue cards excluded); the estimate takes the shorter of bytes and files once 2+ files ended in the window and 2+ remain; a reload lets picks go at its start and keeps rows picked meanwhile (`load keep`), and a refused or wholly failed op keeps its picks, which was also files-net-writes:198; a pane following a copy reads `follow=1` (`lastAnswer`: newest answer of any age, stale included, no ask of the Amiga), a normal load once marks end; a copy between volumes counts names still coming as clashes. e2e: the fake board stays seen past the online window (`boardStaysSeen`), which was behind the late-test offline failures; `files-net-writes:137` count step 6 s; `send-to-amiga:83` budget 90 s. **Firmware 1.24.1 RELEASED seq 132 / fw-1.24.1 (2026-11-04):** the site's slow "Transfer is running". Measured on 1.24.0: 3 to 47 s from starting Transfer (the earlier "a couple of minutes" did not reproduce), from a 30 s retry that waits out the 25 s long poll. Now, while the driver has read the status cylinder in the last 10 s (`as_set_amiga_live`), the retry is 15 s and the long poll is cut when it is due (`as_reconnect_due`, `g_poll_held`: the poll only, never a preload the same interrupt guards). Measured on the A500: 11, 10, 6 s. Cost while the driver runs and Transfer does not: a TLS reconnect (about 430 ms) every 15 s, seen in the log with no hot loop. Amiga off: unchanged. Regression on the build: 9 files copied in 47 s, a DF0 mount and eject. Self-hosts import it by the daily firmware job. web-1.3.1 (46de35fd) is on OMV. Transfer 2.13 also seen starting by itself from WBStartup after a power-on. The panel's `transfers-panel` specs passed 4/4 unchanged.
**Pillock's user-group report, 2026-11-14/15 (Discord WifiFloppy thread; operator: "do 1-4"):** told 2026-11-15 17:52 (edited 17:58) as screemo that all four are being worked on.
(1) **Setup page errors** + (2) **up to 4 saved WiFi networks**: branch `feat/wifi-networks` c4318a99, unmerged, host suite green (107,549 checks), device build compiles, never run on a board. Operator rulings 2026-11-15: a 5th network is refused ("remove one first"); a rejected pairing code wipes all networks; up to ~3 min before the portal opens with 4 saved. Known gaps: a captive-portal venue network verifies and gets saved, then the board cannot reach the server; a runtime WiFi drop does not switch to another saved network; WPA3-mixed join mode untested. Whole-branch review running; bench owed (field-board upgrade keeps its network, add/remove from a phone, which message a 5 GHz-only and a WPA3-only hotspot really give).
(3) **Add files to <disk> on a phone SHIPPED 2026-11-15 (merge 051b6d7e, Vercel green):** below lg, inside a disk, a button opens the phone's picker and the drop review for the folder shown; before, the only picker put files in STASH:. e2e files-add-files.mobile 3/3. Left: the review screen still says "drop more" and shows "/" on a phone; the `Disk 1` crumb still reads like a folder. `help.spec` "the help button does not trigger the control beside it" looks for Display on /devices, which the simpler Devices card moved -- likely failing on master, not fixed. **web-1.3.10** tagged on 18374c42 (with the 8f754e03 scrollbar fix), release image green; OMV pulled 2026-11-15, healthy, migrations up to date, new text in the build.
**Pillock follow-up, 2026-11-15 18:06-18:16 (Discord, notes taken, nothing built):** he'll check the hotspot's DHCP settings once unpacked. Clarified the files confusion with a phone screenshot: he made a new ADF "Mouseski" (title "Mouseski Keyboard"); in Files the title holds one row `DSK Disk 1`, so he thought WebADF had made a folder "Disk 1" and put his files "in" it -- on the Amiga they were in the root (correct: Disk 1 IS the ADF). He says ADFs he downloaded "just have the files in the root on WebADF" (not verified: Files has no one-disk shortcut, `src/lib/files/` -- every title shows its disk rows; he may have reached those through a disk page's Browse). So the root cause is the title -> disk level reading as a folder, not the phone. Candidates: a title with exactly one disk opens straight into that disk in Files (crumb `LIBRARY: Mouseski Keyboard` + floppy sign), and/or the disk row reads as a disk image ("Disk 1 · ADF, 880 KB") not a folder. The floppy crumb (8749df8c) helps once inside, not at the title level. FIRMWARE_BENCH_ORGS: Pillock's org REMOVED 2026-11-15 at the operator's request (production now = WifiFloppy1's org only, sensitive, redeployed); re-add when he should get TEST builds again.
(4) **PaulaNET on a hotspot got 169.254:** read-only diagnosis (not proven on hardware): the hotspot likely leases by MAC alone, offers the Amiga the board's IP, and `pnet_sort.c:81` drops that ACK, so AmiTCP_NG times out (~30 s) and falls back to link-local; ports 49152-65535 overlap fully between lwIP and AmiTCP_NG. The track arrow flipping during the wait is normal driver traffic. **Operator ruling 2026-11-15: hybrid, with one IP** -- keep today's design; when the clash fires, the board answers the Amiga's DHCP itself and the Amiga shares the board's IP. Branch `feat/paulanet-shared-ip` in progress.
**Files follow-ups SHIPPED 2026-11-15 (merge 8749df8c, Vercel green):** the phone drop review has Add more files and names the destination as the button does ("Empty · Disk 1/Docs", at every width in Files; the Browse page keeps "/"); the disk crumb carries a floppy outline (`disk-crumb-glyph.tsx`, sr "disk Disk 1") in the pane and Copy to; help.spec's beside-a-control test now uses Board settings › Display. Failing on master too, not fixed: `archive-drop-folder:286` (expects 4 grid rows, gets 5 -- likely the Up row), `files-settings:484` (Replace + drag/Move times out). Not in web-1.3.10.
**Firmware branches 2026-11-15:** `feat/wifi-networks` 5970b0b2 (two reviews + fixes; token-only pairing with an empty code is BAD_CODE locally; last-joined is RAM only; ~+404 B static) bench-ready. `feat/paulanet-shared-ip` 8a77cb46 bench-ready (SEED enters shared mode once the board has an address; the Amiga sending from its own non-169.254 address exits it; DHCP reply grows to fit any client-id; AmiTCP_NG ports verified 49152-65535 only, `in_pcb.c:294-316`). Bench blocked: Pillock's org is in FIRMWARE_BENCH_ORGS, so a TEST build would be offered to his board -- operator to choose.
**Bench 1.25.0 TEST 2026-11-15 (bench/wifi-pnet = master + feat/wifi-networks 99a87b57 + feat/paulanet-shared-ip 8a77cb46, WF_JOIN_TRACE on; seq 134 g5cdd8e27 FAILED, seq 135 g08a6b52e CONFIRMED on the bench board):** seq 134 could not join the home network on real hardware (rounds TIMEOUT/NO_ADDRESS/TIMEOUT, portal "Setup needed"), never confirmed, TBYB reverted to 1.24.2 after 300 s -- twice; cause read as the pre-join drop (cyw43_wifi_leave on a never-joined station; its late DISASSOC zeroed the new join's state). 99a87b57 drops only when something is held. seq 135: single-network record from 1.24.2 loaded, joins every boot (~26 s; this router's DHCP is slow -- 1.24.2 also ~25 s), confirmed; heap low-water 24,576 with TLS held (floor 20,480). PaulaNET at home: AddNetInterface eth0 -> 172.16.10.214 in <10 s, board .213, `distinct clash 0`, no shared mode; ping 8.8.8.8 3/3; web Send to the Amiga delivered bench125.txt to SYS:Downloads in ~3 s, content intact. NOT yet run: the setup page (needs the home network absent -- there is no way to open the portal on demand), add/remove a network, 5 GHz-only / WPA3-only messages, shared IP on a phone hotspot. Trace (WF_JOIN_TRACE) must be OFF for any release build.
**Disk rows read as disk images SHIPPED 2026-11-15 (merge 9803770c, Vercel green; operator chose this over opening one-disk titles straight into the disk):** a title's disk rows show the floppy sign + "Disk 1 · ADF, 880 KB" (phone inline; desktop "Disk 1 · ADF" + Size column, which used to show "—"); HD ADF 1.76 MB, HFE by size; `src/lib/files/disk-row.ts`; also the Copy to picker; sr "disk image Disk 1, ADF, 880 KB". The library stores only adf/hfe (ADZ/DMS/DMZ unpack on add). e2e files 20/20, mobile 17/17, disks-as-folders + files-2.mobile 7/7, files-2 14/14. In **web-1.3.11** (tag on f51c3c23, with 8749df8c); OMV pulled 2026-11-15, healthy, migrations up to date.
**Wi-Fi networks in Board settings SHIPPED to web 2026-11-15 (merge 0e799d5d, migration 0060 applied to production, Vercel green; e2e wifi-networks + devices-page 45/45 vs production):** firmware part unreleased. Bench 2 (bench/wifi-pnet-2 = 0e799d5d + feat/paulanet-shared-ip, TEST seq 136 1.25.0+g17a6f5ec, WF_JOIN_TRACE on), installed on the bench board after Ctrl+Alt+Del of the A500 (PaulaNET held the OTA): trial boot joined first attempt (12 s) and bought; the confirmed boot then got AUTH+LINK but never KEYED every 5 s for ~6 min (portal opened at 46 s, rejoined at 373 s) -- the same as 1.24.2's 345 s after its revert, so read as the router holding the old association when the same MAC reconnects seconds after a reboot; candidate fix: cyw43_wifi_leave before the firmware's own reboots (not built). Board settings: lists wayfart "Connected now", no Remove for the only network; Add a network -> AP wifi-floppy-6A38 up beside the station, TLS kept, instruction 1 ok, "open until 23:32" + steps; Close setup page -> closed, instruction 2 ok, board online throughout. Not yet: a phone/computer on the setup Wi-Fi, adding a hotspot (Save check + return), Remove of a second network, throughput after a check, shared IP on a hotspot.
**Bench 2 FAILURE, second Add a network (2026-11-15 ~22:30):** AP up beside the station; at the next new TLS connection every DNS lookup failed (`tls: DNS call refused (code -101, detail -1)`, dns_gethostbyname ERR_MEM) for the whole 10 min -- the board was offline to the server; an Android phone joined wifi-floppy-6A38 and Save "didn't do much": core1 serviced the portal only between its 30-60 s failing retries. Read as MEMP_NUM_UDP_PCB at lwIP's default 4 vs ~5 UDP users with AP+STA (DHCP client, DNS client random-port pcbs, SNTP, portal DHCP + DNS servers). After the page closed the board was back online at once (TLS up every ~60 s). Fix in progress on feat/wifi-setup-online-fix: size the pools for AP+STA, service the portal during network waits, log pool failures. Operator UI note: on the phone Save and Done stack directly below each other with no explanation -- Done must sit apart with a line saying it closes the setup page. The online setup page must NOT reach a release until this is fixed and re-benched (master's firmware has it; no release cut).
**Bench 3 follow-ups, 2026-11-16 (branch `feat/trial-keeps-joining` off master; unmerged, no firmware published):** (1) an OTA trial that fails 3 join rounds now keeps joining (fresh rounds, `trial: no network yet, N s to the deadline -- joining again`) until FW_TRIAL_DEADLINE_MS instead of opening the setup page (`fw_trial_keeps_joining`: trial AND revertible AND before the deadline; a USB-install trial and a normal boot open the page as before). (2) `fw_trial_leave_budget_ms` gives the full 1000 ms once the deadline has passed; 0 only in the last 5 s before it. (3) The long log lines are split or shortened to fit WF_LOG_MSG (87 chars): `portal: AP ... up` + `portal: pcbs udp n/8 tcp n/8; ...`, the `lwip:` pool line, the portal setup-failure line, `wifi: checking` / `wifi: leaving`, the check's summary. (4) `fw_rom_service` now flushes stdio and waits 50 ms after its log drain before `rom_reboot`, so the last lines (`wifi: left the network before rebooting`) reach the console. No static RAM change.
**Bench 3 2026-11-16 00:13-00:40 local (bench/wifi-pnet-3 = master 77521a14 + feat/paulanet-shared-ip; TEST seq 137 1.25.0+g7a850e0e, join trace on; CONFIRMED on the bench board after a second install):** online setup page opened from Board settings (instruction 4 ok), stayed open the full 10 min and closed itself ("its time is up"); 0 `DNS call refused`, 0 allocation failures, board checking in throughout (last_seen 23:38:42 UTC, setup_until cleared by its close report). Not shown: a NEW TLS connection while open (none logged in the 10 min, though one per ~60 s before -- kept-alive or lines dropped), Save/Done promptness (needs a phone), pool counts (the `portal: AP ... up` line is cut at the log's line length -- shorten it). **Router lockout, open question:** the first bench-3 trial (installed from g17a6f5ec, which has no leave-before-reboot) got AUTH+LINK but never KEYED every ~5 s, opened the portal at 45 s and reverted at 5 min; its revert boot (which left the network first) joined in 12.7 s. Second install: trial joined at 28 s and bought; the bought boot was locked out again for ~6 min (no "left the network" line seen before the buy reboot -- the board reset within a second of its last log line, so unknown whether the leave ran). 1.24.2 showed the same ~6 min after its own revert on 2026-11-15. So: a quick reconnect of the same MAC to this router (wayfart) is sometimes refused at the 4-way handshake for ~6 min; the leave is not proven to cure it. Design gap regardless: a TBYB trial opens the portal after 3 failed rounds (45 s) and does not retry until the 5-min portal idle timeout -- i.e. the revert deadline; a trial should keep retrying rounds until its deadline. Also: fw_trial_leave_budget_ms skips the leave past the deadline (seen when a trial confirmed at 386 s) -- past it, skipping protects nothing.
**Bench 4 2026-11-16 ~00:50-01:05 local (bench/wifi-pnet-4 = master 633217c4 + feat/paulanet-shared-ip; TEST seq 138 1.25.0+g38c2cb49, join trace on; CONFIRMED, online):** installed from g7a850e0e (which has leave-before-reboot): `wifi: left the network before rebooting (update)` now reaches the console (stdio flush works); the trial joined in its second attempt (27 s) and bought; the bought boot joined in its FIRST attempt (13.5 s) -- no ~6 min lockout. Every lockout seen so far followed a reboot from a build without the leave, so the leave very likely cures the router refusal; one clean run, not yet a pattern. (The two serial recorders overlapped this run and split the log; use one recorder at a time.) Bench board left on bench 4 for the 2026-11-16 phone/hotspot tests. **Router answered 2026-11-16:** wayfart is UniFi -- a Dream Machine (controller/gateway) and two UniFi APs. Reading (not measured): the ~6 min matches hostapd's default station inactivity timeout (300 s); a board that reboots without deauthing leaves a stale association on the AP, and a protected (PMF/802.11w) or 802.11r network may refuse the same MAC's new handshake until it expires -- which is what leave-before-reboot removes. To measure if it recurs: the UniFi Network client page for 28:cd:c1:19:6a:38 (connection history/events) at the time of a refused rejoin, plus the SSID's PMF / Fast Roaming (802.11r) / BSS transition settings; also which of the two APs the board was on before and after.

**Phone/hotspot bench 2026-11-16 (bench 4 firmware, serial7.log):** Android on the setup Wi-Fi: Save first did "nothing" -- DF1 was Network, so the page refused Save with the PORTAL_HOLD_NETWORK box, easy to miss on a phone (FIX OWED: grey Save, reason beside it). With DF1 Off: Save -> checking Skottens (iPhone hotspot) joined 12.5 s, saved, back on wayfart 12 s later (first attempt, no lockout), page back up; Done closed the AP at once; Board settings lists Skottens. UniFi Block of the board did NOT drop its link: TLS timeouts / DNS failures forever, no fallback (FIX OWED: server unreachable N min on an up link -> next saved network, with care not to flap). A power cycle while blocked: wayfart refused x3, Skottens failed twice (iPhone hotspot not advertising until its settings screen is open) then joined at 53 s (172.20.10.2). PaulaNET on the iPhone hotspot: the Amiga got its OWN lease 172.20.10.3 (distinct mode; shared-IP not exercised), ping 3/3, Transfer send 256 KB delivered in ~52 s. Stale seed seen: `Amiga address 172.16.10.214 from the server` after joining the hotspot. **Operator ruling 2026-11-16: one IP is the DEFAULT** -- the board takes one DHCP lease and the Amiga always shares it (two IPs is a non-standard setup to require). Work started on feat/paulanet-one-ip (from feat/paulanet-shared-ip + master). **One-IP bench 2026-11-16 (feat/paulanet-one-ip; TEST seq 139 08653b96, 140 fe57d478, 141 b4cb6820 after two review rounds; serial7/8.log):** home: Amiga DHCP answered by the board -> 172.16.10.213 = board, log SHARED, ping 3/3, 256 KB send via 169.254.77.2 in ~36 s. iPhone hotspot (seq 141): Amiga got 172.20.10.2 = board (dhcp 1/1/0), ping 3/3, 256 KB in ~33 s (two-address mode this morning: 52 s). NOT yet shown: the live network switch (DOWN pulse -> AmiTCP_NG re-DHCP) -- the board never moves while running (below), and a board USB power cycle reset the A500 (shell gone, eth0 unconfigured), so the Amiga never kept an old address across a move. **Found: no fallback while running** -- with the hotspot switched off the link stayed DOWN for minutes and the board never tried wayfart (saved networks are walked only at start-up); same family as the UniFi-block dead-link gap. Fix in progress on feat/wifi-fallback (from master). Also seen twice: the first boot after an OTA update failed wayfart's first join (codes 4/5) and no `left the network before rebooting` line was logged on the update path -- check the leave runs on the OTA reboot. **Live network switch PASSED 2026-11-16 13:0x (bench/oneip-fallback b0080586 = master + feat/paulanet-one-ip b4cb6820 + feat/wifi-fallback bb89103e, TEST seq 143; serial8.log):** UniFi Block on wayfart, DF1 Off, Skottens on: OLED Wi-Fi glyph struck through (operator: hard to see -> double cross ordered), `no answer from the server for 135 s` -> scan `8 results, saved in range 0x3` (scan fix works; e92807d8's associated scan heard nothing in 0.6 s) -> joined Skottens 1st try, online 1 s later. Then DF1 Network, Amiga reset + AddNetInterface -> 172.20.10.2 (shared). Unblock + hotspot off with the Amiga up: `no link for 35 s on Skottens` -> scan 33 results 0x1 -> Skottens 1 (fail) -> wayfart 0 -> `now on wayfart at 172.16.10.213` -> `link DOWN to the driver once (1)` -> AmiTCP_NG re-DHCPed by itself (dhcp 2/2/0, down 1/1, stale 1, no second pulse) -> ping 3/3 (ttl 54 = home path). The one-IP re-lease assumption is now proven on the bench A500. Round-4 review fixes for feat/wifi-fallback in progress (link-down quiet scan = empty, page-chosen no_return scope, stage deadline, display.wasm cache-bust, double-cross glyph). **SHIPPED 2026-11-16:** feat/paulanet-one-ip (d55c4915) + feat/wifi-fallback (d90b1e04, through 8ad7a5e9 after five review rounds: scan fix, 2-min no-answer move per operator, OLED bold X per operator, return-to-earlier rules, page-choice index) merged; master 156d9e11 sets FIRMWARE_SEMVER 1.25.0; **firmware 1.25.0 RELEASED seq 146 / fw-1.25.0** (WF_JOIN_TRACE OFF); Vercel production READY; **web-1.3.12** tagged, OMV pulled, healthy (help text grep'd in .next). Final bench on TEST seq 145: bold X clear (operator), block -> Skottens in ~2 min (first Skottens join failed code 3 in <4 s right after the scan -- watch), hotspot off -> wayfart after 6 tries (UniFi still releasing the unblock). Release install on the bench board: trial joined, buy reboot logged the leave, then the bought boot was refused by wayfart for ~6.5 min (3 rounds, portal, rejoined at 403 s after the portal idle timeout) -- the UniFi lockout again, after a heavy block/unblock/restart session; watch whether it recurs after quiet updates. e2e for the merged web parts (help text, display.wasm loader) NOT yet run -- port 3100 was busy with the Files agent; run devices/help specs when free. **Later 2026-11-16:** firmware CI was red on 156d9e11 (host tests only: GCC -Werror format-truncation in device_client.c net_tail, maybe-uninitialized in pnet_shared_dhcp_reply) -- fixed 2ab6922a, CI green; reproduce GCC locally with a `cc -> /opt/homebrew/bin/gcc-16` PATH shim. Released 1.25.0 binary unaffected (fixes ride the next release). e2e on merged master: help/help.mobile/display-layout 22/22, devices-page 43/43. **feat/files-single-disk SHIPPED (ebab8e39, web-1.3.13 tagged, OMV pulled, healthy):** operator ruling after Pillock's "why does Disk 1 exist": a one-disk title opens straight into its files (title crumb skipped by Up/Parent/Backspace, URL switches to the disk), Create ADF labels the disk after its title/volume (existing disks untouched), AmigaDOS name checks (30 chars, no : or /, Latin-1) on create and both rename fields with the reason shown; renaming disk 2's volume no longer renames a multi-disk title. Files e2e 71/71 across 9 specs + create-adf/files-strip 17/17. Pillock answered in the thread (3:30 PM). Note: an existing 'Disk 1' label does NOT follow a volume rename (only matching or empty labels do).
Cathers (A4000D) install hangs 2026-11-15: his own CF card (it hung installing from his Gotek too); his board's last boot was a power-on, no error.
**Fitted as 2026-11-11 (master d57e2194, migration 0058 `devices.fitted_as`):** Pillock asked what happens in an external case. The board never picks its number: the cable's select line does (external port = SEL1, and it has no SEL0, so the board cannot detect DF0). So a Board settings choice, Inside the Amiga (DF0) / External drive case (DF1), names the drive everywhere (`mainDrive()`, src/lib/fitted-as.ts: MountChoice.mainDrive, Hold.drive, DriveChip.drive) and keeps the second drive Off (External switches it off via saveSecondDrive; second-drive PATCH answers 409 `external`). Server-only, no firmware. e2e fitted-as 3/3, second-drive 21/21, devices-page 40/40. Pillock told on Discord. **web-1.3.7 tagged on d57e2194, image green; OMV NOT yet updated (not reachable from here 2026-11-11): pull, check `migrations: up to date` and the `fitted_as` column.** Not tried on hardware: a board in an external case. **Drive numbers 2026-11-11 (master d918b6c8, migration 0059 `devices.drive_base`, replaces Fitted as the same day):** operator: wedges have DF0 inside and DF1-DF3 outside; big boxes sometimes DF0 + DF1 inside and DF2 + DF3 outside. Board settings now asks DF0 + DF1 / DF1 + DF2 / DF2 + DF3 / DF3 only; the second drive is always the next number and stays usable except at DF3 (saving DF3 turns it off; second-drive PATCH 409 `no_second_drive`). Texts written for DF0/DF1 are renamed where shown (`nameDrives`, src/lib/drive-numbers.ts); MountChoice.secondName, DriveDevice.second. A base > 0 with no select seen on the second input says the case or cable may not pass that line. `fitted_as` is unread, to drop in a later migration (0059 copied 'external' to 1; none existed). e2e drive-numbers 3/3, second-drive + library-mount + files-strip 33/33, devices-page 40/40, game-detail 15/15. **web-1.3.8 tagged, image green; OMV still on web-1.3.6, update pending (pull gets 0058 + 0059).** Pillock was told about Fitted as at 11:13; that message is now out of date.
**Files-strip drop failures, solved the same day:** not a hang. The batch answered 200 in 5.1 s; the review-close wait was 5 s. Cause: the operator on 5G, about 120 ms per database round trip and 400 ms to Blob. Test budgets widened (review close 15 s, the collection test `test.slow()`); files-strip 7/7. No product change.
**Simpler Devices card 2026-11-12/13 (master ee1e5da8, web-1.3.9, OMV updated):** operator: the card overwhelmed new users. Second drive collapsed behind a caret (mode in one word; the DF1 disk line and a Network board's Transfer box stay; replaces the phone-only Change second drive; `initiallyOpen` for unit tests); facts in words (Network Wi-Fi/Not connected, Signal Good/Fair/Weak with dBm in the title, Firmware without the build suffix; online Firmware spans both columns, Last seen only offline); `Update to <version>` on the card (password dialog for that board; ticks only with 2+ updatable; the banner states the release, no button); empty drive: no switch, `Choose a disk`; Get started (3 steps) until a board's first disk (signal: no desired/mounted disk and lastDiskId null; Dismiss per device in localStorage); one amber Needs attention strip with Details; Display (Change display) and This board (full firmware, MAC) moved into Board settings. Help boards/display updated. e2e: devices-page 43/43, devices-firmware 14, display-layout 15, devices-card-layout 4, second-drive 25, drive-numbers 3, live-state 6, mobile 14, c7-phone 33/34, contrast 23/25. The 3 failures are outside Devices and not confirmed on master: C7-11 expects 21 help topics (22 exist, none added here), contrast Files 2 (Show .info 1.14:1) and Files STASH ("from Bench"). **web-1.3.9** tagged, release image green; OMV pulled: 0058 + 0059 applied (backup taken), app healthy, new text in the build.
**Rev E routed, 2026-12-04 (operator: "add it for rev E, include the sterling module footprint, replacing the rm2. Start routing it now"; kavanoz on Discord: the motherboard floppy header and EXT DRV should swap, or the motherboard cable covers the other header; operator: "you are free to move things around"):** branch `feat/rev-e` (worktree `.claude/worktrees/rev-e`), `wifi-floppy/hardware/rev-e/README.md`. Rev D with:
- **The Sterling-LWB+ 453-00084 as M1**, keep-out end on the south-east board edge; footprint from datasheet figure 19.
- **J1 FROM MB and J5 EXT DRV swapped.** Only pins 1, 10, 12 and 33 differ between them, so four links were re-routed.

Datasheet section 10 says the module will not boot without 32.768 kHz on pad 19. It is fed from GP24 (GPOUT2), net WL_32K.

**GPIO changes (firmware must follow):** the radio GPIOs are re-ordered so the LWB+ routes flat: GP21 CLK, GP22 CS, GP23 D, GP24 32K, GP25 ON. BUZZER moves GP21 -> GP17, ACT_LED GP22 -> GP20, and GP29 is free.

Other calls:
- VDD_VIO (pad 20) is on +3.3V directly; L2/C31 feed only VDD_3V3 (pad 5).
- BT_REG_ON stays tied to WL_REG_ON, by a back-layer jumper under the module.
- VSYS's back run moved north, out of the radio corner.

Checks: DRC 0 errors/0 unconnected/0 parity; ERC 0; verify_sch 123/123; verify_pins 325/325 (new rev E section); verify_reg 0; check45 PASS; trackgeom 0 bends90/jogs outside the regulator pattern; `pnpm hw:verify rev-e` passes (added to hw_verify.py); fab.sh in sync.

**Owed:**
- The Pico 2 breadboard test should feed pad 19 from GP21/GPOUT0 before judging the module.
- The rev E firmware board entry.
- M1/U4 sourcing (operator).
- A person to read it (LIV2/Shanshe).
- A small LWB+-to-RM2-footprint adapter for the 5 rev D boards already ordered (operator asked for it after rev E; it needs its own 32.768 kHz oscillator, since the RM2 footprint has no clock pin).

Scripts in `.bench/rev-e/` (gitignored, `build_e.sh` rebuilds from rev D). Uncommitted.

**Rev C original drive, firmware + web SHIPPED 2026-11-19 (master 6c1aefe1; operator ruling: applied at power-on only, never live):** firmware d2e0419c (orig_drive.c: U8 read before bus_out_init; PIN_SEL_OF(d) puts the main drive on GP3 = DF1 and the second on GP2 = SEL2 = DF2 when the drive is DF0; 'ORG1' block on the drive store page; &origAck= / origDrive in poll and status; status body 1808, poll body 1792) and web 69ef4bcb (migration 0061_orig_drive APPLIED to prod; Board settings "Original drive" Auto/Off for boards reporting U8; Drive numbers forced to DF1 + DF2 and locked while the drive is in use, back to DF0 + DF1 on the flip). Rev B regression bench PASSED on TEST seq 147 (same firmware, 1.25.0+gd2e0419c): DF0 read/write reached the server, DF1 Any disk after reset. e2e 3100: orig-drive/drive-numbers/second-drive/c5/c7/help pass (help counts stale since the Wi-Fi topic fixed). Firmware rides the next release. Owed: rev C bench of the mode itself (README "Owed on the bench"); F1 now 1.5 A (3155b9ac).

**Rev C original-drive connector, 2026-11-17/18 (operator: "lets build rev c with the floppy connector on it - use the odd pins as detection mechanism"; silkscreen "FROM MB" / "EXT DRV"; "just extend the board slightly"; automatic, the drive DF0 then the board DF1/DF2; an Off setting, no DF1 option):** branch `feat/rev-c-reroute`, commits e2a21169 (schematic), bdb089eb (board), c88a6174 (gerbers, pictures, README), unpushed, unmerged. J5 EXT DRV left of J1 (outline 74.55 x 54.1, was 61.45 x 54.1); J5 pins 1 + 33 are the presence sense; pin 10 gated by U6 74LVC1G02 + Q9; pin 12 (SEL1) not passed on; J8 DRV PWR; J9 SEL2 by wire from the DB23 port. **Operator rulings 2026-11-18:** sense and enable through a PCA9536 (U8, I2C 0x41) instead of GPIOs, and a 74LVC1G97 mux (U7) in front of U2's A0 (net SEL0M_B) so GP2 carries SEL2 when the drive is on: no free U1 pad reaches the left edge without under-QFN routing. check45 passes; DRC 0 errors/0 unconnected/0 parity/40 warnings (25 before); ERC 0; verify_sch 82/82; verify_pins 210/210; verify_reg 0; hw:verify rev-c passes. **Owed:** firmware mode (Original drive Auto/Off; read U8 before Kickstart's ID read; drive mode GP2 = SEL2 = DF2, GP3 = SEL1 = DF1), web renumbering via drive_base, bench check that the operator's drives ground pins 1 and 33, SEL2 wire test, VOL with both on the bus; show LIV2/Shanshe. Details in `wifi-floppy/hardware/rev-c/README.md`, "Original drive connector". Scripts `.bench/rev-c-drv/` (untracked). **2026-11-18 later (operator: "make the board 2mm taller for bigger labels, if possible, fix the track close to the edge as well"):** b9bfd7ed on the branch (unpushed): top edge y 100 -> 98, outline 74.55 x 56.1; front "EXT DRV" / "FROM MB" 1.6 mm high, J5/J1 references moved into the back labels; DRV_EN_N 0.405 mm from the left edge (was 0.295; R37's +3.3 V via moved 0.15 mm east). All checks pass, same 40 DRC warnings.

**LWB+ adapter for rev D, routed 2026-12-04 (operator: "make that small rev d adapter board after you're done routing rev e"):** branch `feat/lwb-adapter`, `wifi-floppy/hardware/lwb-adapter/README.md`. It puts the Sterling-LWB+ on the 5 ordered rev D boards' RM2 footprint, so they run without an RM2.

**How it works:**
- **Underside:** RM2 castellations 3-18 at the RM2's own pad positions and outline. 1/21 (GND) and 2/19/20 (NC) are left off, so the module part can come lower.
- **Clock:** its own 32.768 kHz oscillator X1 (TFOM32768K4RHKCNT2T, C454609, from VIN), because the LWB+ will not boot without one.
- **Firmware:** unchanged. Rev D keeps R30/R31 and the Pico W pins.

**Layout:** the LWB+ sits on its side, so its pins come out nearly in the RM2's order. Every module signal drops to the back layer by a tented via under the module, and the lines re-sort into the castellations' order. The adapter overhangs rev D about 11.8 mm south and 2.8 mm east; no rev D part lies under it (checked against rev D's courtyards).

**Checks:** DRC 0/0/0; ERC 0; verify_pins 98/98 (RM2 table 2, LWB+ table 13, X1 datasheet); check45 PASS; trackgeom all zero; fab.sh in sync. JLC places X1 and C1-C3. M1 is by hand or consigned.

**Order settings:** castellated holes yes, via covering tented, ENIG preferred.

**Owed:**
- The breadboard test with 32 kHz on pad 19.
- Do not tin rev D pads 1, 2 and 19-21.
- Not ordered. Uncommitted.

**Rev C copper fixes 2026-11-11/12 (branch feat/rev-c-reroute, HEAD 7f2da4c6, unpushed, unmerged; PAUSED by the operator):** Shanshe's hand re-route never came, so the operator asked for it here (Fable agents). A read-only review (data `.bench/rev-c-review/`, untracked) found no Criticals and nine should-fix items; worked on 17cda35c and the placement round after. Done: VBUS 0.5 mm in the Reg class (rules.py); CC1 0.15 mm; 82 crumbs and every joint under 45 deg removed; via-in-pad 28 -> 9 (both PSRAM pads fixed); IOVDD pins tracked to their cap 1 -> 7 of 11; C15 to pin 32 15.4 mm/2 vias -> 2.2 mm; XIN 9.7 mm/2 vias -> 7.2 mm F.Cu no vias (runs under Y1; WL_D now 4 vias); USB pair on B.Cu, gap 3.8 -> 0.15 mm, dL 0.45 mm, still 2 vias a line, R25/R26 NOT swapped (the CC lines box them in); QSPI with U4 turned 180 deg (and R24, C28 moved): U1->U4 spread 19.5 -> 6.9 mm, vias 12 -> 8, but U3 spread 6.3 -> 9.1 mm, SD1 19 mm with 3 vias, QCS untouched. Checked by me on 7f2da4c6: DRC 0 errors/0 unconnected/0 parity/25 warnings, verify_reg 0, verify_pins 209/209 (KiCad's bundled python), hw:verify passes. **The .kicad_pcb is now the copper source:** build_board.py/route.py would not reproduce these fixes. Left: IOVDD pins 15/24/68/69, C23, 9 via-in-pad (M1 x6, U5 x2, U2 pin 19), JLC DFM check. Scripts `.bench/rev-c-reroute/`, `.bench/rev-c-place/` (untracked). Next: show LIV2/Shanshe before merging.
**Backlog, rev C routing rule (operator, 2026-11-15):** every trace runs at a multiple of 45°, and each bend turns by exactly 45° or 90°: no sharp corners, and no turn built from several small kinks. Applied by switching the autorouter (Freerouting) to its 45° mode. When rev C routing resumes: route in that mode, then check the result (a script over the .kicad_pcb segments: every segment angle ≡ 0 mod 45°, every joint turns exactly 45° or 90°, no consecutive short kinks) alongside DRC 0/0/parity 0, verify_pins and hw:verify.
**Pairing guide 2026-11-09 (master 26f78399):** from the WifiFloppy Discord thread (a tester started at the board and did not know where the code comes from; the setup page did not open by itself; a code ran out). Devices has "How pairing works" (always, even with boards paired), the five steps on the empty page and in a panel while a code is live, codes last 30 min (`src/lib/pairing-guide.ts`), and `GET /api/devices/pair?code=` lets the page see the board register and refresh itself. README Quick start has four pictures (`PORT=3100 pnpm screenshots e2e/pairing.shots.ts`). **web-1.3.6** tagged on 26f78399, OMV pulled and healthy, no compose or migration change. **Firmware 1.24.2 RELEASED seq 133 / fw-1.24.2 (ed0ecc5e):** the setup page says where the code comes from and that WiFi must be 2.4 GHz; host test 83/83; bench board took it OTA in seconds and kept checking in. Not seen on the board itself: the setup page (needs the board unpaired); its picture is rendered from PAGE_FMT.
**Self-host 2026-11-04: web-1.3.2** tagged on ea63171f after the master image went green (Create SysConf, and firmware 1.24.1's merge); release image job green. OMV pulled `latest` and restarted: app healthy, migrations up to date, the new build's client chunks contain Create SysConf. Not run on OMV: making a file. No change to compose.yaml, migrations or docs/self-hosting.md.
**Disks added inside a collection are filed in it, 2026-11-04 (operator's report):** an ADF dropped while Utilities was open went to Uncategorized. Drop, Browse files and Paste a URL now send the open collection (read when the drop starts) to `/api/ingest/complete` and `/api/ingest/url`, which file through `fileIngestedTitles`; the overlay says "to Utilities". My calls: a disk the library already had is filed too and stays in any other collection it is in; a stale or foreign id files nothing and refuses nothing, as Create ADF. Tested: unit, DB, e2e library-add, url-upload, collections, mobile. Not tested: moving to another collection during a drop; the Paste a URL e2e checks only the request, the filing is a DB test. If filing itself fails the route answers 500 though the disks are in; sending them again is safe.

**Self-host 2026-11-04: web-1.3.4** tagged on a4d271d1 after the master image went green; release job green. OMV pulled `latest` and restarted: app healthy, migrations up to date, the new build's chunks hold `fileIngestedTitles` and the overlay's new words. Hosted production READY on the same commit. Not run on OMV or hosted: a drop inside a collection. No change to compose.yaml, migrations or docs/self-hosting.md.

**Self-host scheduler loop fixed, web-1.3.5, 2026-11-04 (found in OMV's logs while checking web-1.3.4):** the scheduler called `/api/cron/tosec-fetch` about 4 times a second, and each call fetched tosecdev.org's downloads page with a user agent naming the install. Measured on OMV: 189 calls in about a minute, on 1.3.4, before I stopped its scheduler. Cause: `setTimeout` past 2^31-1 ms (24.8 days) fires after 1 ms, and `nextArm` then moved a month on from a slot not reached, so it never ended until a restart. Every month is longer than the limit. From the code, a self-host loops from its first monthly run on the 2nd, or from any start while the 2nd is over 24.8 days off; a start closer than that is quiet until the 2nd. Older OMV logs went with the containers, so when it began there is not measured. The hosted site is not affected (Vercel runs its crons). Fix 5873ba8a: `scheduleJob` in `src/selfhost/cron.ts` waits in hops; the test reproduced 1,000 runs in a simulated second before the fix. web-1.3.5 tagged after the master image went green, release job green. OMV after 80 s: scheduler up, 0 overflow warnings, 0 cron starts, 0 tosec lines, app healthy. Not observed: a real monthly run, which comes on 2 December 05:00 UTC; test only so far. Self-hosters on an older image keep looping until they update. No change to compose.yaml or migrations.

**Rev C board re-routed from the schematic, 2026-11-05 (operator: "I meant the RESET button on the original" PIM726, "I want to maintain everything as it is when the pm726 is used"; "update schematic and route the remaining"):** branch `feat/rev-c-chipdown`. RESET button out, TP1 on RUN; J5, Amiga RESET line and keyed connectors NOT on rev C (my reading of "maintain everything"; supersedes the earlier rev C plan, HANDOFF §4 and REV-C-DUAL-FOOTPRINT.md not rewritten). Pimoroni's values taken for flash/PSRAM CS pull-ups and series resistors. `build_board.py` now takes names, values, footprints and links from the sheets. DRC 0 errors, 0 unconnected, parity 0; ERC clean; `verify_sch.py` 75 nets; `verify_pins.py` 209/209; `pnpm hw:verify rev-c` passes (rev B's run also still passes). A first re-route was thrown away: my link step silently matched nothing, so VSYS lost its power class; parity showed it; the step now fails loudly. Still autorouted: regulator and crystal not laid out by hand, 180-odd vias, nobody has read the sheets, sourcing and JLCONE not done. Self-hosters told in the Discord WifiFloppy thread to update to web-1.3.5, 2026-11-05, operator's request, not addressed to Pillock.

**Rev C: LIV2's layout review, 2026-11-08 (operator: "can you help with some of these fixes he suggests?"):** branch `feat/rev-c-liv2` off `feat/rev-c-regulator`, uncommitted in worktree `rev-c-route`. LIV2 (Discord DM): tracks join pads off-centre (bridges under the 0.05 mm mask expansion); move "the vreg" (U5, NCP1117) down to free U1's left side from the bottom layer; autorouter copper untidy. New `centre.py`: 106 joins centred on the committed board, DRC/parity unchanged, `verify_reg` 0 differences, `hw:verify rev-c` passes; 22 signal joins left for a person, 28 power stubs are via-in-pad (stitch.py). U5+C29+C30 4 mm down measured: corner B.Cu 309->241 mm, 6 fewer vias, BUT the pipeline cannot reproduce a complete route: Freerouting here is deterministic (all -is/-us flags give identical output) and leaves 4 unrouted on the UNMOVED board, 5 moved (VBUS x2, ADC_AVDD, DVDD at C11). So the committed board's last connections were finished by an unscripted step. The move is kept as a patch in the session scratchpad, not on the board.

**Rev C core regulator redone to Raspberry Pi's pattern, 2026-11-05 (operator: "make the changes on regulator akin to Raspberry PI's pattern"; Shanshe reviews next):** branch `feat/rev-c-regulator`. Comparing with niklasekstrom/RPROM showed rev C's copied Pimoroni parts break RP2350 datasheet 6.3.8 limits: MLZ2012M3R3HT000 about 350 mA and unmarked (needs 1.5 A, marked), COUT 10 uF (must be 4.7), and an autorouted LX with two vias. Ruling: an exception to "same as a PIM726", regulator and crystal only. `reg_pattern.py` is taken from Raspberry Pi's MIT minimal design R4 (RPROM's licence is non-commercial, so not copied), `regulator.py` places it before routing, `verify_reg.py` is part of `hw:verify rev-c`. L1 is AOTA-B201610S3R3-101-T, Y1 ABM8-272-T3 with 15 pF (operator's JLC page names both). Trap found by the check: the sheet had L1 pin 1 on LX, backwards for a polarised part; symbol flipped, pin 1 is DVDD. DRC 0 errors, 0 unconnected, parity 0, a new 0.03 mm neck warning in the top pour not located; 180 vias. Operator says 16 MB PSRAM is supported on RP2350B; still never run on hardware. Not proven on a board.

**Rev C merged to `master`, 2026-11-05 (operator: "push and merge please").** A stale `.kicad_pro` was fixed first: it named rev B's root schematic, which kicad-cli never reads, so no check saw it. `rev-c-kicad-project.zip` (built by `package.sh`, rebuild after any change) opens outside the repo per kicad-cli; still not opened in the KiCad app. Merged is not ready to order: everything owed above stands, and the list is in `wifi-floppy/hardware/rev-c/README.md`. No web code, so nothing for self-hosters.

**Rev C schematic, first draft, 2026-11-05 (operator: "I would need the BOOT(SEL) button available, the reset I can do without. Qw/ST is correctly not used"; draw it with the PIM726 as reference):** worktree `rev-c-route`, uncommitted, `wifi-floppy/hardware/rev-c/`, `README.md` there. Three sheets: rev B's with the module out, `mcu`, `support`. ERC 0/0; `verify_sch.py` matches all 74 multi-pin nets to the routed board, excluding SW2 and TP1; negative controls fail as they should. My calls: read "the reset" as the RUN button, TP1 pad on RUN instead (RUN relies on the internal pull-up, as Pimoroni's does); values kept from the board (differences listed in the README). Open: board not yet updated from the schematic (still SW2, no TP1); `hw:verify` still rev B only; Amiga RESET line, J5, keyed connectors not drawn, operator asked. A person has not read the sheets.

**Rev C routes with an on-board RP2350 and the RM2, 2026-11-05 (operator: the PIM726 is on backorder; "route it with the RM2 ... just moving all parts onto the pcb"; this replaces the LWB+ radio plan for now):** branch `feat/rev-c-chipdown`, `wifi-floppy/hardware/rev-c/README.md`. Same outline as rev B, 4 layers (GND, +3.3 V inner). DRC 0 unconnected, 0 errors; `verify_pins.py` 213/213 against the RP2350 datasheet, `board.c`, the SDK header, RM2 table 2 and every rev B pad. No GPIO moves, so the firmware's pin map holds. 16 MB PSRAM IS66WVS16M8FBLL-104NLI, SOIC 150 mil: operator checked the RP2350 side; its commands and 1024-byte page match the SDK, which names its ID; never run on hardware. My calls: NCP1117 instead of Pimoroni's AP7366; J5, RESET and keyed connectors left out for now. Not a fab file: generated, no schematic, no ERC, regulator and crystal autorouted against Raspberry Pi's advice, sourcing unchecked, JLCONE not used, Freerouting drops inner-layer segments from its session file (hence outer layers only).

**Vincent Price's NFC, 2026-11-04 (operator's ruling):** his board `28:cd:c1:19:49:12` on 1.24.1 scans only 0x3C, reader absent. Module from the operator's own stash, same as the bench's. Asked in the thread to check wiring, power cycle and tap. One last try; if it still does not answer, the operator sends him a new one. Later the same day the operator assumed the module is dead; Vincent will buy a few locally instead of being mailed one. Nothing in the module was measured beyond the scan above.
**NFC 2026-11-04 evening:** the operator swapped in a new module with the board's power off. After the power-on: `nfc_reader` present, I2C 0x28 and 0x3C, no `nfc_last_fail`; the operator reports it works. The earlier multi-day run was on the previous module, so its clock starts again. The module's temperature is still owed.
**Self-host 2026-11-04: web-1.3.3** tagged on 94efa81d after the master image went green; release job green. OMV pulled `latest` and restarted: app healthy, migrations up to date, `PaulaNET driver disk stored`, the server chunks name d485a4a2 and the client chunks hold the new fit. Not run on OMV: a copy, or the disk's Install. No change to compose.yaml or migrations.
**Pillock told 2026-11-04 (operator's request), Discord WifiFloppy thread, as screemo:** Transfer 2.14 and how to get it, the estimate, the stuck update's cause and fix, Queued unproven, asked again for the long copy with the window active on a faster machine. Relay his answer.
**Pillock's A600 report, handled 2026-11-04 (feat/estimate-and-speed; operator's request):** Transfer 2.13 confirmed by him: progress in step, whole names, 4 disks each in a drawer, Cancelled panel. Not run: 128 MB (too slow on the 600), the long copy with the window active. Three changes. **(1) Estimate:** `timeLeft` swung with the 30 s window and yesterday's shorter-of-bytes-and-files (his 1 to 9 min). Now a least-squares fit of seconds per file and per KB over the job's polls (`addToFit`, `fitLeft`, store `fits`); files all alike cannot be parted and keep the old answer. The wait before the first file and a stretch over 3x what the fit expects + 30 s count for nothing (review: one 300 s stall read 644 s for 144 s). Measured on the A500 after the first merge: "about 16 min" at 24 s for about 4 min, a per-KB cost taken from a few tiny files. So the fit answers only from a tenth of the bytes on, and bytes the job has not moved in one go before are never called a stall. **Measured on live 89b951a9, A500, 49 files, 1.3 MB to RAM:, about 5 min:** 3 min at 25 s, 2 min to 105 s, 3 min from 114 s to 154 s, 2 min to 170 s, 1 min from 234 s; no estimate from one reading at 201 s. No swing, but it read low early (2 min with about 4 left at 73 s). The tab must be visible for the panel to poll: the page's visibility was forced to measure this. A simulated Monkey-style job stays within 0.6-1.5x of the truth where the old rule does not; not watched on a real copy before merge. **(2) Transfer 2.14, driver disk d485a4a2:** rows show `receiving 25%, 219 KB, 42 KB/s` and `done, 53 KB/s` (none under 16 KB or 2 s, `rx_kbps`), the list follows the moving file (`list_follow`, GTLV_Top), the status line says `Web: copying to <path>` for a volume copy, `Web: could not copy <path>` if it fails, and keeps the end of a long path. Between files the list shows the next one waiting. All inside the 5 s list draw. On V39+ someone who scrolled up is left there; V37 cannot read the position, so it always follows. **Bench:** FS-UAE 3.1 once and 2.04 five times; A500 53 files with the window active, no stall, big files 7 KB/s. **Not tested:** scrolling up during a copy, on anything. **Unexplained:** the first 2.04 FS-UAE run lost the slow file's final OK (no reply in 162 s); 4 later 2.04 runs and 1 of 2.13 passed; no screenshot of the failure; it may be the program, the harness or the emulator. **(3) The stuck update, traced:** a board keeps an offer in RAM, and the server's ack only rises (`recordStatus`), so a reboot before the flash means no offer again: the poll's `firmwareMoved` is false, the board takes the cursor as a sync, its report clears the state, and the card reads Requested until a cancel and a new request move the cursor. That matches his steps. Fixed in `bootPatch`: a fresh boot moves the cursor when an update is asked for, except an update's reboot and from applying or failed. The whole-branch review found that alone would re-flash a reverted release every second power-up, since the next clean boot's null report wiped `failed`: `recordStatus` now keeps `failed` while its release is still asked for, so the card stays on the failure until a new request or a cancel. DB tests only: the failure was not reproduced on a board, and there are no logs from his. **His first 5 min at Queued is not explained:** Queued covers a staged update waiting for idle (nothing mounted, motor off, and in Network mode cylinder 77 quiet for 10 s), so a running PaulaNET driver holding it is the likely cause, not proven. The card does not say what it waits for. A500 left running Transfer 2.14 from `RAM:Transfer214b` (the disk's copy not installed, WBStartup still 2.13); bench copies in `Workbench:BenchTiming` (Keymaps, Tools, Transfer213_1, b7down*.bin) and RAM:. STASH keeps Transfer214 and Transfer214b. **Not run:** Install from disk d485a4a2. `disk-history/store.db.test.ts` fails on clean master too (relation "blobs" does not exist). Web change, new disk: self-host sync owed, ask.
**Create SysConf SHIPPED 2026-11-04 (feat/create-sysconf; spec docs/superpowers/specs/2026-11-04-create-sysconf-design.md):** `Create SysConf…` replaces `Filter…` in the Files bank (the filter field and its shortcut stay) and writes a 232-byte `system-configuration` into the active pane; the server validates and builds it (`src/lib/files/sysconf.ts`, `create-sysconf.ts`). Settings: font, interlace, overscan position, Workbench colours, pointer image, colours and hot spot, key repeat delay and speed, double-click, mouse speed, acceleration. Out by the operator: serial, printer. Out by the boot test: overscan size (`RowSizeChange`, `ColumnSizeChange`: read by Intuition, no change on a Workbench screen, WinUAE 2.04 and 3.2). **Proven:** 39 ROMs, 2.0 to 3.2.1, read these fields (3.2.2, 3.2.3 not checked); the loader reads 232 bytes and applies only if it got them all, no checksum or version check; font, interlace and pointer are honoured once, at boot. Defaults are byte-identical to the file on the 2.04, 3.1, 3.1.4 and 3.2 Workbench disks. WinUAE on 2.04, 3.1, 3.1.4, 3.2: font, interlace, colours, overscan position; pointer image, colours and hot spot zoomed and checked on 3.1. **A500 2026-11-04 (Kickstart 40.63, 3.1 disk through Webfloppy1, no IPrefs):** a slow and a fast disk. Seen on the stream: font, interlace, colours, overscan position, pointer. Measured with held keys: 2.0 s delay + 0.5 s repeat gave 9 characters in 6 s (9-10 expected); 0.1 s + 0.02 s gave about 25 in 1.1 s, so about 0.04 s a character: 0.02 s is honoured but does not reach its value here, cause not proven. Double-click 5 s: two clicks 2.5 s apart opened a disk. By the operator's hand: mouse slow and fast, acceleration, double-click 0.2 s, hot spot. **Not tested:** a Workbench with IPrefs AND saved prefs (plan Task 5 step 3); IPrefs boots with no saved prefs undid nothing on 3.1 and 3.2. The dialog says saved prefs may replace the values. Do not set `PointerTicks` to 0: it is a divisor in `SetPrefs`; the schema refuses it. The real 11-row Workbench pointer is the default, `STANDARD_POINTER`, the one approved exception to no Commodore data (operator, `THIRD-PARTY-NOTICES.md`). The e2e spec was written after the wiring, so it was not watched failing first. `disk-files-layout:265` is flaky on clean master too. **Deferred minors:** a title's disk list gives the wrong reason on the client; clash wording on NET: says "already here" for a file on its way; Escape during the clash question loses the drawing; the server lets `NET:/<board>` and Queue through as an ordinary send; `role=alert` re-announces on each keystroke; the made row is not selected, unlike Create ADF.
**Pillock told 2026-11-03 night (operator's request), Discord WifiFloppy thread:** big copies, disks as folders, Up row, panel fixes, Transfer 2.13 names and the stall, asked to run a long copy on the A600 with Transfer's window active. Relay his answer.
**The 2.11 task itself (operator, 2026-11-02; Pillock's report):**
Transfer's window cuts names at 17 characters (`tools/receive/amiga/gui.c:85`: `1200_GotekOLED_fillers.gcode` shows as `1200_GotekOLED_fi`; the file
on the Amiga is named correctly). Use the room the window has. Needs a new driver disk. Pillock also confirmed 2026-11-02 13:00 that all five features he
was asked to test work; his A600 run is still to come.
(1b) **Files follow-ups:** the A500 bench items in §4-files; the pre-existing master e2e failures listed there. The two
operator backlog items are SHIPPED 2026-11-01 (fc3aa195): a click on a pane's left edge goes up one level (Directory Opus;
at a root nothing; lg and up only, the mouse's shortcut beside ↑), and History wears a caret (▾ closed, ▴ open).
(2) **Sharing follow-ups:** A500 bench PASSED 2026-11-01 (Webfloppy1, Transfer 2.8, fw 1.23.1): a throwaway owner on
production shared "Share Bench" (FFS: ReadMe, S/) with the operator's org (the operator pressed Add library: the
permission layer refuses that click to the agent). Send .adf to Amiga from the remote title delivered
"Share Bench (Disk 1).adf", 901,120 B, into SYS:Downloads (~70 s once eth0 was up). Mount put the owner's bytes
(e903e189) in DF0; the A500 copied FromA500.txt onto DF0:; the first write made the operator's own title "Share Bench"
(copied_from "<owner>'s library", no remote link, sha 39e30444 = ReadMe, S, FromA500.txt) and left the owner's disk at
e903e189. Cleaned up: ejected (DF0 empty, as before), own copy deleted, remote library removed, owner removed by the
e2e teardown; 0 remote libraries / shares / copies left. Note: the A500 does not run AddNetInterface at boot -- after
a reset the board reports Transfer unreachable (send_rx u) until `AddNetInterface eth0` is typed. The
one-off local remote-mount 404: NOT reproduced (6 local runs of sharing + sharing-owner, all green); its three 404 sources
are the library, the board's team, and the owner's not_shared; the spec prints the body when it recurs. OMV back to
`latest`: DONE 2026-11-01 -- **web-1.2.0** tagged on 988bc4a2 (image release job green: 1.2.0 + latest), OMV switched
from share-test to latest (.env.bak-1.2.0 is the previous .env; compose.yaml unchanged), pulled and up: it backed up
and applied 0051-0057 itself, healthy, the built app carries 988bc4a2. The sharing deferred minors: NOT
recoverable -- the ledger was deleted and no transcript on this machine holds that session's final message.
(3) **Web app, smaller:** DONE 2026-11-01. "Put on a disk" from From the Amiga is what Files does (Create ADF… on
LIBRARY:, then copy from STASH:); .lzh dropped onto a disk has unpacked since 3ae (e2e archive-drop*.spec.ts, the
operator's -lh1- archive since 2026-10-18); documentation for file transfer: docs/amiga-networking.md, linked from the
README, screenshots retaken with a writable volume (067cc1ef). Found on the way: Install never updated a Transfer in
SYS:WBStartup -- the A500 kept 2.6 and an icon without DONOTWAIT there, so Workbench asked "has not yet returned".
Install now updates it (and the icon when it lacks DONOTWAIT); FS-UAE `install` mode 6/6 on 2.04/3.1/3.2; driver disk
d480590e (184ca84b previous), uploaded and read back (3a23f4ad).
(3b) **2026-11-01 (operator):** STASH: rows no longer carry the "from <board>" mark (988bc4a2; help and the networking
guide updated). The pre-existing e2e failures (§4-files) were re-run on master: 14 still fail (drive-chips 400/409,
library-a3 57/87, library-paging 161, library-table 231, mobile 493, c8-drive-menu 462/488, cover-override 58/70/92,
nfc-fob-button 88/183); help.spec now passes. FIXED 73847fff (merge): 15 were tests racing hydration or the
streamed library (helpers.openTitleMenu and the drag/cover specs now wait); drive-chips 400/409 was a real stale
first-paint pill estimate (317/394 -> 387/463 since Remote joined the nav); also found and fixed C8-05 (Next->Eject
focus lost to the Popover's second restore-focus, 4/5 failing on master). C8-17 RULED 2026-11-01 (operator: tighter tabs) and FIXED: .nav-tabs .seg-item padding 9 px for lg..xl
(globals.css), c8-drive-menu + drive-chips 35/35; c5-layout's help counts were stale (22 topics), fixed. Was:
c8-drive-menu C8-17 (:462, :488) -- since Remote joined the nav the pill no longer fits between lg and xl
(1009 px layout: 324 px lane vs 387 px pill; 1100 with Admin: 415 vs 463), so it scrolls and clips a tab. Options:
narrower .seg-item padding lg..xl, Remote into More lg..xl, or a narrower search lg..xl. The chipSlots comment in
src/lib/drive-chips.ts still assumes the old pill width.
(4) **Hardware:** NFC "detects rarely since rev B" was FIXED in fw 1.16.1 (2026-10-18, §3bx: the 3 s re-tap rule ate
Next-card re-taps); this line was stale -- reopen only with a new report on 1.23.1. Rev C
(own RP2350 + antenna port, LWB+ breadboard test when the Mouser parts arrive, keyed I2C + display FFC connectors,
next-disk button, activity LED, DF0 passthrough).
(4b) **Field benchmarks (Pillock, Discord WifiFloppy thread, 2026-11-01 21:20; his numbers, not ours):**
A500 / 68030 / 2 MB chip + 4 MB fast (LZ4 both ways), board on 1.23.1:
| Transfer | Size | Time | Rate |
|---|---|---|---|
| Monkey disk02.lec STASH: -> Amiga | 821 KB | 71 s | ~11.6 KB/s |
| Monkey disk03.lec LIBRARY: -> Amiga | 821 KB | 68 s | ~12.1 KB/s |
| Monkey disk03.lec Amiga -> STASH: | 821 KB | 42 s | ~19.5 KB/s |
| GCODE file PC -> Amiga (Send files) | 2 MB | 143 s | ~14.3 KB/s |
| GCODE file Amiga -> STASH: | 2 MB | 88 s | ~23.3 KB/s |
Notable: on his 030 the Amiga->web direction is ~1.6-1.7x FASTER than web->Amiga, the opposite of the 68000
expectation; and every rate is far below the ~45 KB/s link figure in docs/amiga-networking.md -- web->Amiga is
paced per file by the board's HTTPS fetch + the send window, worth a measurement. He offered to time the same set
on his A600 / 68000 / 2 MB for comparison (only LZ4 down there). His A600 (68000, 2 MB chip, NO fast) so far:
STASH: -> Amiga 821 KB in 127 s (~6.5 KB/s, 1.8x the 030); LIBRARY: -> Amiga 821 KB in **381 s** (~2.2 KB/s, 3x
its own STASH: run of the same size, 5.6x the 030) -- he will re-run it. A chip-RAM-only 68000 is also what Chris
(A600, 2 MB chip, no fast) runs, whose uploads stalled for minutes once (2026-11-01, not reproduced on our A500).
Worth a measurement on a chip-only machine: why LIBRARY: -> Amiga differs from STASH: -> Amiga there and not on
the 030. He confirmed Transfer shows in Commodities Exchange and obeys Show/Hide. Same thread, his other asks
(relayed, not acted on):
Files "Select All" in the pane bar gap; treat a LIBRARY: title's disks as folders so all files of Monkey Island 1-4
copy into Monkey1-4 drawers on the Amiga; "Save files to" set to an HD partition yet a "Send files to the Amiga"
file landed in RAM: -- confirmed: he used Choose… and did not press Save. FIXED in Transfer 2.9 (a chosen or typed
folder is saved at once; driver disk e427a3d7, 2026-11-01). His Makedir drawer-icon ask is SHIPPED the same night
(fw 1.24.0 seq 131 RELEASED / fw-1.24.0, Transfer 2.9, protocol 6; A500 bench: icon written, shows on Workbench).
(5) **Firmware state:** the bench board runs the released 1.24.0 (seq 131, 2026-11-01); no TEST build is installed. It was
re-flashed over USB with the 1.23.1 install UF2 earlier that night (a stray a500_pikvm_hid image sat in partition B).
(6) **Open, not scheduled:** HD bench leftovers (rev B WDATA retest, steps
4-7); layered disks (never designed).
(7) **Any network card, not just PaulaNET (operator, 2026-11-01; PARKED by the operator the same day, not designed).** Transfer on an Amiga with its own
interface (ZZ9000, IDE-CP-LAN, the C= Ethernet card, Ariadne, ...): sending both ways and NET: volumes without the board's DF1
path. The operator's idea: a new "Network card" device type in the web app. Today the board learns the Amiga's
address from the PaulaNET sorter (device_client.h `amiga_ip`, devices.net_amiga_ip) and connects to Transfer's TCP
6800 over the PaulaNET local path (amiga_send.h). Two shapes, to settle in brainstorming:
(a) **board present, Amiga on its own card** -- the board reaches Transfer over Wi-Fi at the Amiga's LAN address
(entered, or announced by Transfer) instead of over DF1; DF1 stays free for a real drive. Mostly firmware and a
setting; Transfer and the protocol are unchanged.
(b) **no board at all ("Network card" device)** -- Transfer talks to the server itself, with its own pairing and key.
The hard part is the server end: our server is HTTPS-only (Vercel: no raw TCP), so Transfer needs TLS on the Amiga
(AmiSSL; slow on a 68000) or a relay; it also needs a device row with no drives, and the Devices, Files and Send UI
without a board. Self-host parity applies: a self-hoster on the LAN could take plain TCP.
**Closed 2026-10-28 (operator):** B10 -- the board works on the A4000D too; the 128x64 setup screen was confirmed
by a user.
**§4-files. FILES SHIPPED — 2026-10-29 (merge ef711fb).** Spec docs/superpowers/specs/2026-10-29-files-manager-design.md,
plans docs/superpowers/plans/2026-10-29-files-increment-{1..4}.md. A two-pane manager at /files over STASH: (the
amiga_uploads table, migration 0051 applied to production 2026-10-29: source, kind, sent_name, device_name nullable),
NET: (the transfers queue) and LIBRARY: (games/disks). It replaces the Upload page (/ingest now redirects to /files with
a 307 from a route handler) and Browse ("Files…" on a disk opens STASH: left and the disk right). The Library itself takes disk drops,
Browse files and Paste a URL (Add disks ▾, tray at the bottom). Archives in STASH: open as read-only folders. Settings ›
Account › Files (pane defaults, Show .info, comment column, ask before deleting, name-clash answer). Help topics `files`
and `stash-net` (21 topics).
- **Operator decisions 2026-10-29:** retired routes DELETED (bc8072f: all /api/uploads/**, /api/transfers/[id] DELETE
and retry; /api/transfers POST and from-disk kept; firmware only calls /api/device/*); phone marks truncate with an
ellipsis (kept); STASH: commit of a sha another org already stored is ACCEPTED for now (same cross-org dedupe as
library ingest; proof of possession stays deferred); README screenshots regenerated (4ecb33f).
- **Security fix shipped with it:** storeSendBytes (src/lib/send-http.ts) re-verifies an existing blob by size+sha256 or
overwrites it -- before, bytes planted at a presigned-but-uncommitted adf/<sha> key could be sent as another org's file.
- **Bench (A500): all PASSED 2026-11-01.** A NET: batch: STASH:Keymaps (7 files) copied into NET:Webfloppy1/Queue
in one Copy (7 rows created ms apart) -- all 7 delivered under their own names into SYS:Downloads within 30 s, Transfer
listing each "done"; then deleted from Workbench:Downloads via Files ("Deleted 7 items"). The first-save rule for
shared disks and Send from a shared disk: see (2) in the Current order.
- **Pre-existing master e2e failures (verified ON MASTER 2026-10-29, not Files):** mobile :744, library-a3 :87,
library-table :231, drive-chips :400/:409, library-paging :161, cover-override :58/:70/:92, c8-drive-menu :232/:462/:488;
help.spec "Enter opens the ?" fails on master, passes after Files. Flakes: library-a3 :57, nfc-fob-button :88,
disk-sets :368/:441.
- **Found while shooting the README -- ALREADY FIXED 2026-10-29 22:30 (3236a882, every added disk reads "Added"; this
note was written that afternoon and never updated):** the Library tray said "Already in the library" for
state `deduped`, which only means the bytes already exist ON THE SERVER (any org) -- a new account sees it for disks
it never had (src/lib/library-ingest/tray.ts:30, same on master's upload-staging). Needs words like "Added (already
stored)", or a per-org answer from /complete.
- **Rollback hazard:** code before ef711fb does not know rows with source<>'amiga'; rolling back past 0051 shows browser
STASH: files in old From-the-Amiga lists. Roll forward instead.
- **Self-host:** the OMV install goes back to `latest` after the next web-* release.
- **Deferred minors** (by increment, in the merged ledgers' summary in the 2026-10-29 session's final message): kept
for polish, none user-blocking; the largest: Skip-only toast is a green success; move onto itself toasts "Moved";
the '/' key relies on handler order; one extra DB round trip per /files load; 24 px pane "?" at 640-1023 px.
**§4-files-2. FILES 2 SHIPPED -- 2026-10-30 (merge 1c93f5e).** Spec docs/superpowers/specs/2026-10-29-files-2-design.md,
plan docs/superpowers/plans/2026-10-29-files-2.md. Directory Opus layout (source pane = dark title bar, destination =
other pane, a 1 px line between, one 6x3 button grid under both panes with a device column STASH:/LIBRARY:/NET:; drop
zones compact one-line strips from lg); LIBRARY: lists collections as folders first (Library order) then uncategorized
titles; filing by Move/Copy/drag; Makedir/Rename/Delete collections in Files; Create ADF... in STASH:/LIBRARY: (not
NET:); the Library tray says Added for every disk (no "already in the library"). **Collection names unique per org,
ignoring case (operator), migration 0052 applied to production 2026-10-30** (renames duplicates to "Name (2)" first, so
self-hosted servers migrate too). Rulings worth knowing: Files skips a title already in the target collection (the
Library's multi-select Move removes it from its source instead); no Undo for filing or collection delete; the title
menu's History link and HFE "Open it" keep the unfiled LIBRARY:/<title>/<disk> form (works). README screenshots of
Files, Adding disks and Settings need regenerating (`PORT=3100 pnpm screenshots`, live DB). Remaining master flakes:
library-table "a row carries the card controls", help "Enter opens the ?".
**§4-net-writes. NET: VOLUMES PHASE 2 (WRITES) -- SHIPPED 2026-10-31.** Merges: server/web 5c440cfc (0054 applied to
production before the push), Transfer 2.5 2341529d (pin ade31ae5, 55,160 B; plan 2026-10-31-transfer-2-5-writes.md),
driver disk 4b1cc536 (01485ce4; 7b0c7ed5 PREVIOUS), firmware 1.23.0 4af240e6 (plan 2026-10-31-firmware-1-23-net-writes.md)
RELEASED seq 129 (1.23.0+gb3df99de) / GitHub fw-1.23.0. Wire ruling N1 (firmware): a copy onto a volume reaches the board as
`NEXT <id> <size> <crc> <prot> <len>:<dest> <len>:<comment> <keep|replace|skip>` from /api/device/send/queue (the spec's
"xfer.next" had no such field). **A500 bench 2026-10-31, all 7 PASSED** (driven via PiKVM + the signed-in web app; board on
1.23.0, Transfer 2.5 from SYS:Downloads/Transfer25): (1) protocol 4 with write on reaches the server; (2) STASH:Keymaps (7
files) copied into Workbench:WebTest, every row delivered (Transfer checks the CRC); (3) Makedir, Rename f->f2, a move
between drawers as one RENAME, Protect (d-bit off), a comment -- each seen in a fresh listing (Makedir also with `list` on the
Amiga); (4) a 597-entry drawer deleted in 89 s, progress every 100; a drawer delete stopping at a d-bit-off file says
"Removed 3, then stopped at d: Protected against deletion"; (5) a copy onto a write-protected floppy (a library disk mounted
WP by the board) -> "The disk is write-protected", no requester; (6) replace of a file held open (`run copy CON:... RAM:x`)
-> "In use on the Amiga", the old file stays, no .webadf-rx left (note: `run >file wait` does NOT hold the file -- AmigaDOS's
own delete removes it -- and the big TDH0: partition let an open-for-write file be replaced); (7) unticking writing in the
window reached the server in 9 s; the pane said "Writing is off in Transfer." with the write buttons grey, reading still worked.
Seen on the bench, FIXED 5b6b7ae4 (migration 0055 amiga_uploads.active_at, applied; plan ledger on the branch's commits): arriving rows are not shown in the destination pane during a copy
(spec §4.1); a drawer delete's pending label lacks "removed N so far"; a dead Amiga->web upload (Transfer stopped) kept naming
itself in listings' "once it has copied X" text. Bench side effects: Transfer's first positional argument is SEND (not the
folder) -- `Transfer SYS:Downloads` uploaded all of SYS:Downloads to the operator's STASH:Downloads (about 30 files); a
library disk (Workbench3.2 disk 10) is left in DF0; Workbench:WebTest (Keymaps with cdn/f2/d, e) is left on the A500.
**Spec §9 SHIPPED 2026-11-01 (operator: "I agree, proceed"):** protocol 5 -- server fix/safe-moves-web merged (migration 0056
transfers.move_item applied), Transfer 2.6 (pin 64e658a6, 56,212 B; driver disk 3c8c037d, 4b1cc536 PREVIOUS), firmware
1.23.1 RELEASED seq 130 / fw-1.23.1. A Move removes only what it copied (DELETE ... one per file, drawers deepest first,
kept when not empty; re-lists first and keeps a file changed on the Amiga); Move off a volume refused below protocol 5;
a drawer DELETE renames to .webadf-del-XXXXXXXX first (listed as "Left by an interrupted delete" if a reset strands it).
A500 bench 2026-11-01 PASSED: Workbench:MoveTest (21 libs) moved to STASH: while new.txt was saved into it -> "Copied 21 ·
Deleted 21 items · Kept Workbench:MoveTest: something new is in it", only new.txt left; Workbench:DelTest (53 files from C)
deleted 00:25:55.7-00:26:03.1 while a new DelTest/late.txt was made at ~00:25:58 -> late.txt survives, 54 removed.
Items (1) and (2) below are FIXED; (3)-(4) and the rest stand. Plans: 2026-11-01-safe-moves-web.md,
2026-11-01-transfer-2-6.md, 2026-11-01-firmware-1-23-1.md (rulings S1-S8, X1-X7, P1-P4 and deferred minors there).
Bench leftovers on the A500: Workbench:MoveTest (new.txt), Workbench:DelTest (late.txt); STASH:MoveTest (21 libraries).
**Open after the bench (2026-11-01, operator asked for the list):** data-loss risks first -- (1) a Move deletes the source
as it is at the end (ruling I-1): files added to it during the move are lost; fix = delete only what was copied, then
drawers only if empty; (2) a drawer DELETE holds no locks between steps: files added meanwhile are deleted; (3) writing
switched off mid-FILE does not stop a Replace already receiving; (4) volume-to-volume copies pass through STASH:'s root.
Then: a drawer delete is not atomic (stops at the first refusal; count lost when ERR text has no ': '); Replace in a move
within a volume leaves the target's .info (icon rename then fails exists); settleMoveOfGet throw marks a done get failed
io; settleMove holds row locks while using a second pool connection (pool 5); clash decided at FILE time; RENAME into its
own subtree relies on the filesystem; listing memory drop lowercases in JS vs SQL lower() (Latin-1 capitals stay stale
2 min); writes refused at take time always say "Writing is off"; a web->Amiga row left 'sending' after a Ctrl-C is still
named for up to 24 h (needs transfers.active_at); "Sending k of n" count drift. Also: Transfer's FS-UAE "busy" scenario
holds its file with `Run Wait >file` -- on the A500 that did NOT hold a file; confirm the test really exercises busy; the
deepest new Transfer stack path (absolute FILE making two drawers) unmeasured on the A500; dest copies capped at 32 by the
board queue (spec 64).
**Night run 2026-11-01 (operator asleep; authorized merge/push/deploy and the A500):**
- Risks (3) and (4) above FIXED. (4): vol-to-vol copies hold bytes as hidden staging (amiga_uploads.source='staging',
  never in STASH:, released at hand-over, swept after 24 h) -- merge ce5fa134, plan 2026-11-01-vol-to-vol-staging.md.
  (3): Transfer 2.7 -- merge before c5dfa027, plan 2026-11-01-transfer-2-7.md (rulings R1-R17): unticking Write/Read
  while a file is written onto a volume deletes the .webadf-rx temp and answers `ERR readonly writing is off in
  Transfer` after the last byte; the window row is "Web App: [x] Read [x] Write"; Transfer is a commodity (Exchange
  Show/Hide/Enable/Disable/Kill, CX_POPKEY default `ctrl alt w`, close gadget hides, a second start shows the first,
  DONOTWAIT + CX_POPUP/CX_PRIORITY/TO tool types for WBStartup); Transfer.info (floppy, arrows, globe) generated from
  tools/receive/icon/. Pin de61367b, 59,960 B. Driver disk 026ed784 (PREVIOUS 3c8c037d), uploaded; the Docker image's
  disk stage needed the icon sources (a4139f4d).
- The rest of the list FIXED: merge 16a699ca (fix/net-consistency, plan 2026-11-01-net-consistency.md, 15 items, rulings
  R1-R10 + task rulings in its ledger), migration 0057 transfers.active_at APPLIED to production (verified in
  information_schema). Empty files now copy onto volumes (ReceiveDir queue still refuses them).
- Docs: help topic `amiga-disks` ("The Amiga's disks": Read/Write, browsing, Move/Delete, the commodity), opened by the "?"
  of a board's volume panes; Files and STASH:/NET: point to it; the web app says "Tick Read in Transfer on X" / "Read is
  off in Transfer" (old words still recognised). tools/receive/README.md and the disk ReadMe were updated by Transfer 2.7.
- e2e help keyboard test was failing every run (Enter before hydration) -- fixed 6b62a3c5.
- A500 bench PASSED (Workbench 3.1, board 1.23.1): Transfer+Transfer.info in SYS:WBStartup start with Workbench (no "has
  not yet returned"), listen before the interface is up (Roadshow's library opens on demand) and connect once
  `AddNetInterface eth0` runs; close gadget hides, Ctrl-Alt-W shows; a 391 KB Replace onto Ram Disk:Keep.txt, Write
  unticked at 16 % -> failed "writing is off in Transfer", Keep.txt still 24 B, no temp left; a 0-byte file arrives.
  Exchange and the CX_POPUP=NO hidden start were checked in FS-UAE only (2.04/3.1/3.2).
- FOUND on the bench and FIXED (merge of fix/fw-send-stalls, no firmware change; board stays on 1.23.1):
  (A) a copy onto a volume queued while the Amiga's network was down was hidden from the queue text (writeOn false) and
  nothing moved send_version when Transfer reconnected with writing on -- recordSendRx now bumps send_version when the
  ability to write flips while an amiga_dest row waits. (B) the board dropped in AWAIT_OK (75 s from the last byte
  queued, cause of the drop unproven -- the board's `aborted (<why>)` + `amiga tcp: lost` lines would prove it), Transfer
  had saved the file and the re-offer of the same id saved Transfer27_2 -- Transfer 2.8 remembers the last file (id,
  size, CRC, name) and answers a repeat GO ... OK <first name> without saving (pin 2f7e5178, 60,336 B). Driver disk
  184ca84b (PREVIOUS 026ed784), uploaded. A500: re-offering a delivered Dup.txt id -> delivered as Dup.txt, no Dup_2.txt.
  Agent rulings: bump on any flip; one file remembered; a repeat answers OK even if the re-sent bytes fail CRC.
  Deferred: Transfer forgets across a restart; skipping the re-send needs a protocol bump; the 75 s deadline could wait
  on unacknowledged bytes (needs an amiga_tcp.c socket query).
- A500 state left: SYS:WBStartup held Transfer 2.6 and an old 514 B Transfer.info without DONOTWAIT (NOT 2.7 as first
  noted), so a reboot showed "has not yet returned". Fixed 2026-11-01: SYS:WBStartup/Transfer = 2.8 (60,336 B) and
  Transfer.info = the 911 B shipped icon (DONOTWAIT, CX_POPUP=YES -- operator keeps the window showing at start);
  reboot verified, no requester. SYS:Downloads: Transfer28, Transfer(+.info), Dup.txt; Ram Disk: lost on reboot.
**Server/web step detail (was: branch feat/net-writes-web):**
Spec docs/superpowers/specs/2026-10-31-net-volumes-writes-design.md, plan docs/superpowers/plans/2026-10-31-net-writes-web.md
(rulings W1-W13 and the ledger there). **Migration 0054 (drizzle/0054_net_writes.sql) -- NOT yet applied to production:
apply it BEFORE pushing master** (transfers.amiga_dest/on_clash/job_id/move_source, devices.write_on). A volume of a board
that reports rxv=4, browse=1, write=1 (fw >= 1.23.0) is writable: Copy/Move onto it are queue rows with amiga_dest +
on_clash, carried to the board as the extended NEXT line (`NEXT <id> <size> <crc> <prot> <len>:<Vol:path> <len>:<comment>
<keep|replace|skip>`; plain rows unchanged, ':' still cleaned to '_' there); Makedir/Rename/Delete/Protect/comment are
remote requests MKDIR/RENAME/DELETE/PROTECT/NOTE (answers DEL/DONE/ERR). Moves finish on the server (the source goes once
its files arrived); copies between volumes go up and down through the STASH: root. The pane follows each job on the status
row; Delete on the Amiga always asks. Writing off / Transfer 2.4 / firmware 1.22 grey the write buttons with the words, and
a board connected but not writable fails what waits `readonly`. e2e: e2e/files-net-writes.spec.ts against the fake board.

**§4-net-volumes. NET: VOLUMES, SERVER/WEB STEP -- 2026-10-30 (branch feat/net-volumes; merge commit: see git log).**
Spec docs/superpowers/specs/2026-10-30-net-volumes-design.md, plan docs/superpowers/plans/2026-10-30-net-volumes-web.md.
NET:/<board> lists the Amiga's volumes (Transfer's order, "DH1: · 41.0 MB free") then **Queue** -- the send queue moved
to NET:/<board>/Queue (old NET:/<board>/<transferId> paths and every filesHrefForBoard link still land there). A volume
or drawer is read through a remote request (remote_requests, **migration 0053 -- NOT yet applied to production: apply
0053 to production BEFORE pushing master (the new code reads devices.req_version/rx_proto/browse_on)**): board routes GET /api/device/req and POST
/api/device/req/<rid>; an answer is remembered 2 minutes ("read 40 s ago"), Refresh (bank row 3 col 5, Ctrl/Cmd-R, the
phone's More sheet) asks afresh; the pane gives up after 20 s ("A500 didn't answer — Refresh to try again"). Copy out
of a volume to STASH: or LIBRARY: is one GET per file, the board's upload carrying `request`, progress on the status
row ("Copying 3 of 12 from A500…" / "Copied 12"); Download = a one-file copy into STASH: then its download. Read-only:
Move/Delete/Rename/Makedir/Protect/Add to library say "Read-only for now". **Inert until firmware 1.22
sends `reqAck`** (the poll answers `req` only to a board that sent it); browsing needs fw >= 1.22.0, Transfer protocol 3
reported (rxv=3) with browsing on (browse=1), Transfer running, board online -- else the board root shows the reason
row and Queue alone.
- **For the firmware plan:** the poll body is now 1627 of 1664 bytes with `req` added -- 37 bytes of headroom
  (measured in device-limits.test.ts). Anything more in the poll body needs the buffer grown first.
- **e2e:** e2e/files-net-volumes.spec.ts (7, desktop) and .mobile.spec.ts (3) drive a fake board through the device
  routes (e2e/amiga-board.ts boardServes / boardTakesRequests / boardAnswers; e2e/device-helpers.ts setBrowse sets the
  browse columns in the DB). Existing NET specs moved to the /Queue path. A fix found by them: a pane opened straight at
  a volume that never answered named the board by its id in the give-up words; it now takes the name from the page's
  boards (boardNameFor's `boards`).
- **Help:** `files` gains "Browsing the Amiga" (needs, a few seconds a drawer, the 2-minute memory, Refresh/Ctrl-R, the
  Queue folder, read-only for now); `stash-net` points to it. `files` alone may run to 360 words (topics.test.ts; it is
  at 355), every other topic keeps 280 (controller ruling, Task 9 fix round 1).
- **Final review rulings (2026-10-30, fixed on the branch):** Transfer sends PLAIN volume names; the server labels a
  duplicate (and a volume named Queue) "Name (DF1:)" and sends a path through it as the device's path ("DF1:c") -- the
  Transfer 2.3 plan must not implement the suffix form (spec §2.2 amended). A take of GET /api/device/req hands out
  listings before gets and bumps req_version again while any wait (a copy of >8 files no longer stalls; the fake board
  now fetches only when req_version moves). Refresh after the 20 s give-up asks again. A refused upload open fails its
  get with why; a NET: notfound shows its words on in-app navigation; a drawer onto LIBRARY: is refused as a folder
  before the walk.
- **Owed:** Transfer 2.3 and firmware 1.22 plans; the A500 bench (spec §7: browsable, drawer two levels down, copies to
  STASH:/LIBRARY: and a drawer, a >1000-entry drawer's cut row, browsing off with Queue still sending, Quit Transfer
  mid-listing).
- **Transfer 2.3 (2026-10-30, step 2 of spec §6; branch feat/transfer-2-3, merge commit: see git log).** Plan
  docs/superpowers/plans/2026-10-30-transfer-2-3-browsing.md. Shipped: the Amiga program answers protocol 3 -- `READY 3 <b>`
  hello, `VOLS`, `DIR` (first 1000 entries, then `cut`), `GET` (GOT, then the file goes up as a request upload) -- read-only,
  behind the browse switch (`ENVARC:webadf/Browse`, checkbox "Let the web app browse my disks (read-only)", `BROWSE/S`),
  version `Transfer 2.3 (30.10.2026)`. Commits: 8bab3db (hello, switch, refusals, VOLS), 4afd011 (DIR), f9eb5df (GET),
  6dc6da1 (host build, fake board, scenarios), c18d4c4 (Amiga side), 9abc2be (stale-hello close waits for net.c's buffer),
  and the Task 6 commit (FS-UAE browse mode, pin, docs, driver disk).
  - **FS-UAE `uae-test.sh <ks> browse`** (A500 with DH0:, two floppies both named Empty in DF0:/DF2:, Work:Big with 1005
    files): 3.2, 3.1 and 2.04 each pass all nine (b-vols, b-dir, b-device-path, b-cut, b-notfound, b-notdir, b-get, b-isdir,
    b-bad) and "BROWSE without SAVE stored nothing"; 3.1 once more on the pinned binary. `shell` (3.1): all PASS incl.
    browse-off; `send` (3.1): all PASS, ver.log reads Transfer 2.3 (send-scenarios.ts expected 2.2, now 2.3). Fixture
    finding: two disks formatted in the same second have one name AND one volume date, and AmigaDOS mounts them as ONE
    volume (the second Empty vanished from VOLS); the fixture formats them 3 s apart.
  - **Window screenshot:** the gui mode (3.2) with BROWSE shows the checkbox ticked, nothing overlapping, and the status
    line "Web: listed Work:Up" (tools/receive/uae/browse-demo.ts; scratchpad transfer-2.3-window.png).
  - **Build pin (after the final-review fixes):** tools/receive/dist/Transfer sha256
    c26266d4d8606cd9728c1aa775bc4854a9ad90194633207fab089438acf875b1 (47312 bytes); a second build is byte-identical
    (deterministic). The Task 6 pin e6666002 was never published.
  - **Driver disk:** 05a898caa137cb2e24f1aa0f30784126a3e88276aaf80387af446d1e204bbb45 (901120 bytes; the Task 6 disk
    efecdfb9 was never published and is listed nowhere); 9f58337d (Transfer 2.2) is now PAULANET_DISK_PREVIOUS, 36bce70c (2.1) heads the older list. **Not yet in the disk store: the controller runs
    scripts/paulanet-disk-upload.ts before pushing master** (production serves the new digest as soon as it is live).
  - **Plan rulings:** T1 a changed switch (or a TRUST that changes the key) closes an idle connection so the board
    reconnects and hears READY 3 <b>; T2 names the web app would refuse are left out of VOLS/DIR and not counted; T3 DOS
    errors map to notfound (204/205), busy (202), denied (224), notdir/isdir (212), else io with AmigaDOS's words; T4 a
    GET's file not yet gone up when the connection drops leaves the queue; T5 requests go before queued uploads (never
    while one moves); T6 a second request while one waits gets `ERR busy`; T7 a GET whose name cannot go up gets `ERR io`;
    T8 DOS requesters are silenced (pr_WindowPtr -1) in browsing calls and every upload read; T9 the checkbox stores at
    once, `BROWSE` is for one run, `BROWSE SAVE` stores, `SAVE` alone leaves the switch, the window switches it off;
    T10 the driver disk is re-pinned in Task 6 (the self-host image fails on a pin mismatch; inert while browsing is off);
    T11 a volume whose device cannot be named is left out; RAM Disk's size is 0, free = free memory less 64 KB.
  - **Controller rulings from reviews:** (a) the net.c stale-hello close also waits for net.c's own send buffer
    (o_off == o_len) (Task 5 review); (b) a GET's file that fails after GOT adds a failed row in the window; (c)
    test_proto.c's junk-line test uses POST now (GET is a verb; a stray HTTP "GET /" gets one `ERR - bad` line).
  - **Final whole-branch review fixes (2026-10-30):** (1) a date the server would refuse (days > 999999, mins or ticks
    > 99999) goes out `0.0.0`, so one damaged date cannot fail a whole VOLS/DIR; (2) unticking stops work already
    accepted: a waiting request is answered `ERR <rid> off`, and a GET's file acknowledged with GOT but not yet sent is
    taken off the queue with `ERR <rid> off` (UP_FAILED "browsing is off") and never opened; (3) only mounted volumes:
    DIR/GET paths must start with a volume name or device name (ASCII case folded) that VOLS would send, else
    `ERR notfound` without touching the path -- keeps CON:, PIPE: and assigns (ENVARC:, SYS:, C:) out; a failed volume
    list there is `ERR io`; (4) a request whose id cannot be read (a scanner's "GET / HTTP/1.0") gets `ERR - bad` but no
    owner event; (5) the 32-volume list is one file-static array, not in each session (~7.5 KB saved per session); (6) a
    GET says "copying <path>" (the file is only queued at GOT); (7) Close() in a_close_r and UnLock/FreeDosObject in
    a_dir_close are quiet too (T8); (8) spec §3 gains the GOT/late-ERR contract, §7 two bench items; (9) README/ReadMe
    say how a Shell user switches browsing off. FS-UAE browse on the re-pinned binary: 3.1 and 2.04 pass all nine plus
    "BROWSE without SAVE stored nothing" (the mounted-volume check needed no harness change).
  - **Input to the firmware 1.22 plan (spec §3 "After GOT"):** `GOT <rid> <tag>` ends a GET's answer, but Transfer may
    later, whenever no other request is being answered, send `ERR <rid> io|toolarge|off <len>:<text>` for that GET (file
    unreadable or grown past 4 MB at its turn, or browsing switched off). The board must route such a line by its rid
    and post it as that request's piece (the server accepts it); the PUT carrying the GOT's tag may come later than
    other lines.
  - **Observed in FS-UAE:** every volume in VOLS gets a device (Ram Disk RAM:, Workbench3.2 DF1:, Work DH0:); RAM Disk
    shows size 0; an empty drive is not listed.
  - **Firmware 1.22.0 (spec §3) is the entry below; the A500 bench (§7) follows its TEST build.**
- **Firmware 1.22.0 (2026-10-31, plan `docs/superpowers/plans/2026-10-31-firmware-1-22-net-volumes.md`):** the board
  fetches `GET /api/device/req` when the poll's `req.v` moves (acking the v seen before the fetch), relays VOLS/DIR/GET
  to Transfer one at a time on protocol 3 (`WEBADF 3 <key>` -> `READY 3 <0|1>`), and posts answers in pieces of at most
  32 KB / 400 lines. GOT ties the GET to its upload (`"request"` on the open); late ERRs go as piece 1. Board-made
  errors: norx, old, timeout. State in PSRAM (`g_send_req`); against master `.data` 11092 (+0), `.bss` 430032 (+156:
  +132 for the feature, +24 for the req poll object; plan budget 128 B; accepted, heap floor checked on the bench),
  `.psram_noload` 7913164 (+45268, of 8388608). Rulings F1-F13 in the plan. Fix-round behaviors: a PUT from Transfer
  that crosses a request always gets its turn, a piece POST answered with a 4xx other than 401/408/429 is a refusal,
  and a GOT without a tag adds no entry. Final-review fixes: out of Network mode or with no Amiga address, both
  `xferAck` and `reqAck` report the poll's own version (C1: else the server answered every poll at once); the 5 s
  reconnect after a protocol 3 drop counts as work, so no 25 s long poll delays it (I1); during a copy the board
  fetches once more before each GET and VOLS/DIR go before GETs (I2, amends F9; `AR_FETCH_BYTES` 8192); PINGs go on
  while lines wait for an owed piece, only the PONG deadline is suspended (M2: Transfer drops a link silent 75 s);
  the req poll object is 48 B (M4); a failed GOT entry is never matched by tag. TEST build and the A500 bench (spec
  §7) next.
- **A500 bench 2026-10-31 (spec §7: 1-6 pass, 7 partly, 8: Transfer 2.4, 512 KB unsupported) and its fixes (merges db1170a6 fw, 0a7389ae web).** The bench Amiga
  boots WITHOUT its network: in a Shell, `AddNetInterface eth0` then `run PaulaNET:Transfer BROWSE`. Passed: 1
  (volumes), 2 (two levels; Parent remembered), 3 (file and drawer to STASH:, an 880 KB ADF to LIBRARY: in 84 s, which
  mounts and boots), 4 (Workbench:big, 1001 drawers: 3 pieces, cut row, 36 s -- after the fixes), 5 (browsing off: the
  reason row; Queue delivers), 6 (Transfer quit mid-listing: "Transfer is not running" ~5 s later); 7 partly (a disk
  gone between operations: "Object not found", no requester; mid-copy the board HOLDS the eject until the drive is
  idle, so a mid-copy pull needs a real drive); heap low-water 24,576 B; C1 (long polls ~25 s with DF1 out of Network
  mode). **8 (512 KB): Transfer 2.4 fixes Transfer's part; 512 KB stays unsupported** (operator: "go ahead" on the fix).
  Simulated with `NoFastMem` right after a reset (the A500 has 8 MB fast): `AddNetInterface eth0` alone leaves ~110 KB
  chip. Transfer 2.3 could not load (its BSS was ONE 189,924 B block: gui.c 117 KB + shell.c 49 KB, both static).
  **Transfer 2.4** (branch fix/transfer-512k): the queue's files are malloc'd per item (rx_upq 35 KB -> pointers), the
  Shell's and the window's state are calloc'd only in their own mode (BSS 23,768 B), the Shell form's private stack is
  8 KB (measured max on the A500: 2,582 B listing/GET/receive, 1,114 B drawer SEND + hand-off, 3,012 B a "Please
  insert volume" requester; the window keeps 32 KB), gui.c's library bases are defined (= NULL) so libstubs no
  longer auto-opens asl.library (~30 KB from disk) in Shell mode, and send() ENOBUFS (errno 55, seen at 512 KB) pauses
  200 ms instead of dropping. At 512 KB 2.4 now loads, connects and receives a file, but a 1000-entry DIR dies: the
  TCP/IP stack and PaulaNET.device have ~13 KB left, the Amiga goes silent (board: 8 frames in 40 s, "request
  timeout"). A real 512 KB machine also holds Workbench in that memory, so it cannot run the network at all; README
  says so. A 4 KB SO_SNDBUF/RCVBUF under low memory was tried and did not help (not kept). Bench at full memory with
  the pinned 2.4: 1000-entry DIR, an 880 KB GET, receives, the window (rows, status line), SEND of a drawer.
  FS-UAE: 3.1 send 29/29 (ver now 2.4), browse 10/10, shell; 3.2 browse 10/10; 2.04 shell. Review (opus): no Critical/Important.
  Deferred minors: rx_upq_init on a non-empty queue leaks (tests only); a failed malloc in a drawer walk is silent; the
  hand-off's "full, or the name is not allowed" also covers no memory. Driver disk **7b0c7ed5** (stored, read back);
  05a898ca (2.3) becomes PAULANET_DISK_PREVIOUS. GUI switch flip PASSED 2026-10-31 (A500, PiKVM keyboard
  mouse): unticking reached the server as browse_on=false 16 s after the click, re-ticking as true 26 s after.
  README screenshot of a NET: volume added 2026-10-31 (docs/screenshots/net-volume.png, a fake board in
  e2e/screenshots.shots.ts) -- spec §6 step 5 is complete. **fw 1.22.0 RELEASED 2026-10-31: seq 128 (1.22.0+gf508781d) promoted;
  GitHub fw-1.22.0 (Latest).** Found and fixed:
  - fw: `amiga_tcp.c` acked every byte on arrival into a 1 KB ring -- no TCP backpressure; now acked when read, ring
    48 KB in PSRAM (> TCP_WND), SRAM .bss -1,020 B; unread lines are acked before a close (FIN, not a once-sent RST that
    left Transfer "busy" ~67 s).
  - fw: "no PONG" ~20 s into a 1000-entry listing -- Transfer writes it into the Amiga's socket in seconds, it drains at
    ~1.5 KB/s and the PONG queues behind it: no PONG deadline while an answer is read (req_silent still applies); a
    piece posts 10 s after its first line (AS_PIECE_MS); every drop logs its reason.
  - web: a listing asked during a long copy waited (Transfer is serial) and failed at 60 s: its timeout now runs from
    the copy's last move (`copyMoving`), the pane says "once it has copied <file>" and does not give up (Pending.alive);
    pieces are signs of life too (active_at on every piece; label "N entries so far"; Refresh's stuck rule from
    active_at). NET: root rows say "browsable" or the missing thing (spec §5). Spec §4.1/§4.4 amended.
  - Deferred minors: amiga_tcp.c has no host test of the ack accounting; `alive` for a piece-arriving row is not
    recency-bounded (bounded by the 60 s expiry); an Amiga-side upload also blocks Transfer but only gets count in the
    copy exemption; a NET: pane opened straight into pending/failed has a blank title bar (no crumbs).
**Parked/deferred by the operator:** PaulaNET compression (LZSA2, pre-encode N+1); proof of possession at ingest.
Entries below marked SHIPPED/FIXED/FOLDED are kept for their history only.

- **Sharing on the hosted site -- VERIFIED 2026-10-28.** Two @example.test orgs on webadf.vercel.app, over real HTTPS
  to itself: `BASE_URL=https://webadf.vercel.app E2E_SIGNUP_GAP_MS=3000 pnpm exec playwright test e2e/sharing.spec.ts
  e2e/sharing-owner.spec.ts --project=desktop` -> 3/3 (owner UI; /api/shares; share, claim, browse, download, mount on
  a simulated board, first write -> own copy, unshare, revoke, link reuse refused). Teardown left 0 test users, shares,
  remote libraries, hidden games. The specs now check links/hosts against BASE_URL (73baaae). Open: one LOCAL run saw
  the remote mount answer 404 once (not repeated in 3 re-runs, trace lost); the spec now prints the body on failure.
- **Reorganize the Settings page -- SHIPPED 2026-10-28 (5e90908).** Operator's reason: mixed ownership; chose tabs over
  one grouped page because more settings are coming. /settings = Account (Preferences, Sign-in & password, Firmware
  updates, Delete account; keeps the section list), /settings/library = Sharing (full width), /settings/server = About
  this server. Shared layout with heading + tabs (AdminSections pattern, src/components/prefs/settings-sections.tsx).
  /about and More > About go to /settings/server; old #sharing/#about forward client-side; More marks only the most
  specific item. New settings go on the tab that owns them (yours / the org's / this server's).
- **Settings with a day-old session -- FIXED 2026-10-28 (fd875b3).** Better Auth's listSessions refuses a session past
  freshAge (one day) with SESSION_NOT_FRESH and Settings crashed on it (digest 3297751167, since A2 on 2026-10-23). It now
  redirects to /sign-in?expired=1&next=/settings with "Your session has expired. Please sign in again." and returns
  after sign-in; next= accepts same-site paths only (src/lib/sign-in-return.ts).

- **Library sharing (Remote libraries) -- SHIPPED 2026-10-28, merge e2526cc** (spec
  docs/superpowers/specs/2026-10-28-library-sharing-design.md, plan docs/superpowers/plans/2026-10-28-library-sharing.md;
  built unattended overnight, subagent-driven, 11 tasks + final review). Owner: Settings > Sharing makes a claim-once link
  per person scoped to collections or Everything; revoke/edit/delete. Recipient: Remote menu (phone: More menu), paste
  link, browse read-only, Mount DF0/DF1, Send to Amiga, Download. First Amiga write moves the disk into a local
  "own copy" title (games.copied_from, "Your copy of <name>'s library"); untouched hidden copies are purged on
  revoke/remove (ejected first). Server to server only; tokens hashed (owner) / AES-GCM sealed (recipient).
  Self-host: Caddy serves its internal root at /.well-known/webadf-root.pem; links from `tls internal` instances carry
  #pin=; WEBADF_SHARE_PRIVATE_ADDRESSES defaults 1 on self-host. **Migration 0050 applied to production by the controller
  before merge.** Verified: unit 3811, db 357, e2e sharing + sharing-owner (isolated DB), pnpm build; OMV parity
  (OMV owner with internal cert + pinned link -> Mac client: wrong/missing pin refused, claim once, listing, 880 KB ADF
  sha match, files); Caddy traversal probes return the app 404, never key material. **OMV runs the branch image tagged
  share-test** (WEBADF_IMAGE_TAG=share-test in its .env, .env.bak-share is the previous one) -- kept for triage; switch
  back to latest after the next web-* release. **Owed:** A500 bench of the first-write rule (mount a remote disk, save,
  see the own copy); Send to Amiga from a remote disk untested end to end. **Pre-existing bug found (not this
  branch):** admin delete of a user looped over EVERY org the user belongs to, wiping a shared org's data --
  **FIXED 2026-10-28**: deleteUserCascade only clears organizations the user is the last member of
  (src/lib/admin-delete.db.test.ts, RED->GREEN). Deferred minors are listed in the final message
  of the session that built it (ledger deleted).
- **PaulaNET compression experiments -- PARKED by the operator 2026-10-28 ("an experiment for later").**
  (1) Raw RLE toward the Amiga stalls with real file data (BestWB1.adf) even at a 1973.5 ns cell; single gaps up to
  ~180 cells read fine; MFM+LZ4 sends the ADF in 115 s. Root cause unknown (needs a stuck-batch dump). Rob PR #5 stands.
  (2) LZSA2 spike: branches `spike/lzsa2-board` (C codec, host tests vs reference lzsa, `wf pnet zbench`) and
  `spike/lzsa2-68k` (m68k/lzsa2 decoder, vamos tests + cycle table). Fast board encoder: ~5-8% smaller than LZ4 for
  +16-39% encode time; 68000 decode 1.5-2.1x slower than LZ4. (3) THE REAL LIMIT: the board encodes on core0's read
  path with PNET_PACK_LZ4_BUDGET_US 500 us, but a full ~15 KB batch takes ~9 ms (PSRAM), so most frames of a full
  batch go MFM unencoded (ADF send: budget spent in 175 batches; 384 LZ4 / 300 MFM). SRAM can't fund the buffers (24 KB
  heap free under TLS; PBUF pool is the stall-tuned one). The fix if resumed: pre-encode batch N+1 off the read path
  while the Amiga reads N -- write a design first. Bench board left on TEST seq 123 (1.21.1+gc324fbd); seqs 120-123
  are TEST, never promote; leaving TEST needs a release above 123.
- **Polish -- SHIPPED 2026-10-27, merge 75f8be2.** (1) Devices: the card's four figures are a wrapping row, not four
  equal columns; the MAC never breaks and the firmware breaks at spaces first (`overflow-wrap: break-word`), so neither
  splits mid-token at 1024-1440 (`e2e/devices-card-layout.spec.ts`, 1440/1280/1024/390, RED->GREEN). (2) Library: a
  phone card's footer wraps instead of truncating the kind pill and disk count; the ⋯ keeps to the right edge
  (`library-card-footer.mobile.spec.ts`, RED->GREEN; seeds the kind by pointing its own blob at a real Amiga demo
  TOSEC entry). (3) disk-sets "a crawl through the edge ring" was a load-sensitive TEST defect, not a product bug: a
  boundingBox() after every 1 px step slowed the crawl's events to ~1 px / 50-100 ms, below the edge's inward-creep
  floor (3 px per EDGE_REST_MS, ~15 px/s) where a crawl counts as a rest by design. Proven with a simulated 20 ms
  per-step load (old walk 4/4 red). Now the crawl is measured in the page every frame and its speed kept by the clock;
  passes 4/4 under six busy-loop processes; full disk-sets 25/25. Rule break: the all-mobile batch ran 11.1 min
  (62/62 green).
- **Admin password reset -- SHIPPED 2026-10-26, merge 8022d34** (operator request; bounded, no spec). Admin › Users gets
  "Password…" beside "Delete…". The ADMIN types their own current password (the throttled `stepUpGate`, same tally as
  the firmware update), then the server generates a password (4x4 from an alphabet without I/O/l/0/1, ~93 bits),
  sets it through better-auth's own hasher/adapter, deletes all the user's sessions, and answers it once (`no-store`)
  with Copy. Rulings: no self-reset there (aria-disabled row, route 409 `self`; Settings › Account already asks for the
  current password); an account with no credential row is refused, not given one; not emailed (self-host parity: mail
  may be unconfigured); the user is not forced to change it. `POST /api/admin/users/[id]/password`, unit 12/12, e2e
  `admin-password-reset.spec.ts` 2/2 + admin regression 50/50.
- **Library multi-select -- SHIPPED 2026-10-26, merge 4a435e9** (spec `2026-10-26-library-multi-select-design.md`, 20
  rulings; 8 "Delete 12 titles" and 12 "bulk delete keeps titles a board holds" operator-confirmed). A "Select titles"
  toggle by the grid/table switch; boxes on cards and title rows; a sticky bar (All on this page, count incl. other
  pages, Move to collection..., Delete..., Cancel). Selection survives paging, grid/table and sort; another view ends it.
  `POST /api/games/bulk` (`move` | `delete`, zod strict); delete previews first (`dryRun`) and OK sends only the
  preview's deletable ids. Held = DF0 mounted (any state), DF1 pick, DF1 content; late-holder ejects run before the
  transaction and match by disk id, by sha only when no other disk of the org shares it. Phone: 44 px targets, bar
  clear of the tab bar. Final review 0 Critical; its one Important (a dialog outliving its selection) was not reachable
  -- the bar remounts on Back and unmounts on an emptied view -- pinned by MS-20/MS-21 instead. Deferred minors: DF1
  content hold over-keeps a selected duplicate whose twin is the DF1 pick (and names the wrong drive); a disk moved
  into a deletable title in the ms between read and delete goes without an eject; Move keeps a target deleted
  elsewhere (repeated 404); an abandoned write session holds its title indefinitely; a title deleted during a move
  gives 500; "Move to collection..." wraps at 390. Pre-existing e2e failure (also at e1cc582): disk-sets "a crawl
  through the edge ring". Flake once: create-adf "renaming on the card".
- **Phase C9 GitHub page -- SHIPPED 2026-10-26** (Phase C done). Every README image retaken from the redesign (13, two
  new: `drive-menu.png`, `phone-more.png`); README checked line by line (WebFloppy name, drive menu, phone tab bar,
  PaulaNET, URL upload, .dmz, PN532, the /about redirect, firmware 1.21.1) and a "Bugs and ideas" section inviting GitHub
  issues. `pnpm screenshots` runs end to end again: it waited only for the one 45 s identification sweep after upload,
  which drains a queue shared by every library on the server in no order -- an e2e DAT import re-queues all ~312 blobs.
  The shots spec now runs `sweep()` itself in 30 s passes until the demo's own disks are decided (gives up at 240 s;
  re-run continues). Every shot masks emails; the only board name is the demo's A500; controller opened all 13.
  Seen in the new shots, not fixed (backlog): Devices at 1440 px breaks the MAC and firmware values mid-string; library
  card footers truncate at 390 ("De…", "1 di…"); the Upload shot is taken before the board can receive (no chip, "No
  board can receive files yet") while the Devices shot shows it online on 1.21.1; About in the shot reads "Self-hosted"
  with Vercel Blob storage (the dev copy has no SELFHOSTED=false). Product gap: the post-upload identification sweep does
  not put the new upload's disks first, so a real uploader can wait behind a backlog until the 03:00 cron.
- **Phase C8 Header drive menu, simple version -- SHIPPED 2026-10-26** (merge 79d7c07; spec
  `docs/superpowers/specs/2026-10-26-phase-c8-drive-menu-design.md` (25 rulings), plan
  `docs/superpowers/plans/2026-10-26-phase-c8-drive-menu.md`; operator's reference: a chip and a one-card panel).
  Chip: 40 px, 14 px text, board name + disk + `WP` tag, no n/N count, capped at 240 px from lg. Slots: a member gets
  1/1/2 chips at 1280/1536/1920 (was 1/2/3; `MAX_CHIPS` 2), "+k" for the rest (narrowed to px-1.5); a super-admin with 2+
  boards gets the compact control up to 1535. Below xl one compact control: with one board it is that board's chip
  (from lg to xl capped at 120 px, face = dot + shrinking name + chevron; the disk and tag in its title), with 2+ it is
  "Drives n" (Ruling 5 -- a board count, not the removed n/N). Menu -> Base UI Popover panel: "Controlling" + "Manage
  devices", one card per board (disk icon, "<board> · DF0", "<title> · disk n of N" -- the title truncates, the count
  stays, Online/Offline pill, offline "last seen ..." or "never seen", Write-protect switch, Next: disk n, Eject, gear).
  Offline boards keep live controls (Ruling 10; changes reach the board on reconnect). Every action: aria-disabled +
  in-flight ref guard + try/catch/finally (a double click sends once). Focus: Escape/outside press back to the chip; a
  link press back to the chip (final review -- Next 16 moves no focus on navigation); a live update never moves focus;
  a deleted board's open panel rescues to the wordmark. The gear goes to `/devices?settings=<id>`: Devices opens that
  board's Board settings once and strips the parameter (foreign or unknown ids open nothing). The phone panel stops
  above the tab bar with 44 px targets and scrolls inside itself. Deferred minors: busy Next reads "Switching…"
  without the n-of-N context; a second gear press from /devices adds a history entry; at 1280 with a Windows classic
  scrollbar a member's chip + "+k" sit ~8 px from the nav pill (no overlap); a super-admin with one board at
  1024-1082 sees the nav pill scroll; relative() rounds 59.6 min to "60m ago". A dev "1 Issue" badge appeared once in a
  390 screenshot; a console probe did not reproduce it. e2e: collections must run per project (12.3 min with both).
- **Phase C7 Phone layouts + About into Settings -- SHIPPED 2026-10-26** (merge 4efffae; spec
  `docs/superpowers/specs/2026-10-26-phase-c7-phone-about-design.md` (30 rulings, measured at 390/640/768/1000), plan
  `docs/superpowers/plans/2026-10-26-phase-c7-phone-about.md`). Below lg (not sm -- Ruling 1: the nav clipped from 640 to
  1023 px) both shells are one 60 px row plus a four-tab bottom bar (Library, Devices, Upload, More; More holds Help,
  Settings, About this server, Admin for admins, Sign out -- Ruling 4, so Help is two taps on a phone); gear and Sign out from
  lg; toasts above the bar; Sign out gained try/catch/finally ("Could not sign out"). About is the `#about` section of
  Settings (between Firmware updates and Delete account); the header (i) is gone at every width; `/about` is a 307 in
  next.config.ts to `/settings#about` (self-host parity). Phone search: a 44 px `search-open` opens a row with the field and
  Cancel; the scrim sits under the bar up to lg and closes on click (no tap fall-through); the row closes on navigation and
  when the viewport crosses sm. 44 px targets: `.seg` items wrap below sm, the named buttons, "?" 40x40 hit area. Library:
  collections are a chip row below md (no reorder on a phone -- Ruling 16; from 768 still), table rows three columns with a
  facts line; focus after a collection delete goes to Uncategorized. Devices: head buttons full width, `Change second drive`
  reveals the DF1 radios in place. Upload: two 96 px tiles side by side (drop sections `display: contents` below sm), Staging
  in the first screen. Admin: section tabs wrap, Invites rows stack like Users. `devIndicators: false` (the dev badge
  covered the first tab in e2e). Collection Delete keeps `window.confirm` (pinned; backlog an in-app dialog). Controller
  rulings: the Help `#topic` re-jump (spec Ruling 26) was NOT built -- no test could make it fail, even with scroll anchoring
  off; check /help#topic on a real iPhone. Owed on a real iPhone: VoiceOver on the Upload tiles (`display: contents` region
  role), the Help hash landing. Deferred minors: no viewport-fit=cover (safe-area inset 0 on iOS); Sign out shows no busy
  state; Send tile says "Pair a board first" when the board is paired but its firmware is too old; upload input aria-labels
  differ from the phone tile words; df1-change label swaps to Done; Change second drive shows on a board without second-drive
  capability; rotating past sm with df1-change or the desktop search field focused can drop focus; chip row is links in a nav;
  C7-06 checks only the Staging heading top. Flake seen once: library-paging "switching to the table keeps the page".
- **Phase C6 Admin -- SHIPPED 2026-10-26** (merge 8d943f7; spec `docs/superpowers/specs/2026-10-25-phase-c6-admin-design.md`
  (39 rulings, Ruling 20 operator-confirmed, Ruling 8 amended in the build), plan `docs/superpowers/plans/2026-10-25-phase-c6-admin.md`).
  Overview (tiles, boards-by-firmware bars, Needs attention; own loading frame via route group `admin/(overview)/`), Users
  (typed-address delete dialog; rows stack below sm with explicit table roles so Delete… is reachable at 390), Invites (no
  confirm on Revoke, operator), Scan (cards; "% recognised" = matched / decided, never rounded up to 100 with a miss left; Run
  now with no confirm, operator), Firmware (filter, Promote dialog; under `?show=test` the refresh waits for Close). Focus after
  a delete/promote/revoke goes to the h1 via a success ref; every busy control is aria-disabled + guard with try/catch/finally.
  Operator asks folded in: the four-colour stripe is gone from every disk icon (logo and the Devices drive drawing keep it).
  admin.png added with every address masked (not yet linked from the README -- C9). Also fixed: admin-scan's DAT test chose
  the file before hydration (red on master). Controller rulings: operator address hidden below xl on the admin header (spec
  §1.1 said shown below sm); tosec-scan mobile not re-run (server spec, desktop 8/8). Deferred minors: delete succeeding but
  its JSON lost reads "could not reach" with the dialog open; PageHeader h1 ring also on mouse click app-wide; Scan notes
  `role=status` re-announces over Run now and loses list semantics; Run now catch wording; malformed 200 reads "could not
  reach"; 30 px row buttons; Needs-attention e2e branches on live data; duplicate row keys for two memberships; filtered count
  and list are two round trips; weak ARIA assertion at 390; admin shot never run inside the full `pnpm screenshots` flow
  (that flow stops at the identification wait on live data); no by-hand phone pass. e2e: admin-scan 8.7 min and tosec-scan
  14.6 min (desktop only) -- split them with `--project`/`-g` to stay under 9 min.
- **Phase C5 Settings, Help + "?", Search, Sign in -- SHIPPED 2026-10-25** (merge f6d1941; spec
  `docs/superpowers/specs/2026-10-25-phase-c5-settings-help-search-signin-design.md` (41 rulings), plan
  `docs/superpowers/plans/2026-10-25-phase-c5-settings-help-search-signin.md`). Shared `SegRadioGroup`/`SideNav`/`PageHeader
  flush`/`SortSelect bare`; Settings with a sticky section list, four cards, radio rows (10 e2e selectOption sites now click
  radios), a firmware switch keeping A2's meaning (Ruling 10), busy controls aria-disabled + guard (never `disabled`; Cancel/
  Escape blocked in flight; idle close clears the form); Help keeps every topic on one page (Ruling 12) in four groups with a
  filter, nav once inside a <details> open on the server, closed on phones after hydration, scrollable aside; the "?" is a
  round trigger with an ink popover and "Read the full topic"; Search keeps the header field as the only input, a 600 px panel
  anchored to the header with a scrim, disk icon + kind per row (`/api/search` gains authored/hasHd/hasHfe/kind via the
  org-scoped `kindsForGames`, additive, Ruling 24), modifier/IME keys ignored, Escape still clears and blurs (Ruling 22);
  Sign in / Create account: split frame with hero, `authErrorText`, the submit renamed "Create account" (Ruling 35: 10 e2e
  sites in 5 files, invite code first), the first-admin log line and docs/README/.env.example/docker-smoke follow it, no
  "Forgot your password?" and no GitHub link (Rulings 33, 41). Found and fixed in the final pass: a dropped connection left
  Change password / Sign out other browsers / Sign in / Create account stuck busy (try/finally); a full load of /help#topic or
  /settings#section could land elsewhere or mark the section above (the browser's jump ran before the streamed sections,
  and the jump's scroll counted as the reader's) -- SideNav now jumps once on arrival and ignores those scrolls for 600 ms;
  the docker smoke grep would have failed the image workflow on the new log wording. Deferred minors: scroll marks dropped
  during the 600 ms click lock; filter hiding the current Help item leaves none current; phone /help#topic reload jumps when
  the Topics list closes; arrow keys on a Preferences row save once per step (out-of-order replies can show an in-between
  value); search rows prefetch while typing; fixed scrim vs absolute panel on page scroll; no scrim below sm (iOS tap-away
  leaves the panel open); ctrl/cmd-click on a result clears the query; SegRadioGroup `disabled` uses native disabled (no
  caller); "?" 24 px target and auth switch links 36 px (spec values); auth busy guard reads render state; "Read the full
  topic" aria-label can drift from its text; 1040 px hero test asserts overflow only; bootstrap.db.test pin not run here
  (needs TEST_DATABASE_URL); docker smoke not run here.
- **Phase C4 Disk files -- SHIPPED 2026-10-25** (merge a7cbd5d; spec `docs/superpowers/specs/2026-10-25-phase-c4-disk-files-design.md`
  (35 rulings), plan `docs/superpowers/plans/2026-10-25-phase-c4-disk-files.md`). Disk card + version banner (volume-header.tsx
  gone), FilesCard with the tree kept (R2), an always-visible row ⋯ menu incl. Send (R11), eight protection bits (R13), selection
  bar, History panel that collapses (R24), one shared restore confirm (`restore-dialog.tsx`, Modal 440, darker amber, R27; restore
  returns to current, R7; 503/generic keep it open, 409/404 close it; a 409 mounted refusal sends focus to #history-heading), drop
  bar under the list without Browse (R18/R19), loading skeleton, Disk files contrast pairs (lowest 4.69), disk-files.png. The
  mounted-disk write guard is unchanged on every write path (final review checked each). Found and fixed on the way: a drizzle
  query's `.catch` re-ran the query (wrap in Promise.resolve); the archive-drop-folder flake was real -- the tree's native drop
  receiver registers in an effect after hydration, so an early drop was a silent no-op (25/25 probe); now the tree carries
  `data-native-drop=ready|pending`, an early drop toasts "Not ready yet" (a DataTransfer cannot be queued), synthDrop waits for
  the marker; mobile:455 was a >30 s test, not a bug. Final fix pass: focus no longer drops to body after selection-bar Cancel or
  staging Clear. Open flake: "a plain file dropped on a folder row" twice "no game card after createAdf", cause unproven
  (createAdf now waits for hydration + the create response; green since). Deferred minors: help text says only History's
  Restore… asks first; history load-failure card lacks the History heading; row menu Send accessible name differs from its
  visible words; an open rename/move/delete form stays open when the page turns read-only (pre-existing, writes still refused);
  skeleton stacks the disk icon below lg (~90 px phone jump, C7); VersionBanner unused restore prop; protection-chips test covers
  one bit string; disk-card/banner unit gaps; selection done() focuses before refresh; 390 check measures the row not the name;
  edit-guard e2e gaps; banner h1 focus before router.replace; drop bar volume name / "Free space unknown" unasserted; DropStaging
  effect has no deps; contrast test hardcodes parentBlock 880.
- **Phase C3 Upload -- SHIPPED 2026-10-25** (merge 05dc423; spec `docs/superpowers/specs/2026-10-25-phase-c3-upload-design.md`
  (33 rulings), plan `docs/superpowers/plans/2026-10-25-phase-c3-upload.md`). Page header + two drop cards (`drop-card.tsx`; whole
  card is the drop target, only drags carrying Files are handled, no-board card cancels file drops), staging section with a
  radiogroup filter (aria-checked, roving tab stop, Alt/Ctrl/Meta ignored), refresh/unreadable-first-read states in words,
  Clear finished always shown, `staging-row.tsx` (one line from xl, stacked below; names/paths wrap), row actions (Stop/Delete/
  Cancel red, Retry filled, arriving = Stop only), in-app confirm focusing Cancel, focus to the Staging heading (visible ring)
  when a focused row/button vanishes, upload loading/empty states, Upload contrast pairs in e2e (lowest 4.69), upload.png.
  e2e from-amiga "Send to an Amiga queues" had been red on master since d701666 (MAC labels; only upload-staging was run then)
  -- fixed here. Rulings worth a look: drop cards side by side only from lg; empty card space no longer opens the picker;
  Fetch button 44 px; help word cap 280. Deferred minors: drop-allowed cursor on no-board/busy cards; Clear finished keeps ink
  text while clearing; staging-reading 12.5px/px-4 vs 13/px-2; garbled comment topics.tsx:483; empty actions span gap; row/
  loading/empty unit tests don't assert colours/sizes/icon; row wrap e2e only at 1100; null-pct arriving reads "0 %" without
  a bar; focus tests wait up to 30 s for live refresh; ACT_PRIMARY keeps a 1px border; Safari dragleave blink; hover and real
  drag unverified in a real browser. Pre-existing: mobile.spec.ts:455 (disk-page drop strip touch drag) red on master (C4).
- **Phase C2 Devices -- SHIPPED 2026-10-25** (merge 3d12b1f; spec `docs/superpowers/specs/2026-10-24-phase-c2-devices-design.md`,
  plan `docs/superpowers/plans/2026-10-24-phase-c2-devices.md`; 35 spec rulings). Modern card: DriveArt SVG + DriveGlass (the
  live display.wasm OLED is the button that opens the display editor), drive box / Transfer box, DF1 radiogroup (Off / Next disk
  of the set / Network / Any disk; roving tabIndex, aria-disabled while saving, falls back to the first enabled radio),
  Board settings modal (Disk at startup draft + Save to board, NFC row, Delete), display editor in a Modal (940), shared
  `src/components/ui/modal.tsx` (Base UI Dialog), PageHeader h1 `tabIndex={-1}` app-wide, devices loading/empty states,
  Devices contrast pairs in e2e, `mountedGameId`/`desiredGameId` from org-scoped joins (db test). Follow-up 3fed241
  (operator request): the OLED is drawn 2x (180 of 304 art units; case 304x155 / 304x200). Rulings: Disk at startup saves via
  the modal's Save; DF1 input during a save is ignored, not queued; display modal stays two Modal instances. Deferred minors:
  online card's Last seen frozen while online (<~1 min); mounting disk shows the old disk's colour/tab (spec 4.1 literal);
  display editor Panel/scale radios ink-filled not segmented; desktop MAC breaks mid-token, firmware cell 4 lines; focus to
  body if a card is deleted in another tab while its modal is open; boards help lost "and their history"; no Modal unit test;
  bootDisk not in the live-refresh fingerprint; delete confirm has no focus trap; no Home/End on display radios; help doesn't
  say Reset acts at once. Pre-existing: lint purity in admin pages (area 6); help.spec "Enter opens the ?" order-dependent flake.
- **Phase C1 Library + Title -- SHIPPED 2026-10-24** (merge 1d930b6; spec `docs/superpowers/specs/2026-10-24-phase-c1-library-title-design.md`,
  plan `docs/superpowers/plans/2026-10-24-phase-c1-library-title.md`; 24+ rulings in the spec and ledger). Card actions moved
  into a portalled ⋯ menu (`title-menu-<id>`, controlled Mount/Fob/Move/Delete dialogs), 4:5 cards with DF0 pill only, table
  restyle (DiskIcon rows, folder glyphs, DF0 pill, `--mounted-bg`), title hero (`title-pills`, edit panel portal), disk rows
  (format pills, protect switch, DiskIcon `drive` DF0/DF1), empty/loading/state cards, `hasHfe` on list rows (HFE grey).
  disk-sets "in a collection" e2e fixed (streamed cards: wait visible before boundingBox; 1204 hit dnd-kit auto-scroll).
  Deferred minors: aria-labels lack visible menu text (spec kept labels), hex literals beside tokens, dead CardMountDialogOwn /
  TitleControls pass-through, rail count inside its link, focus to body after menu Delete, row colour hashes disk id vs
  card game id, ⋯/grip touch targets below md. Pre-existing at merge: lint react-hooks/purity in admin/(overview)/page.tsx and
  admin/scan/page.tsx (area 6), mobile:133, time-machine 212/268, display-layout 287.
- **Phase B foundation -- SHIPPED 2026-10-24** (merge 77bc163; spec `docs/superpowers/specs/2026-10-24-phase-b-foundation-design.md`;
  plan `docs/superpowers/plans/2026-10-24-phase-b-foundation.md`). Cream/ink/amber palette on the existing token names (AA-safe
  #6E6657 muted-2 and #A84C16 amber text), Bricolage Grotesque/Geist/Geist Mono via next/font (self-hosted at build), flat
  cards, `--scrim` + `.wf-modal` on all 13 modals (`.glass-card` and `.wf-modal`/`.seg` live in `@layer components`),
  pill/button/card/seg/DiskIcon, new header in both shells, rename to WebFloppy (six strings + icons; lowercase wordmark).
  The header nav is in flow below xl (absolute-centred from xl) so it never runs under search (`e2e/header-overlap.spec.ts`);
  the admin email is hidden 640-1279. Open, owned by Phase C: the app nav fits 640-~1000 only by scrolling (31px at 640) --
  area 7 decides bottom bar up to md or a narrower search; pill centring differs between shells at 1280-1535; minors
  deferred: .seg toggle 40/48px and wraps at 390, faint search keyboard highlight, tosec-scan spec 9.9 min (split it).
  Pre-existing e2e failures at merge: mobile:131, time-machine:267 (loading.tsx 200), time-machine:212 and
  display-layout:287 (timing races).
- **A7 Admin -- SHIPPED 2026-10-24** (merge 4c37c0e; spec `docs/superpowers/specs/2026-10-24-admin-a7-design.md`;
  migration **0049 `invites.revoked_at`**, applied to production by the controller before merge). Overview: board
  tiles (Paired / Online now / Seen in 7 days), Boards by firmware among boards seen in 7 days (a current
  distribution -- no per-day history exists), Needs attention (error in 24 h, behind the current release, offline 1-7
  days; 20 max). Invites: Revoked state (revoke keeps the row AND expires it, so a rollback to pre-A7 code still
  refuses it), Used by (recorded in `user.create.after`; "—" for older codes), Copy code / Copy link (browser origin,
  self-host safe); the self-host bootstrap no longer treats a revoked code as live. Firmware: Current / Release / Test
  tags, boards per version, GitHub link, paging (25), **Promote to release** (`POST /api/admin/firmware/[id]/promote`:
  a notes edit -- notes are unsigned -- after checking the stored bytes' sha256 against the row and
  `refuseImageMarkers` with the NEW notes; the GitHub release still comes from `pnpm firmware:publish --github-only`).
  Scan: Demozoo status line. Deferred minors: attention query reads the whole 7-day fleet; promote has no password
  step-up and no focus trap; TEST rows sharing a semver link the same tag.
- **A6 Upload -- SHIPPED 2026-10-24** (merge df042b6; spec `docs/superpowers/specs/2026-10-23-upload-staging-design.md`;
  no migration). One **Staging** list on /ingest for to-library (browser rows, this visit only), to-Amiga (transfers)
  and from-Amiga (amiga_uploads), every board's rows, filter with counts, Clear finished (by row keys; never a stored
  Amiga file), Open title after an ingest. `GET /api/staging`, `POST /api/staging/clear`; Stop sends
  `DELETE /api/uploads/:id?only=receiving` (409 if it finished meanwhile). Signed-out (HTML 200) answers are failures
  everywhere in the list. The list scrolls inside 36rem on desktop. Deferred minors: "Reading the list…" stays if the
  first poll fails; focus falls to body after a Delete; dev server logs "destination stream closed early" (pre-existing).
- **A5 Disk files -- SHIPPED 2026-10-23** (branch feat/a5-disk-files; no migration). On /disks/[id]/files: a name
  filter (opens folders holding matches; not remembered) and **Hide .info files** (prefs `browse.hideInfo`, own
  saver). Row checkboxes + a selection bar: **Download .zip** (GET files/zip?blocks=, fflate streaming `Zip` so a
  `__proto__` name survives; case-insensitive top-level dedupe; `.`/`..` become `_.`/`_..`; 422 `unreadable` names
  the file), **Move to…** and **Delete** through the new POST files/bulk -- ONE commit, all or nothing, entries
  under a selected folder go with it. The selection is pruned on every tree change (freed blocks get reused) and
  the bar says how many selected items the filter hides. **Protection bits**: click `----rwed`, eight toggles;
  PATCH files/[block] `{protection}` (0..0xff), `setProtection(adf, parent, block, bits, mask)` changes only the
  low eight bits (xdftool-checked 2026-10-23). **"new in vN"** from the loaded history (`disk-history/added-in.ts`;
  a rewind restores the earlier mark; a move still shows as new at its new path; only the detailed newest
  versions). **Undo** in the toast after a drop and a bulk move/delete: applyDiskEdit now returns the recorded
  `seq`; Undo = POST restore `{seq: seq-1, ifHead: seq}`, refused 409 `changed_since` once anything else wrote.
  Like every writer, setProtection ignores the FFS directory cache (DCFS) -- worth a refusal when that is next
  touched. Also fixed: `synthDrop` (e2e/drag-drop-helpers.ts) now waits for React to hydrate its target --
  archive-drop-folder :170/:196 and disk-drag-drop :292 failed on master too (drop before hydration).
  e2e: disk-files-a5.spec.ts (8, 90 s budget: an Undo restore takes ~20 s against the live DB).
- **A4 Devices -- SHIPPED 2026-10-23** (branch feat/a4-devices, migration **0048_last_disk applied to production
  2026-10-23** before the push). `devices.last_disk_id` (FK disks, SET NULL): clearDesired sets it to
  coalesce(desired, mounted, previous), so every web eject (card, chips, library, disk delete) remembers the disk;
  board-side empties (Disk at startup "No disk", NFC) do not. An empty DF0 shows **Re-insert last disk** (title,
  disk N) on the card (`reinsert-button.tsx`), an ordinary mount with Undo = eject. DF1 menu: Off / Next disk of the
  set / Any disk (read-only) / Network -- Next and Any are both the stored 'df1'; Any shows while a pick exists;
  choosing Next with a pick ejects it; choosing Any with none turns DF1 on and says it follows the set until a disk
  is mounted into it (the firmware cannot hold DF1 empty). Help and its test now name Next disk of the set / Any disk
  (reverses D4's "On"). Also fixed: second-drive.spec's exact mount answer (broken by A3's `undo`), two
  devices-page layout tests that measured before the streamed cards arrived (since A1), and user-prefs.db.test
  missing `pageSize: 48` (since paging 76e8a70). e2e: reinsert.spec.ts (1), second-drive.spec.ts (+2).
- **A3 Library -- SHIPPED 2026-10-23** (branch feat/a3-library). Move to collection… (folder icon in the title
  controls, cards and rows; a picker of the org's collections minus the one you are in; add then remove, so a
  failure leaves the title in both, never neither; `move-to-collection.tsx`). Undo in the mount toast: the mount
  route now answers `undo: { diskId }` (DF0's confirmed disk / DF1's pick before the request, `lib/mount-undo.ts`);
  Undo re-mounts it as a cancel, or ejects (DF1 eject with {drive:'df1'}) when it was empty. Header search: titles
  show "in <collections>" / "Uncategorized" (org-scoped subquery in lib/search.ts); a Help group (≤3, client-side
  `lib/help/match.ts`, title then short text) opens /help#id. The progress bar was removed the same day
  (9bef0ae, operator: the loading placeholders replace it). e2e: library-a3.spec.ts (4).
- **A2 Settings / account -- SHIPPED 2026-10-23** (branch feat/a2-account). Settings in the approved board's order:
  Preferences (now save as each field changes, only that field; "Saving…" / "All changes saved" / "Couldn't save. Try
  again" with the field put back; no Save button), Sign-in & password (email; Change password via better-auth
  `changePassword` with `revokeOtherSessions: true`; "Signed in on N browsers" + Sign out everywhere else via
  `revokeOtherSessions`), Firmware updates (unchanged), Delete account (`DELETE /api/me/account` {password,
  confirm:"DELETE"}: DELETE checked first, then the throttled `stepUpGate`, then refused 409 if `otherMemberCount` >
  0, then `deleteUserCascade` -- boards get 401 next check-in, which the firmware takes as erase-token-and-pair; this
  path is read from device_client.c/main.c and covered by e2e at the API, NOT yet watched on a real board). e2e:
  account.spec.ts (5); user-settings/library-table/library-paging updated for autosave.
- **A1 States -- SHIPPED 2026-10-23** (branch feat/a1-states). `error.tsx` in (app), (admin) and the root (a shell
  failure), plus `global-error.tsx`: "This page didn't load", Try again (`retry()`, re-fetches), `Reference:
  error.digest` (matches the server log; absent for browser-only errors). `(app)/not-found.tsx` "That isn't in your
  library" for notFound() on titles/disks; root `not-found.tsx` "Page not found". `(app)/loading.tsx` (generic) and
  `library/loading.tsx` (card grid) placeholders; the top progress bar still runs. Shared parts:
  `components/shell/state-card.tsx`, `error-view.tsx`, `skeleton.tsx`. Dev-only test pages `/dev/fail` and
  `/dev/slow` (404 in production). **Consequence:** with a loading.tsx the response streams, so a notFound() page now
  returns HTTP 200 (Next adds `noindex`), not 404. Four e2e checks that asserted a page 404 for another tenant's or a
  deleted title/disk (game-detail, disk-sets x2, adf-browser) now assert the not-found card and the absence of the
  other org's title; API routes still 404. e2e: states.spec.ts (5).

- **FOLDED INTO the two-pane file manager (2026-10-28).** **Unified staging area** (operator, 2026-10-21): the disk upload/Browse area and send/receive (Send to Amiga, From
  the Amiga) should share one stage area, or at least reusable parts. Brainstorm first; announced to the testers as
  "pending the new design build", so it rides with the redesign.

- **"Put on a disk" from the From the Amiga area** (operator, 2026-10-19, "makes sense maybe later on"): pick one or
  more uploaded (non-disk) files and write them into a new or existing ADF, then optionally add that ADF to the
  library. The pieces exist (Browse's file operations / staged drop into a folder, `registerUploads`); not built with
  the Amiga->web feature (spec 2026-10-18, Add to library stays a per-file button for disk images only).
- **SHIPPED 2026-10-28 (e2526cc), see "Library sharing" above.** **Shared / remote libraries** (operator, 2026-10-18), "much like you can on plex.tv (self hosted)":
  - **Sharing:** a library owner invites people with **one-time links** (no email). The owner can add and revoke
    members per library.
  - **Access:** ADFs **stream from the owner's origin server** (another webadf instance, self-hosted or ours), only
    once the owner has set up and authorized the connection.
  - **Access model:** one **library API key per allowed user**, issued when they accept the invite. Revoking that key
    removes their access at once.
  - **Boards:** a member's WiFiFloppy uses that key to fetch ADFs from the other library, so the board never holds
    the owner's own credentials.
  - **UI:** a new **"Remote libraries"** menu item: the libraries you can see, invites you have sent and received,
    members per library.
  - **Security to design:**
    - keys are scoped to read-only library + disk streaming, never write or admin;
    - keys are stored hashed on the origin;
    - one-time links expire and are single-use;
    - rate limits on the origin;
    - streaming goes through the member's own server (a proxy, so the board talks only to its home server) rather
      than the board calling foreign hosts directly, to be decided with TLS and pinning in mind;
    - audit of who fetched what;
    - what a member may cache (time machine / write-back must stay local; remote disks read-only).
  - **Self-host parity:** must work between two self-hosted instances and between self-hosted and ours.
  - **Shape:** architectural; brainstorm, spec, plan.

- **Documentation for file transfer** (operator, 2026-10-18; since 2026-10-21 the program is Transfer 2.1, 3cd): describe the new Send to Amiga feature end to end in
  the user-facing docs: the README and the docs the GitHub page links to, plus a check of the in-app help. Cover:
  - Receive on the PaulaNET driver disk (Install, Workbench icon, Shell form `Receive TO`, the saved folder);
  - the Upload page's Send to Amiga card, the queue, Clear finished, and the Browse/title-page Send buttons;
  - limits (4 MB per file, 32 files / 16 MB queued, 24 h wait);
  - LZ4 (fw 1.16.0+, re-run Install, the per-CPU table);
  - troubleshooting ("The Amiga does not answer", "Start Receive on the Amiga", AddNetInterface eth0).

  Screenshots like the Discord post's (no private file names).

- **SHIPPED (4f0ff2b, migration 0043; Settings › Account since 5e90908).** **Per-user web app settings** (operator, 2026-10-18): settings that belong to the user, not the org or the board --
  start page, sort orders (library, Browse, sets, collections), and similar view preferences. Stored server-side per
  user (so they follow the user across browsers), with today's behaviour as the default; a Settings page section to
  edit them. Self-host parity applies.

- **SHIPPED (table 4a7fcd2, folders and minors 3ce).** **Library table view on par with the grid, plus folder browsing** (operator, 2026-10-18): the table listing should
  do everything the grid view does (actions, selection, drag and drop, badges/status, sorting, filters), and could
  add a folder tree so categories are browsed like folders. Start by listing what the grid does that the table does
  not; decide with the operator what a "category" folder maps to (collections, sets, identified groups) before
  building it.

- **NFC: tags detected only rarely -- a regression** (operator, 2026-10-17): "not being detected - only rarely. Was
  working in previous firmwares." Operator: it started "a bit after we switched to the new pcb" (rev B, ~2026-10-02),
  so NOT today's 1.15.0. Known history: "NFC on J4 flaky" was noted 2026-10-03; both Si512 modules died
  (10-03, replacement by 10-08); fw 1.7.5 duty-cycles the RF field (3bb) and was never proven on a new module. So
  suspect rev B's J4 wiring/pull-ups/power to the module and the 1.7.5 duty cycle (poll window too short for a
  tag to answer) before any firmware since. Measure first: serial log of poll/field timing and I2C errors, the
  same module on rev A2 vs rev B, and a build with the duty cycle off.

- **Browse: accept .lzh dropped onto a disk** (operator, 2026-10-17): dropping an `.lzh` archive onto a disk's Browse
  (file operations, HANDOFF "ADF file operations shipped") should unpack it into the folder it was dropped on, the
  way the library upload already understands .lzh (3bd); show what will be written before it is, and refuse what
  does not fit.

- **SHIPPED in fw 1.17.0 (3by).** **OLED: rotate the display** (operator, 2026-10-17): a rotation setting (at least 180°, so a board mounted upside
  down reads right) in the web app's display configuration, stored with the board's display settings and applied by
  the firmware (SSD1306/SH1106 segment remap + COM scan direction for 180°); the web preview must rotate with it.

- **SHIPPED in fw 1.18.0 (3bz, the side arrow).** **OLED: show the side with the track** (operator, 2026-10-17): as current FlashFloppy does, show the head
  position as `cylinder.side`, e.g. 78.0 -> 78.1 -> 79.0 -> 79.1 while the Amiga reads cylinders 78-79, both sides
  along the way. Fits every layout (128x32 and 128x64, both drives).

- **Hardware button: move to the next disk** (operator, 2026-10-17): a physical button on the board that does what
  Next disk does from the web and the Next-disk NFC card (3ap) -- advance the drive to the next disk of the mounted
  title, with the same swap rules (wait for the drive light, 1.6.1). Rev C candidate (a free GPIO plus the button);
  on rev B, check for a spare pin first.

- **Rev C: keyed I2C connectors** (2026-10-08): JST-SH / Qwiic for the OLED and NFC headers instead of 1x4 pin
  headers, so a module cannot be wired reversed or half-seated (two modules died on the bench; see 3bb).
  Operator, 2026-10-17: an **FFC connector for the display**, and a **clip (latching) connector for both I2C
  headers** (OLED and NFC). Possibly as shared footprints on the 2.54 mm grid, so one board takes either the new
  connector or a plain pin header.
- **REV C BOARD: own RP2350 design with an antenna port (operator, 2026-10-02: "this is the best solution").**
  Collected here so rev C is designed once, not retrofitted. Roles as for rev B: Shanshe does layout and placement
  files, the operator does BOM and LCSC sourcing.
  - **Why: big-box Amigas.** In an A2000, A3000 or A4000 the board sits on the internal floppy cable inside a metal case,
    which acts close to a Faraday cage at 2.4 GHz. Rev B cannot take an external antenna: the PIM726's radio is the
    Raspberry Pi RM2, which has only its built-in antenna (no u.FL, no RF pad). A u.FL hack on the RM2 was
    rejected (fiddly RF rework, unmatched). Rev B in the open (A500 bench, case off) reads -49..-53 dBm.
  - **Chip-down RP2350B instead of the PIM726 module:** RP2350B, 16 MB QSPI flash on CS0, PSRAM on CS1 (GP47),
    crystal, 3V3 regulator, USB-C, BOOTSEL and RUN buttons. Keep the PIM726's pin map so the firmware's
    `pimoroni_pico_plus2_w_rp2350` board definition, or a copy of it, needs no changes:
    - radio on GP23 (WL_REG_ON), GP24 (data/host-wake), GP25 (CS), GP29 (clock);
    - PSRAM CS on GP47;
    - floppy, I2C and buzzer as on rev B.
  - **Radio with an RF pin plus u.FL.** It must be a module on the same Infineon CYW43439 as the RM2, so the pico-sdk
    `cyw43` driver and the firmware stay as they are. Candidate to verify: Murata Type 1YN (LBEE5KL1YN). Check its
    pinout, the gSPI wiring the driver expects, the module's certification conditions and its antenna list.
    - A u.FL on the PCB, and ideally a 0-ohm selectable path to an on-board chip antenna, so an A500 or A1200 board
      outside the case needs no external antenna.
    - **2026-10-22 update: no RF routing on our PCB if we can help it.** Shanshe (layout) is unsure of the USB
      90-ohm pair and the antenna routing; the operator DM'd him Raspberry Pi's RP2350B Minimal KiCad design
      (RP-010329-CA; the guide RP-008280 gives 27-ohm series Rs, 0.8 mm tracks / 0.15 mm gap on a 1 mm 2-layer
      board, and an optional second-memory footprint U4) and proposed dropping the on-board chip antenna.
      Leading radio candidate: **Ezurio Sterling-LWB+ 453-00084** (CYW43439, 15.5 x 21 mm SMT module, MHF4
      connector and matching on the module, certified with Ezurio's antenna list). From its datasheet v2.2:
      VDD_3V3 + VDD_VIO (3.3 V ok), WL_REG_ON pin 12, HOST_WAKE pin 11, SDIO CMD/CLK/D0-D3 on pins 22-29,
      26 MHz crystal on module, NO 32 kHz crystal (32KHZ_OSC_IN pin 19). Open points before choosing it:
      (1) Ezurio documents SDIO only -- gSPI is the chip's own mode (SDIO_DATA_2 low at power-up, which the
      SDK does by driving GP24 low before WL_REG_ON); copy the Pico 2 W / RM2 wiring and resistor network
      exactly, and prove it on a breadboard with a Pico 2 (non-W) before layout; (2) whether the chip runs
      without an external 32 kHz sleep clock -- give pin 19 a DNP 0-ohm from an RP2350 GPOUT pin; (3) MHF4
      is NOT u.FL-mateable (smaller): big boxes need an MHF4-to-SMA pigtail (common for M.2 Wi-Fi cards);
      the datasheet's block diagram says "u.FL" while the listings say MHF4 -- check a sample; (4) stock:
      the dev kit 453-00084-K1 showed 20-week lead time at DigiKey; LCSC unknown (operator sources).
      Fallback: a bare-RF-pad module (Murata 1YN) with the u.FL a few mm away, 50-ohm grounded coplanar,
      via fence, pi-match footprint.
    - **2026-10-22: bring-up parts ORDERED (operator, Mouser DK)**: 6 x 453-00084R, MHF4-to-SMA cable, SMA
      dipole, a stick-on MHF4 PCB antenna, passives. Bench test on arrival: a plain Pico 2 on a breadboard with
      `wifi-floppy/hardware/rev-c-lwb-bringup/` (wiring, parts list, scan firmware). Pass = MAC + scan list;
      it also answers whether the chip runs without a 32 kHz clock. No rev C layout before it passes.
    - Big boxes: a u.FL-to-SMA pigtail to a bulkhead SMA in a rear expansion-slot blanking plate (all three
      machines have them, so no case modification), and a standard 2.4 GHz rubber-duck antenna on the back.
  - **More PSRAM (operator, 2026-10-02).** Today's budget (psram_image.h) is 2 slots x 160 x 14,336 B = 4.37 MiB,
    plus the 2 MiB firmware-update stage, which is about 6.4 MiB of 8 MB. 16 MB would allow about 5 disk slots,
    enough to preload a whole disk set so Next disk is instant and a set plays offline. To verify before choosing
    a part:
    - the RP2350's limit per QMI chip select (believed to be 16 MB);
    - that a 16 MB QSPI (not octal) PSRAM part exists and is stocked at LCSC.

    Firmware: PICO_PSRAM_SIZE_BYTES and SLOT_COUNT become per-board; the server already learns per-board
    capabilities (trackMaxBytes and playsHd set the pattern).
  - **Already decided for rev C, carried here:**
    - DF0 passthrough via a second floppy connector, J5 "DRIVE" (2026-09-28 decision above; firmware passthrough
      mode still owed).
    - The Amiga RESET line to a spare GPIO, so a reboot is detected with certainty (3al-a: the operator won't
      touch the cylinder-17 hang without it).
    - Everything rev B gained: the eight 1 kOhm floppy-line pull-ups, R12 22 Ohm and the double BZ1 footprint,
      and the I2C headers for OLED and NFC.
  - **DECISION 2026-10-20 (operator): the Challenger option is DROPPED ("its not worth it"). Rev C is the chip-down
    design above: an on-PCB RP2350B with its own flash and PSRAM (plus crystal, regulator, USB-C, BOOTSEL and RUN),
    keeping the PIM726 pin map, and a CYW43439 radio module with an RF pin and u.FL.** This supersedes the
    2026-10-04 dual-footprint decision below and the unified firmware's ESP-Hosted half (P3-P4): one board, one
    radio driver. `REV-C-DUAL-FOOTPRINT.md` and the unified-firmware spec are kept for history only. Also ruled
    out 2026-10-20: the ESP32-P4-WIFI6-M (no PIO -- the drive and PaulaNET timing would be rewritten and re-proven;
    its C6-MINI-1 has no antenna port) and the SparkFun Thing Plus RP2350 (Feather pins, RP2350A without GP47, the
    same RM2 radio with no antenna port, the same 8 MB PSRAM).
  - ~~**DECISION 2026-10-04 (operator): rev C carries a DUAL footprint, PIM726 OR the Challenger below**~~ (superseded 2026-10-20), so either
    module can be fitted: the PIM726 where the on-board antenna suffices, the Challenger's IPEX3 antenna for big
    boxes. Net-by-net mapping for Shanshe: `wifi-floppy/hardware/REV-C-DUAL-FOOTPRINT.md`.
    - Key constraint: SEL0/SEL1/MTR/DIR must be four consecutive GPIOs. That is GP2-5 on the PIM726 and GP26-29 on
      the Challenger.
    - The Challenger then has no spare header GPIO.
    - Firmware needs a per-board pin map, and `drive_id`'s literal `gpio 2` must follow SEL0.
    - The network side (ESP32-C6) is the real cost. ESP-Hosted over SPI may keep lwIP and mbedTLS. To evaluate.
    - **Unified firmware (operator, 2026-10-04): one firmware for both modules.** Design spec, awaiting review:
      `docs/superpowers/specs/2026-10-04-unified-firmware-design.md`.
      - One binary picks its board at boot from `SYSINFO_PACKAGE_SEL` (QFN80 = PIM726, QFN60 = Challenger).
      - A board table, and a `net_radio` interface with CYW43 and ESP-Hosted implementations.
      - Phases P1-P4. P1 and P2 run on the PIM726 alone.
      - Questions V1-V7 must be answered before P3.
      - Found while writing it: `partitions.json` ends at 8,224 KB, so the Challenger's 8 MB needs its own table;
        and PSRAM is started before `main()` from a compile-time chip-select pin.
  - **Evaluated 2026-10-02 (notes still valid): iLabs Challenger+ RP2350 WiFi6/BLE5 IPEX3**
    (https://ilabs.se/challenger-rp2350-wifi-ble/).
    - What it is: an RP2350A board, 8 MB PSRAM, 8 MB flash, and an ESP32-C6-MINI-1 running ESP-AT over SPI1 and a
      UART, with an IPEX3/MHF III antenna connector.
    - For: the antenna connector, and the C6's hardware crypto for TLS.
    - Against, from the datasheet:
      - The C6 link plus the LED take GP4, 5, 8, 9, 10, 11, 13, 14, 15 and 22. That is 10 of the RP2350A's 30 GPIOs,
        right in our GP0-13 floppy block. The PSRAM CS is presumably GP19 (not stated).
      - About 17 pins would remain for our 16, scattered, and only if all of them are broken out.
      - PIO rework: drive_id waits on GP2 literally.
      - A network-layer rewrite to AT commands: TLS, keep-alive and abandon, the AP portal, SNTP, the image and OTA
        downloads.
      - No PSRAM growth.
    - Decision rule: if the mbedTLS speed-ups (in flight 2026-10-02) leave the handshake slow, the C6 route earns a
      second look. Otherwise the CYW43439 path above wins.
  - **Measure before designing:**
    - Rev B inside a closed big box: RSSI with the lid open and closed, which sizes the antenna problem.
    - Rev B's large HD copy (`short 0`). If the 2,880 ns glitch seen 2026-10-02 (1 capture in 23, data intact)
      persists, rev C's WDATA input path needs another look.

- **Copy-protected originals boot from an ADF but are not whole: Gods measured 2026-10-01.** The library's `Gods v1.00
  (Renegade)` disk 1 is an UNMODIFIED original. A subagent emulated its Rob Northen Copylock (Musashi via
  `machine68k`; the encrypted code decodes itself one instruction at a time from a trace handler):
  - It reads track 1 (cyl 0 side 1) for sync `$8914`, then `$8911`, and times the bytes.
  - The ADF's track 1 is all zero, so the board serves plain MFM, the read times out, and the key comes back as 0, silently.
  - The game adds the key to four immediates. INFERRED: the world-1 boss's health becomes about 1.27e9 (unkillable)
    and extra lives are not added. The real key is inferred as `$B4863D88`; nothing external confirms it.
  - The operator saw it boot and play. The penalty would only show at the world-1 boss. **Closed 2026-10-05 without a
    bench check:** it was a research question, and the operator has images with the Copylock (RNC) removed.

  Survey of `adf-archive/`:
  - Giana Sisters SE and Project-X are cracks.
  - About 45 OS and tool disks show no protection.
  - Several trackloaders are unknown.

  Scanner and emulator: `tools/protection/` (README there). **What would make such originals whole:** HFE v3 (bit-rate opcodes) plus firmware that
  changes the bitcell timing within a track. HFE v1 cannot hold it, and IPF is ruled out. Not scoped yet.

- ~~**A board's name in the drives fold-out menu links to its device page**~~ **DONE 2026-10-08 -- see 3ba (bf9d3fc).** (operator, 2026-10-01). In the header's
  drive menus (`DriveList` in `src/components/shell/drive-chips.tsx`: the compact "Drives" menu and the "+k" overflow
  menu), clicking a WiFi floppy's name should go to the device page, and the name should carry a small link arrow
  so it reads as a link. There is no per-board page today: `/devices` lists every board, so link to `/devices` with
  an anchor on that board's card (none exists yet) so the right one is in view.
- ~~**Firmware CI fails on every push since 2026-10-05**~~ **FIXED in 864f871; green on every push since (checked 2026-10-13).** (operator, 2026-10-08). The cause, from `gh run view
  --log-failed` on run 37826061227: the GitHub runner builds the HOST TESTS with GCC on Linux, which warns more
  than macOS clang, and `-Werror` turns those warnings into errors. `test_device_client.c` fails on
  format-truncation at 1729/1734 and maybe-uninitialized `body` at 2375. `test_display_golden.c:48` fails on
  format-truncation. The device image is fine. Fix the test code (sizes, or initialise `body`), and run test/run.sh
  under GCC locally (e.g. a docker gcc image) before pushing, because macOS clang does not show these.
- **TLS heap relief + OTA failure logging SHIPPED 2026-10-09:** fw 1.8.1+g1f343d5 (seq 50), master 1f343d5.
  - **Change:** MBEDTLS_SSL_OUT_CONTENT_LEN 16384 -> 4096 (IN stays 16384, since the server sizes incoming
    records). tls_write caps each write at one record, because the SDK's altcp_mbedtls_write asserts (panics) on a
    partial mbedtls_ssl_write. A counting mbedTLS allocator; a failed firmware download now logs its stage,
    error, connection reuse, status, bytes and heap.
  - **Bench passed:** heap low-water 36,864 B on 1.8.1 (was 20,480 on 1.8.0), with `tls held 42556 peak 50116`.
    An HD-track write (Echo to HDBench) uploaded as version seq 7 with no reboot (uptime continuous).
  - **Still to observe:** an OTA after hours of uptime. If it stalls, the new `fw: dl ...` and `tls:` lines name
    the cause; then decide whether more heap work is needed.
- **FIXED in fw 1.9.3 (3be: the motor latch).** **OTA stall, new evidence on 1.8.1 (2026-10-09 ~12:00-12:18):** 1.9.0 was offered and the board acked it
  (instruction 55/55); the server shows "queued". The serial log is live (a display save logged at once at uptime
  5348 s), yet two captures (12:04-12:09 and 12:12-12:18) show NO fw lines at all: no downloading, no failure. The
  retry backoff (5 s doubling to 300 s) would have attempted around 12:05 and 12:15. So this stall is not the
  2-second download failure seen on 1.7.8/1.8.0.
  - **Hypothesis (unverified):** the idle gate (`!g_motor_on`). With the Amiga switched OFF, rev B's floppy-line
    pull-ups (to the Amiga's +5 V) lose power and the lines float low; a falling SEL0 at power-down may latch the
    motor ON with no later edge to clear it. Every stall today followed the operator switching the Amiga off;
    every install that worked came right after a fresh board boot (nothing latched).
  - **Next step:** a periodic log of fwu phase, retry_at and the idle inputs (motor, mounted, up_has_work,
    fw_report_owed), and read MTR's pad level while the Amiga is off.
- **Probably the same stall, fixed in fw 1.9.3 (3be).** **OTA download fails after long board uptime** (found 2026-10-09, twice). With 1.7.8 (board up hours) and 1.8.0
  TEST (board up ~6800 s), the sequence was `fw: offered ... ok` -> `fw: downloading` -> `fw: queued` about 2 s
  later, retried with backoff for minutes. After a board power-cycle the same offer installed at once. 1.7.6/1.7.7
  installed first time on a board up only minutes. Suspect heap fragmentation, or state left on the reused TLS
  connection that blocks the download (dc_fetch_firmware -> dc_exchange, retryable). **First step:** log WHY the
  download failed (the transport error / HTTP status / body_complete) in fwu_fetch, then reproduce after a long
  uptime.
- ~~**(Low) e2e firmware releases show to real boards during a run**~~ **FIXED 2026-10-13 (0b74591): `+e2e` releases are visible, offered and downloadable to test orgs only (`src/lib/test-org.ts`); /admin/firmware stays global. Parked minor: no unit test pins the download-route and instruction-join guards.** (seen 2026-10-09): specs seed `0.0.0+e2e*`
  releases with the highest sequences, so a real board reads "behind 0.0.0+e2eN" until the specs clean up. The
  operator saw it and judged it no problem. A possible guard: ignore `+e2e` versions for non-test orgs.
- **Override a title's main image -- SHIPPED 2026-10-09 (3bd).** (operator, 2026-10-09): let a user set or replace the cover image of a title,
  especially utilities and programs that TOSEC, OpenRetro and Demozoo know nothing about. Start from where covers
  come from today (the `oagd/` imageStore, keyed by OpenRetro sha-1, served by `/api/images/<sha1>`). An uploaded
  image needs its own key, org scoping (one org's override must not change another org's view of a shared
  title/blob), size and type limits, and probably an "uploaded overrides enriched" precedence rule plus a way to
  revert. Remember the blob GC: any new column naming a stored object must join `runBlobGc`'s references, or
  extend it for the image store.
- **LZH archives alongside LHA -- SHIPPED, merged 1fc980b (2026-10-09).**
  `.lzh` was already routed by `isArchiveName` (`/\.(lha|lzh|zip)$/`) into `readLha`; the container is identical, so
  the only code change is the drop error text. Decoder methods: -lh0-, -lz4- (stored), -lhd-, -lh5-, -lh6-, -lh7-;
  -lh2-/-lh3-/-lzs-/-lz5- are skipped with a named reason (-lh1- decodes since 3by) (pre-1990 LHarc; rare on Amiga sites). Fixtures
  `m5/m6/m7.lzh` were written by the real `lha` (-o5/-o6/-o7). The `.adf` upload page does not take archives at all
  (unchanged); archives are a drop-onto-a-disk feature.
- **Upload from a URL -- SHIPPED 2026-10-09 (3bd); LHA/LZH from a URL SHIPPED 2026-10-13 (9856cca)** with readLha guards: declared sizes checked before decoding, a block budget (ceil(out/256)+16), code lengths capped at 16, every member counted toward the 20-image cap. Two CPU bombs and a row flood were found in review and closed; 1,328 real archives decode unchanged. (requested 2026-10-09, via the operator): on the upload page, paste a URL and the web app
  fetches the ADF/HFE itself. Design notes: a server-side fetch is an SSRF surface, so allow http(s) only, refuse
  private, loopback and link-local addresses after DNS resolution (re-check on every redirect), cap redirects, size
  and time, and stream into the same presign/complete ingest path so hashing, dedupe, TOSEC matching and
  entitlements stay one code path. Also consider zip/7z/gz archives from such sites.
- **FIXED on branch feat/paulanet-phase1 (plan 2026-10-11 Task 1), proven on the bench 2026-10-11; ships with the next
  release.** **(Important, latent, on master) pio2 CTRL shared by flux_in and the radio driver without a lock** (found
  2026-10-10 by the PaulaNET pre-arm review, scratchpad prearm-review.md I1): flux_in's SM enable/disable on core0 and
  the cyw43 driver's PIO use on core1 both read-modify-write the same pio2 CTRL register unprotected. A stale write
  from core1 can switch flux_in off mid DF0 write (write-back refused while the Amiga believes it wrote) or the other
  way round hang the radio driver. Estimated ~1e-4 per enable/disable under network traffic (not measured). Fix:
  use the atomic set/clear aliases (hw_set_bits/hw_clear_bits on CTRL) or move flux_in to a PIO block the radio does
  not use; check every pio_sm_set_enabled on pio2.
- ~~**(Low) DF1 card status does not update live**~~ **FIXED 2026-10-13 (1211a0b): capability, SEL1 and df1Seen joined the live fingerprint; the rest came with 61c6692.** (seen 2026-10-10 on the PaulaNET bench): after setting DF1 the card
  stayed on "Waiting for the board" although the DB already showed applied == requested and reported == desired; a
  browser refresh showed "Set on the board". The live-state poll does not refresh the second-drive status line.
- **Setup portal: feedback after Submit -- DONE in fw 1.10.0 (3bf).** (operator, 2026-10-09, during the re-join bench): after Submit the
  form just stalls -- the board drops its AP to join the home network, so the phone's request never completes.
  Answer the POST at once with a "Joining <SSID>... this network will disappear; watch the board's screen; the
  device appears in the web app when paired" page (flush it before portal_stop()), then associate. On a failed
  association the AP comes back with last_error, as today -- say so on that page too.
- **CLOSED 2026-10-28: confirmed on a 128x64 panel by a user (operator).** **Initial setup screen on 128x64 panels** (operator, 2026-10-09): check that the "Setup needed" + SSID screen
  (and the other built-in screens: boot, connecting, error) is fully visible on the 1.3" SH1106 and 0.96" SSD1306
  128x64 panels. Built-in screens use the panel's default layout and sit at the top (3ax ruling); verify on glass
  that nothing is cut off and the SSID is readable.
- **Delete a WiFi floppy device -- SHIPPED, merged 1fc980b (2026-10-09).** Trash
  icon on the device card -> confirm dialog -> `DELETE /api/devices/[id]` (org-scoped, 404 for foreign/unknown).
  One `DELETE FROM devices`: `disk_write_sessions` (+ tracks) cascade; NFC write request, firmware instruction and
  display/second-drive state are columns of the row; `pairing_codes` hold no device id; `disk_versions.device_id` has
  no FK and is kept (history then labels the version just "Amiga"). The board needs nothing new: its next request
  401s, `DC_HALTED` ejects (un-uploaded dirty tracks are lost, and the dialog says so), erases the token, re-runs
  registration with the old already-used code, gets `invalid_or_used_code` and opens the setup portal. TO RE-PAIR a
  deleted board: press Pair a device, join its `wifi-floppy-...` network and enter the new code. Not verified on
  hardware. No migration.
- ~~**NFC icon on the board's display**~~ **DONE in fw 1.10.0 -- see 3bf (903d993); still owed: a look on glass.** (operator, 2026-10-08): an NFC-reader icon as a layout element that works
  like the other icons (wifi, lock, ...): show/hide, 1x/2x, free placement in the Display editor. It needs a new
  element id in `display_layout.c`/`.h` and the validator, a glyph in `display.c`, `pnpm display:wasm`, the editor's
  element list, and golden framebuffers. An old board must reject or ignore an unknown element safely, and the
  editor must hide the element for firmware that lacks it, like other version-gated features. Decide what it shows
  in each state: reader present, absent, write armed.
- ~~**Screenshots of the web app's pages for the GitHub page**~~ **DONE 2026-10-13: README Screenshots section; re-run with `PORT=3100 pnpm screenshots` (e2e/screenshots.shots.ts, its own config, cleans up its own demo org only).** (operator, 2026-10-08): library, game page, disk
  page/file browser with history, Devices (bezel card and display editor), Help. Capture them with Playwright
  from a seeded demo org, never from a real tenant's data.
- **GitHub releases = the web app's signed releases (2026-10-09, 756c004).** `pnpm firmware:publish` also creates
  or updates the GitHub release `fw-<semver>` with the SAME registry-signed .bin, plus its .uf2, the partition table
  and a signed manifest.json. TEST builds are never published there; `--no-github` skips the step; `--github-only`
  (re)attaches a published version, checked byte-for-byte against the registry. The firmware workflow builds and
  tests only (its artifacts are for diagnosis). fw-1.8.1 was re-attached from the registry (sha256 87b4c4da...).
- **The bench board's chip is RP2350 rev A4** (`picotool info -a`, 2026-10-09; `-d` does not show the revision). The
  RP2350-E10 workaround block in today's .uf2 (aimed at the token sector) only affects A2, so it is harmless here.
- **CORRECTION, the same day: the join failure is intermittent and NOT only the phone.** On the install image, a
  join that had just worked failed again ("password rejected") after a Forget. A board USB power-cycle made the
  next join work at once. **Hypothesis:** the portal AP accepts the first association after boot but rejects later
  ones (a stale CYW43 AP/PMK state after a client leaves?). Every successful join today came right after a fresh
  boot. **To test:** boot, join (works), disconnect or forget, wait 10 s, rejoin (rejected?). If confirmed, look at
  portal_run/net_radio_ap_start (CYW43_AUTH_WPA2_AES_PSK) and whether the AP needs a restart after a client
  leaves. **Matters for first install:** a user who mistypes their Wi-Fi details must rejoin the setup network.
- **Setup-network join failure on 2026-10-09 was the PHONE, not firmware.** After the bench wipe, the phone (which
  had joined `wifi-floppy-XXXX` before; the SSID derives from the MAC, so it is unchanged by a wipe) silently used
  its saved entry, and after "Forget" it rejected `wififloppy` once. A bisect (1.7.5, 1.7.8, 1.8.0, 1.8.1, registry
  1.9.0 and the install image again) joined fine every time. **For the quickstart:** if the phone has joined this
  board before, Forget the network first.
- **SHIPPED 2026-10-09: the first install is one drag-and-drop UF2** (fw 1.9.1+g9bd2919, seq 53, GitHub release
  fw-1.9.1 carries `wifi-floppy-install-1.9.1.uf2`).
  - **Design** (`docs/superpowers/research/2026-10-09-uf2-drag-drop-first-install.md`): one absolute-family UF2 =
    the partition table at 0, a blank page over the PT's second slot, a NON-TBYB build of the same commit
    (`wifi_floppy_install`) at slot A, and a blank page at slot B; nothing in the top settings sectors (5 then, 6 since 1.13.0's override), and no E10
    block. Built by `tools/make_install_uf2.py`.
  - **Release guards:** the install .bin must equal the OTA .bin except the TBYB flag and the hash, located by
    walking the picobin block loop. The install image can never reach the registry.
  - **Bench passed on the A4 board:** a wipe, then one drop, booted slot A with no trial and raised the portal;
    pairing worked; OTA A→B and B→A worked; a re-install over the paired board kept pairing with the settings
    sectors byte-identical; the full backup was restored and verified by sha256.
  - **Open:** an install over foreign firmware (MicroPython) is untested; `firmware-install-partitioned.sh` still uses
    picotool; restore with `picotool load --ignore-partitions -v <file> -t bin -o 0x10000000` (order matters in
    picotool 2.3.0); `picotool reboot -f -u` sometimes hangs when the board is already in BOOTSEL.
- **REQUIREMENT (operator, 2026-10-09): a first install is ONE drag-and-drop.** Hold BOOTSEL, plug in, drop ONE
  .uf2 onto the drive that appears, and everything else just works. **Requiring picotool is a blocker for casual
  users.** Today's install (picotool: partition table, reboot to BOOTSEL, `load -p 0 -x`) does not meet it. Research
  is in progress: `docs/superpowers/research/2026-10-09-uf2-drag-drop-first-install.md` (a single combined UF2, or
  a partition table embedded in the image that the firmware writes on first boot). Bench-testing it needs a board
  with its flash wiped, after a picotool backup.
- ~~**Quickstart on the GitHub page for a first install**~~ **DONE 2026-10-13: README Quickstart, one UF2; wifi-floppy/README.md steps 4-5 marked verified (7bc19e9). Button named **BOOT** (operator, 2026-10-13: the PIM726 is labelled BOOT, not BOOTSEL) in both READMEs, the release-notes template (src/lib/firmware-github-release.ts) and the published notes of fw-1.9.1 to fw-1.10.2 (edited on GitHub, assets untouched). BOOTSEL stays in technical notes as the RP2350's mode name.** (operator, 2026-10-08). The repo README / GitHub page
  should carry step-by-step instructions for putting the firmware on a new board: hold BOOTSEL while plugging in,
  copy the release `.uf2` onto the RPI-RP2 / RP2350 drive that appears, then pair from the web app. After that,
  updates go over the air. Check the steps against `scripts/firmware-install-partitioned.sh` first: the board uses a
  partition table (`pnpm firmware:install-partitioned`, HANDOFF 2b/OTA notes), so a plain UF2 drag may not be the
  whole first-install story. Verify the steps on a real board before publishing them.
- ~~**Mount/Eject button on the Browse disk pages**~~ **DONE 2026-10-08** (operator, 2026-09-29). The disk pages under Browse should carry
  the same Mount / Eject a title card and the drive chips already offer, so a disk can be mounted from where it is
  being looked at.
- ~~**Make uploads faster by reusing the TLS connection**~~ **DONE 2026-09-21 — see 4k.** Keep-alive
  shipped; session tickets were tried, measured wrong, and cannot work in this mbedTLS build.
  The original entry, for the reasoning it records: Every request
  the board makes is its own connection: `dc_exchange()` connects, writes, reads and closes.
  Measured on hardware (§4i): ~1.1 s of TLS handshake per request, so ~1.6 s per uploaded track
  and ~2.7 s for a close. A whole-disk write would be 160 handshakes. Worth trying, cheapest
  first: mbedTLS **session resumption** (keep the session ticket between connections, which
  skips the expensive half of the handshake), then **keep-alive** — the requests already say
  `Connection: keep-alive`, but nothing reuses the socket, and the server is Vercel, so a pooled
  connection may be closed under the board at any time; whatever is built has to treat a
  half-closed socket as an ordinary retry, not an error. The write path's correctness does not
  depend on this: seq numbering and the close already converge through retries (§4g).

- ~~**The upload page should lose its Mount column**~~ **DONE 2026-09-20.** On the ingest
  screen it serves no purpose: people organise what they have just uploaded, and only mount
  afterwards, from the library or the game page. Removing the column also removes the mount
  controls from a screen where the disks are still being sorted out.

- ~~**The library's category cards should be square, with a mosaic of cover art**~~ **DONE
  2026-09-21 — see 3ah.** The original request: "The main library page, when everything is
  organized, looks bare with the categories as cards -- it would be nice if they were square and displayed a mosaic of main
  title images of the floppies below it." Nothing is built. The covers are already on the cards'
  own children (the grid shows real cover art, see 3h), so this is a layout and query question,
  not a new data source: the card needs the first few covers under that category, and a square
  aspect the grid can hold at every breakpoint. Note what "below it" means -- a category can
  contain collections as well as games, so decide whether the mosaic reaches through them.

- ~~**Drop .lha and .zip onto a disk and pick files out of them.**~~ **DONE 2026-09-11 — see 3ae.** Requested:
  "most are distributed like this (from aminet typically), so many times you want to pick a
  few files out of archives". Cap the archive at ~25 MB.

  **Where it goes: nowhere new.** The operator flagged that the create/edit ADF UX is not
  settled and asked for an assessment -- and the assessment is that this needs no new surface.
  `readDroppedItems()` (drop-reader.ts) already turns a dropped FOLDER into a flat list of
  `{path, File}` by walking it client-side, and `stageDrop()` turns that into staged rows with
  collision verdicts. **An archive is the same thing: a container of paths and bytes.** Expand
  it into `DroppedItem[]` at the same point and the entire existing pipeline applies unchanged
  -- the staging area, the destination selector, per-row rename/skip/replace, the Latin-1 and
  AmigaDOS-character masking from 3v's F3 finding, and the block-based free-space estimate.
  That also keeps it in the surface the operator already said was the part worth keeping
  ("the staging area is a good idea I think", 3v).

  **The one genuine UI addition is per-row INCLUDE.** A folder drop stages everything, which
  is right for a folder; an archive is explicitly "pick a few files out of", which the staging
  area cannot express today -- skip/replace resolve a collision, they do not decline an entry.
  Expect select-all / select-none and probably a filter, because a 25 MB archive can be
  hundreds of rows where a folder drop is usually a handful.

  **.zip is easy; .lha is the whole job.** Zip is a solved problem in the browser (fflate).
  LHA/LZH is niche, and Aminet is overwhelmingly .lha -- so this item lives or dies on an LZH
  decoder. Aminet archives are almost all `-lh5-`, with some `-lh0-` (stored); implementing
  those two probably covers the archive, and it is worth MEASURING that across a sample of
  real Aminet files before committing to a library or writing one. Do it client-side like
  drop-reader already does: it keeps 25 MB off the server entirely and sidesteps the function
  body limit.

  **Two different limits, do not conflate them.** The ~25 MB cap protects the BROWSER (decode
  time and memory). It says nothing about whether the files fit: an ADF is 880 KB, so even a
  large archive can only ever contribute a fraction of itself, and what decides that is the
  existing block-based estimate -- built in 3v precisely because bytes lie about whether a
  folder fits, since a hundred 1 KB files cost 300 blocks to hold 100 KB.

  Out of scope unless asked: .lha file comments and Amiga protection bits, and nested archives.

- ~~**DEMOZOO: assessed 2026-09-13, NOT a quick add -- and the design decision is already
  made for you if you want it to be.**~~ **DONE 2026-09-14 — see 3af.** Complements TOSEC for
  everything that is not a game (demos, intros, diskmags, musicdisks, tools): a weekly bulk
  import, a nightly matching phase, automatic links, a suggestion review queue, screenshots.
  The two 2026-09-13/14 spikes that justified building it (daily bulk dump needs no Postgres
  restore; title matching is dangerous on games but works at ~89% precision on demos) are
  superseded by 3af's acceptance numbers against the real matcher and the live library —
  see there for the full account, the timing gate, and what stayed out of scope.

- **Enrich demos and applications from a source that actually has them.** **RULING 2026-10-08 (operator):** CLOSED for now. There are no good sources beyond TOSEC and Demozoo, and apparently none for applications. Measured 2026-09-11
  (see 3ad): of the TOSEC-identified blobs OpenRetro cannot enrich, essentially all are
  demoscene productions -- 9 Fingers, State of the Art, Global Trash, Wayfarer, Ray of Hope 2
  -- or applications, World Construction Set. OpenRetro is a games database and no amount of
  matcher cleverness changes that. **Demozoo has a public API and covers exactly this
  material**; Pouet is the other candidate. This, not more OpenRetro work, is what would put
  titles and screenshots on the majority of THIS archive. Whoever picks it up should measure
  coverage first the way 3ad did, before building anything.

- ~~**Devices cannot be named, and the mount picker makes that hurt.**~~ **DONE 2026-09-11 — see 3ac.** Found while
  building the per-device mount UI (3ab), by an e2e assertion that expected the name it had
  just passed to `pairDevice` and got `Device 12:E0:DD:C6:5D:65` instead.

  `/api/devices/pair` ACCEPTS a `name` (zod-validated, 1-100 chars) and then throws it away:
  `pairing_codes` has no column to hold it, so `register/route.ts` falls back to labelling
  the device by its MAC. Its own comment says so. Nothing caught it because no test had ever
  asserted a device's displayed name -- `game-detail.spec.ts` passes 'Device A'/'Device B'
  and only ever checks testids, which are keyed on ids.

  It did not matter while the only device list was `/devices`, where a MAC is a reasonable
  identifier. It matters now: 3ab's whole point is choosing a drive from the library, and a
  column of same-shaped MACs is the worst possible thing to choose between. With one device
  it is invisible; the operator's fleet is about to be larger than one.

  **THE "NEEDS A MIGRATION" CLAIM WAS WRONG, and it is the reason this sat in the backlog
  overnight.** It is true only of naming at PAIRING time, which is where I was looking --
  `pairing_codes` has no column. An alias edited AFTER the fact needs no schema change at
  all: `devices.name` is already a NOT NULL text column, already what every surface renders,
  and `devices.macAddress` is separate so the identity survives a rename. The operator saw
  that immediately ("just having an alias field under each device... would solve this easy"),
  and was right. The lesson is narrow and worth keeping: **I priced the fix from the design I
  had happened to examine, not from the one that was cheapest**, and a wrong cost estimate
  parked a small job for a night.

- **SHIPPED (OLED layouts fw 1.7.3, 3ax; SH1106 fw 1.7.4, 3az).** **Drive an I2C OLED from the PIM726 board.** The operator has one to hand (2026-09-11).
  Same underlying need as the activity-LED item below -- see what the drive is doing without
  a terminal -- so design the two together rather than separately: an LED is instant and
  costs nothing at the moment of a track read, while an OLED can carry state the LED cannot
  (SSID and IP, mounted title, fetch progress, "retrying"). They complement each other; the
  LED is not made redundant by the display.

  **Time it against rev B while that is still unfabricated**, same as the LED item: two free
  GPIOs plus a 4-pin header (3V3/GND/SDA/SCL) is a layout change now and a respin later.
  RP2350 has two I2C blocks, and most of these panels are SSD1306 or SH1106.

  **The one real hazard, and it is the lesson of 3x and 3z combined: do NOT drive it from
  core0's service loop.** That loop sleeps 1 ms and services track changes in real time; a
  full-frame I2C write to an SSD1306 at 400 kHz is ~1 KB of payload and takes on the order of
  20 ms. Rendering there would stall the floppy exactly as a flood of USB writes would.
  Core1 already blocks for tens of seconds in a long-poll, so it cannot own a responsive
  display either -- this probably wants its own bounded, incremental update driven from
  core0's loop a few bytes at a time, or a deliberate decision that the display only refreshes
  when the floppy is idle.

  **A design point that is easy to miss:** `wf_log_drain()` CONSUMES records and hands them
  to a single sink. A display that drains the ring competes with the USB console -- attach a
  terminal and the screen goes blank, or vice versa. Either give the display its own tap
  (peek rather than consume) or feed it from the state it wants to show directly, not from
  the log.

- **DONE, AND VERIFIED ON HARDWARE (2026-09-11): the OLED shows status, the disk's
  name, and the track.** Operator-confirmed against a real mount and a real eject:
  DOWNLOAD with a live percentage, VERIFY, LOADED naming the disk, and back to READY
  on eject. `src/display.c` (pure, host-tested), `src/ssd1306.c` (transport),
  `dc_set_observer` (the seam), and core0's loop.

  **The layout, on 128x32:**

      ((o)) LOADED         [lock] [lemming]
      Sensible Soccer
      Disk 1/2 Boot        12/79

  A wifi glyph with signal strength; a status word; the disk name wrapped over two
  lines at a word break; the track counter as "0/79"; the WRITE STATE; and a walking
  lemming in the top-right.

  **The write state is a padlock or a pencil, never an absent icon.** Operator-verified
  2026-09-13. It is read-only on every disk today (WPROT is asserted while
  `WRITE_BACK_IMPLEMENTED` is 0), so the padlock is what you see, and the pencil
  appearing is precisely the signal that the write switch has been thrown. It is driven
  by the same expression that drives the WPROT pin, never a second opinion about it: a
  pencil that disagreed with the pin would be worse than none, because it would be
  believed.

  **The first version drew the pencil only when writable and nothing otherwise, and that
  was wrong** -- the panel showed a blank, which cannot be told apart from a firmware
  with no such indicator. `draw_wifi()` one function away already handles this correctly
  (no radio is a STRUCK glyph, not a blank), and the rule was simply not carried across.
  A state worth showing is worth showing in both of its values; the test now asserts both
  light pixels and that the two differ, which the broken version would have passed. The counter is drawn BEFORE the detail label beside it and the label is
  clipped against it, never the reverse -- a half-drawn "12/79" is a lie about which
  track is being read, where a clipped label is only shorter.

  **The lemming is not only decoration.** Every other field is static between events,
  so a hung board and an idle one look identical on this panel; a lemming that has
  stopped walking is a service loop that has stopped turning. It is the only liveness
  signal there is. Two frames, because what reads as walking at 8 px is the body BOB
  against the leg phase, not extra leg positions -- the four-frame first attempt had
  two identical frames and read as a bounce. A frame change dirties only the sprite's
  own 8 columns of one page (tested), so a step is a single pump call even at the
  mounted budget; without that property every step would redraw the title and the
  counter on the core servicing the floppy bus.

  **Where it runs is the whole design, and the obvious answer is wrong.** Core1 owns
  the network and therefore knows DOWNLOAD, LOADED and the disk's name -- but it blocks
  for tens of seconds inside dc_step's long poll, so a counter fed from there would
  freeze mid-seek for exactly that long. The counter is core0 state, so core0 drives
  the panel; and core0 cannot afford a frame (512 bytes is ~11 ms at 400 kHz against a
  1 ms loop -- the same stall the USB flood caused in 3x). Hence: framebuffer in RAM,
  only CHANGED bytes sent, bounded slice per iteration (12 bytes ~450 us while mounted,
  96 when idle, because the real-time duty exists only while the Amiga can be reading).
  A track step moves under 40 bytes. Core1 publishes through a seqlock and never
  touches I2C. **Nothing here drains wf_log** -- the hazard this entry used to warn
  about; it reads state directly, so attaching a terminal cannot blank the screen.

  **The disk name needed no server change and no protocol change.** The poll body has
  carried `game`, `label`, `diskNo` and `diskCount` since src/lib/mount.ts was written;
  the device parsed the digest and discarded the rest. Worth remembering as a pattern:
  the missing feature was a field already on the wire.

  **STILL UNVERIFIED: the track counter.** Nothing generates STEP pulses until the
  Amiga is on the cable. The rendering and the wiring are host-tested; that the
  counter follows a real seek is not, and must not be recorded as working until it is.

  **Where to pick this up.** `src/display.c` is pure and host-tested -- layout, font,
  truncation, the counter's format, the pump's budget and its retry-on-failure -- so
  anything about WHAT is shown is changed there and judged by `./test/run.sh`, not by
  looking at the panel. `test/test_display.c --dump` prints the frames as ASCII art
  for the one thing no assertion can judge, which is whether a glyph is legible; run
  it whenever the font or a sprite changes. `src/ssd1306.c` is only how bytes reach
  the glass. If a new field is wanted, the question to answer first is which core
  knows it: core1 publishes through `ui_publish` (seqlock, main.c), core0 owns
  anything the floppy side knows and is the only core that may touch I2C.

- **THE PANEL IS DRAWING, AND IT IS 128x32 (2026-09-11).** Verified on hardware at 0x3c on
  i2c1: a frame on all four edges plus corner-to-corner diagonals, closed and unbroken.
  That covers the whole path -- bus, address, charge pump, geometry, row mapping -- which a
  probe's ACK does not: an ACK survives a panel whose data line works one way, a controller
  that decodes its address and nothing else, and a display with no charge pump.
  `src/ssd1306.c` holds the self-test; it is NOT the driver, and the hazards below still
  govern what a driver may do.

  **The panel is 128x32, not the 128x64 that every SSD1306 example initialises**, and getting
  that wrong does not fail. The controller scans 64 COM lines onto glass that has 32, so half
  the pages land nowhere and `0xDA 0x12` interleaves the rest; the panel shows SOME of what
  you drew. It reads as a damaged display. It cost a swapped panel, a reversed-polarity short
  that had the board suspected dead, and an ENTIRE-DISPLAY-ON probe -- and none of those could
  have produced the answer, because the fault was geometry and geometry is printed on the part.
  `HEIGHT` is now the one constant that `0xA8`, `0xDA`, the page window and the test pattern
  all derive from. **Ask for a partially-drawing panel's dimensions before probing it.**

  **The second lesson is about the test, not the panel.** Four patterns in a row asked the
  operator to COUNT features, and every answer was ambiguous -- "bottom bar missing",
  "shifted down one row", "8 blocks", "only one line", "3 lines" where 5 were drawn. The last
  one was a correct panel: lines one row apart are ~0.4 mm on a 0.91" display and the eye
  merges them, so pass and fail looked alike. A hardware self-test whose result a human must
  resolve at sub-millimetre scale is not a test. Frame-and-X replaced it because it is
  answerable at a glance, and the diagonals are what a frame cannot do: wrong COM mapping
  reorders rows, breaking a straight stroke into a staircase while the frame still looks fine.

- **PINS ARE CHOSEN AND THE FIRMWARE SIDE IS BUILT (2026-09-11).** `GP22` (header pin 29) for
  the activity LED, `GP18`/`GP19` (pins 24/25) for I2C1 SDA/SCL. All three are bare, unrouted
  through-holes in U1's footprint on rev A2, so this needs NO board change -- Dupont leads onto
  the header pins that pass through the top. GND is pin 23 (adjacent to SDA) and 3V3 is pin 36.
  `src/floppy_io.h` carries the full reasoning; `src/activity_led.c` and `src/i2c_probe.c` carry
  the code. What remains below is the hardware itself.

  **BOTH HALVES ARE NOW VERIFIED ON HARDWARE.** The I2C panel draws (2026-09-11) and the
  activity LED on GP22 lights (operator, 2026-09-12). That closes every bring-up item on this
  board except the floppy side itself.

  **One electrical caveat, and rev B is the moment to act on it.** The bench LED is wired with
  NO series resistor, which this pinout assumes. It lights; that is not the same as being in
  spec. Nothing then limits the current except the pad's own output impedance against the LED's
  forward voltage -- the 4 mA default is a guaranteed drive at a specified VOH, not a current
  limit. `led_init()` now asks for GPIO_DRIVE_STRENGTH_2MA, which roughly halves it: a
  mitigation, not a fix. What has kept it benign is duty cycle rather than margin (a blip is
  40 ms and events are sparse), and that stops being true during a seek, where a STEP every
  ~3 ms makes overlapping blips a continuously lit LED -- so the worst electrical case is also
  the common one. **Rev B is unfabricated: the resistor footprint is free now and a respin
  later.**

  **The trap worth knowing before moving these:** GP14-GP17 (pins 19-22) are the only other
  free GPIOs and ALL FOUR are unusable. The existing comment warns only about pins 19/20, but
  the antenna keepout spans both header rows and the east row mirrors the west, so pins 21/22
  (GP16/GP17) land at the same y. The keepout allows pads and forbids tracks and vias, so
  nothing can be routed to them -- and being the antenna end, they are equally wrong for
  flying leads.

  **Two hazards, both able to damage something:** the PIM726's Qw/ST connector is hardwired to
  GP4/GP5, which on this board are MTR and DIR -- plugging a Qwiic device in contends with the
  floppy bus, so the panel goes on the header, never the connector. And the OLED must be
  powered from 3V3 (pin 36), never VSYS/VBUS: SSD1306 modules pull SDA/SCL up to their own VCC
  and **RP2350 GPIOs are not 5V tolerant**.

- **LEDs on the wifi-floppy board, at minimum a track-activity LED.** Requested by the
  operator 2026-09-11. The point is to see the drive doing something without a console
  attached -- which is the ordinary case, since `wf_log` only reaches a terminal over USB
  CDC and holds its records until one attaches (3x).

  **Time this against rev B, which is CURRENT AND UNFABRICATED** -- adding LEDs now costs a
  layout change and nothing else, whereas after a fab run it costs a spin. Note 3s's standing
  caveat that the operator was holding the antenna keepout extension "until a board is known
  to work"; as of 3y and 3z a board IS known to work, so that hold can be revisited in the
  same pass.

  The firmware side is nearly free: `wf_trace()` already fires `WF_EV_TRACK_SERVED` on every
  track change and is interrupt-safe by construction (integer event codes, no formatting, in
  SRAM), so an activity blink is a GPIO toggle at an existing call site. What needs deciding
  is the hardware: which free GPIOs, and how many LEDs -- activity alone, or activity plus
  link/mounted, which would make the whole state machine in 3y visible without a terminal.
  A mounted/idle indicator would also cover the case 3z made obvious, where a fetch is
  silently retrying every ~35 s and nothing outward says so.

- ~~**The disk "mount" button should target a device explicitly.**~~ **DONE -- the library mount picker lists the org's devices by name (3ac); the disk page's Mount bar names the holder (3ba).** Requested by the operator
  2026-09-11, right after the first successful hardware mount. Today mounting is
  device-implicit; it should present the org's **list of devices** and show **mounted status
  per device**, so you pick which drive receives the disk and can see at a glance what each
  one is currently holding.

  Worth knowing before designing it: the data is already there and already correctly scoped.
  `devices` carries `orgId`, `mountedSha256`, `mountedDiskId`, `mountedVersion` and
  `lastSeenAt` (`src/db/schema/devices.ts`), `listDevices(orgId)` is what `/devices` already
  renders, and every device endpoint is org-scoped -- so this is a UI and mount-target
  change, not a tenancy change. `src/lib/mount.ts`'s `setDesired` is the write path.

  Two things the hardware now says about the UX: a mount takes **~4-6 s end to end** (TLS
  handshake plus a ~2 MB transfer), so the button wants a pending state rather than
  optimistic success; and a device only converges on its next poll, which is a long-poll of
  up to `DC_POLL_TIMEOUT_MS`. "Mounted" should mean the device reported it (`mountedSha256`
  came back), not that we asked -- 3y's status heartbeat is what makes that observable.

- ~~**Every wifi-floppy as a small floppy chip beside the top menu, each with a caret menu.**~~
  **DONE 2026-09-25 as "drive chips"** (status table). No floppy pictogram (operator dropped the
  drawings in the device-card round). The original entry follows.
  Requested by the operator 2026-09-22. One small floppy symbol per paired device, next to the
  `TopNav` pill, and a caret on each opening a menu with three actions: **go to the mounted
  floppy**, **eject**, and **writable / protected**. It is quick access only: **`/devices`
  stays where devices are managed** (pairing, alias, firmware, unpairing), and the operator was
  explicit that this does not change.

  **Nothing new on the server.** All three actions already exist as endpoints the app uses:
  `POST /api/devices/[id]/eject` (`EjectButton`), `PATCH /api/disks/[id]` with
  `{ writeProtected }` (`WriteProtectToggle`), and the disk page for "go to". The flip reaches a
  board that holds the disk since 4j. The work is a layout query, a client component, and
  keeping the chips fresh.

  **Things to settle before building it:**
  - **Write protection belongs to the DISK, not the device.** The toggle in a device's menu
    flips `disks.write_protected` on the disk that device has mounted, so it also changes on the
    disk's own page, and on any other board holding the same disk. Word the menu item so it
    reads as the disk's state, and turn it off when nothing is mounted. "Go to" and "eject"
    are turned off when the drive is empty too.
  - **Show both values of every state on the chip itself**
    ([[show-both-values-of-a-state]] in memory): online or offline, empty or loaded, protected
    or writable. An icon that just isn't there is not a reading. Show the device alias in a
    tooltip and at the top of the menu, because several identical floppies say nothing on their
    own.
  - **"Mounted" means the board reported it** (`mountedSha256` came back), not that we asked,
    the same rule as the mount-target entry above. Eject converges on the board's next poll
    (up to ~25 s) and a mount takes ~4-6 s, so the chip needs a pending state rather than
    showing success optimistically.
  - **Freshness.** The `(app)` layout renders on the server and `TopNav` is a client component
    that is handed its props. Today nothing refreshes a layout on its own, so a chip would be
    stale until the next navigation. Decide how it updates, whether by polling a small
    org-scoped read or by refreshing after the chip's own actions, and keep in mind that it
    runs on every page.
  - **Phones.** Below `sm` the nav is a fixed bottom bar, and the pill already scrolls with four
    items at 390 px. The chips need somewhere else to go on a phone, or a single "drives"
    chip, rather than a fifth-plus item in that bar. Also decide what happens with many boards:
    show N chips, then a "+k" overflow.
  - **Eject is outward-facing.** It pulls a disk out from under a running Amiga. The per-device
    `EjectButton` on `/devices` has no confirmation, so match that, but the caret menu puts it
    one mis-click from the other two actions. Worth a second look when it's built.
  - The chip must stay out of the admin plane's layout. Devices are org-scoped, and `(admin)`
    has its own nav.

- ~~**BUG: the Devices header's "N online" never shows the real count.**~~ **NOT A BUG, CLOSED 2026-09-23.** The count was correct: the report came in at 20:25 on 2026-09-22, while the board was being restored from its flash backup and really was offline. Measured: the page's own `listDevices` + `isOnline` against the live DB said online; two new e2e tests in `devices-page.spec.ts` prove the header follows a device coming online (offline to online) AND going quiet with no data change (online to stale after 60 s) while the page is open; and the operator confirmed production shows the right count. The original entry follows for the record. Reported by the operator
  2026-09-22: it reads "0 online" while a board is up. **It is meant to be live, and the data
  is right**, so the bug is in between. What was checked the same day:
  - The board heartbeats every ~25 s. Sampled `last_seen_at` ages were 1-22 s, on production
    firmware `1.0.0+gf53ad10`. So `isOnline()` (`src/lib/device-state.ts`, 60 s window) would
    say 1.
  - `DevicesPage` computes the count on the server from that predicate at render time
    (`src/app/(app)/devices/page.tsx`), and `next.config.ts` enables no caching.
  - The live fingerprint (`src/lib/live-state.ts`) already includes the online/offline
    boundary, and `live-state.test.ts` tests that it flips. So the test covers the design, not
    whatever is actually going wrong.

  **Start by reproducing it on production with the board online, and measure before
  fixing.** Things to rule out:
  - whether `/api/live-state` is actually polled on `/devices`
  - whether the fingerprint the page is born with is computed the same way the route computes
    it
  - whether the page reads `lastSeenAt` through the same `listDevices` the fingerprint sees
  - whether the render's `now` and the database clock disagree

  The cards' own "online" wording and the header must stay one predicate. Fix the path, not
  the count.

- ~~**Devices page: square, floppy-disk-looking cards instead of full-width rows.**~~ **DONE 2026-09-24** (master 5343934). The operator dropped the floppy DRAWINGS after seeing mockups ("not fond of the icons"): plain minimal square cards, 3 per row on desktop and 2 per row on a phone. Layout A puts the disk in the middle: name + Online/Offline badge on top, the mounted disk as big text, then Protected/Writable ("—" when empty or mid-mount), firmware, select, Eject. `listDevices` gained `mountedWriteProtected` (org-scoped join), and the live fingerprint now carries it plus "last seen" for every offline card. A browser-measured review caught the name vanishing and page overflow at 390 px before merge. Full e2e 332/332. **The menu floppy chips (entry above) were deliberately left out of this round.** Original entry follows. Requested by
  the operator 2026-09-22. Today each board is a full-width card with Eject at the far right,
  which spends the width on nothing. Lay them out as a grid of squares that look like floppy
  disks, the same visual idea as the library's square category cards (3ah) and the floppy
  chips beside the top menu (entry above), so a board reads as a drive everywhere in the app.

  **What a square has to carry, all of which the current card already shows:** alias, online
  or offline, the mounted disk (or empty), write protection, the firmware line with its five
  states, the update state and its Cancel, the checkbox from §3aj's multi-select, and Eject.
  Of these, the firmware and update wording is the longest text and will set the minimum
  square size. Measure it at 390 px before choosing the grid. Show both values of every
  state: an empty drive and a read-only disk must be visible states,
  not missing icons. Eject stays, just not stretched across the page. `/devices` remains where
  pairing, alias and firmware are managed.

- ~~**Make the app usable on a phone.**~~ **DONE 2026-09-02**, merged and live — see 3j.
  Requested by the operator 2026-09-01. The two notes below are kept because they were the
  hard parts and both are now settled:

  **The dnd-kit touch hazard was real, and worse than the note predicted.** It was not enough
  to add a `TouchSensor`: `PointerSensor` keys on `pointerdown` with no `pointerType` check,
  so the two double-activate. `PointerSensor` is **replaced** by `MouseSensor`, and the delay
  lives on the touch path only — the existing drag specs move without holding, so a delay on
  the mouse path breaks all of them.

  **The suite now has two projects.** `desktop` sets no viewport, so it keeps inheriting the
  1280×720 default every existing spec was written against; `mobile` is 390×844 with
  `hasTouch` and matches only `e2e/mobile.spec.ts`. Five tests, not a duplicated suite.

- ~~**A unified breadcrumb, replacing the per-page eyebrow and the hand-written back links.**~~
  **DONE 2026-09-03**, see 3l. The entry's central question — whether the trail carries the
  collection you came from — was answered by the operator: the root is hardcoded "Library", so
  it does not.

- ~~**The breadcrumb should lead back to the collection you came from.**~~ **DONE 2026-09-04**,
  see 3r. The entry listed three mechanisms; `document.referrer` was measured and found empty
  after a client-side navigation, so `?from=` was the only one that could name the destination.

- **Write-back SHIPPED (2a, 2b, time machine piece 3); layered disks not built.** **Write-back and layered disks** (disk-change spec §5). Deliberately not designed yet;
  the first increment should record which tracks changed, not just a flattened result, so
  it doesn't foreclose the layered approach.

  **PRIORITISED BY THE OPERATOR 2026-09-13: write support goes first, ahead of the
  networking entry below.** It is now load-bearing for two features rather than one -- see
  "Amiga networking over the floppy port", which cannot begin without it.

  **STARTED 2026-09-13. The capture path is built and the decode is verified on the host;
  nothing is applied to a disk yet.** What exists:

  * `src/mfm.c` -- sector decode from captured MFM: sync scan, both checksums, recovery into
    an ADF track. Tested against the golden tracks in `src/lib/adfmfm/fixtures` (the
    TypeScript encoder's output, asserted byte-identical to Greaseweazle) with the expected
    data regenerated independently in C from synthetic.ts's xorshift32.
  * `src/flux_bits.c` -- intervals to an MFM bitstream. Tested end to end: a golden track is
    turned into the intervals a drive would produce, fed back, decoded, and must give back
    the bytes that were encoded, including under +-8% speed error.
  * `src/flux_capture.c` -- the PIO/DMA half. Device-only and excluded from the host build,
    because only a floppy bus can exercise a state machine; every DECISION was deliberately
    kept out of it so that "untestable" covers register writes and nothing else.
  * `main.c` -- WGATE arms and disarms the capture, the service loop drains it bounded, and
    a finished capture is LOGGED. `WF_EV_WGATE` now fires.

  **THE SWITCH IS NOT THROWN.** WPROT is asserted for every mounted disk
  (`WRITE_BACK_IMPLEMENTED`), so the Amiga refuses to write and WGATE never goes active.
  Nothing captures in the field until that changes, which is one line and deliberately not
  done: the disk the Amiga is reading must not start changing underneath it before a real
  capture has been seen to be correct, and the history model below is not designed.

  **What remains, in order:** (1) connect the Amiga and watch a real write produce
  `write: trk N ... sectors 0x7ff (all 11)` in the log -- the capture is unproven until a
  real drive's flux has been through it; (2) design the history model, since the operator
  wants a TIME MACHINE (below) and that decides what a write even stores; (3) only then
  release WPROT and apply anything.

  **THE OPERATOR WANTS A TIME MACHINE (2026-09-13): rewind through an ADF's history.** That
  is a requirement on the storage model, not a feature to add afterwards, and it is why this
  entry has always said to record WHICH TRACKS CHANGED rather than a flattened result. The
  shape it argues for: an append-only log of per-write deltas against the original digest,
  where a version is the base plus an ordered run of deltas and rewinding is materialising a
  prefix of them. Sector-level granularity (512 bytes, the Amiga's own unit) rather than
  whole tracks, because a track write rewrites 5,632 bytes to change one sector's worth.
  Nothing here is built; it needs designing before any write is applied, because the first
  increment that flattens a write forecloses it.

- ~~**Automatic firmware updates for devices, behind a password confirmation.**~~ **DONE AND
  CLOSED 2026-09-25** (3ai, 3aj, 3ak). The operator ruled the password-confirmed Update button
  is the finished feature: the per-device auto-update opt-in below is NOT to be built. The
  original entry follows for the threat model. Requested by the operator 2026-09-13.

  **TREAT THIS AS THE MOST DANGEROUS FEATURE IN THE PRODUCT, because it is remote code
  execution on hardware in someone's home, by design.** Everything else here can at worst
  corrupt a disk image. This can turn the fleet into a botnet or brick every board at once,
  and a bricked board recovers only by physically unplugging it and holding BOOTSEL --
  which, for a device under a desk beside an Amiga, means the owner has to crawl under it.
  Design the threat model FIRST and the convenience second.

  **SIGN THE IMAGE WITH A KEY THAT IS NOT ON THE SERVER.** This is the one control that
  matters and the one it would be easiest to skip, because TLS already feels like enough.
  It is not: TLS protects the wire, and the device already verifies the server's chain
  against pinned roots, but neither does anything about a compromised Vercel account or a
  poisoned deploy pipeline. With releases signed offline and the public key compiled into
  the firmware, whoever owns the pipeline can push a STALE image; without it they own every
  board in the field, permanently and silently. Anti-rollback (refuse an image older than
  the running one) closes the stale-image case.

  **A/B slots, not in-place.** Flash is 16 MB on the PIM726 and the image is ~505 KB, so a
  second slot costs nothing worth counting, while an in-place write means a power cut
  mid-flash is a brick. The new slot is marked good only after it has booted AND associated
  AND completed one poll -- a watchdog-confirmed boot, with the bootloader falling back
  otherwise. An update that cannot verify itself is worse than no update.

  **NEVER FLASH WHILE A DISK IS MOUNTED.** A flash write disables XIP, and the argument in
  main.c above `dma_irq` spells out what that costs: `flash_safe_execute` parks core0
  entirely -- interrupts off, nothing executing -- for the duration of the write. That is
  survivable for a 4 KB token write and not survivable for 500 KB while the Amiga is reading
  a track. Gate updates on nothing being mounted and, ideally, the motor being off.

  **What already exists, so nobody rebuilds it:** TLS with pinned roots and the
  fetch-then-verify-then-publish discipline from `dc_fetch_image` (which is exactly the
  shape an update wants); `flash_safe_execute_core_init()` already called in main() and
  already relied on by `config_store` and `token_store`; `pico_flash`/`hardware_flash`
  already linked; ~3.7 MB of free PSRAM to stage a download into, which makes a power cut
  mid-DOWNLOAD harmless because nothing has touched flash yet; and the poll loop as the
  natural place to learn an update exists.

  **The password confirmation the operator asked for is step-up auth, and it is worth being
  precise about what it buys.** better-auth is configured with `emailAndPassword` enabled
  (src/lib/auth.ts), so re-prompting for the password is available today. It defends against
  a stolen session cookie -- someone with your laptop cannot silently reflash your hardware
  -- and it defends against nothing else. It is NOT a substitute for the signature: a
  compromised server can skip the prompt entirely. Time-box the elevated window (minutes,
  not the session), and require it per update rather than once per login.

  **Also worth having:** pinning a device to a version (so one board can stay behind while
  the rest move) and staged rollout.

  **CORRECTION, and it changes what the work is.** An earlier draft of this entry said
  "nothing on the web side knows what firmware a device is running". That was wrong, and
  checking took one grep: the device sends `firmwareVersion` in its REGISTRATION body
  (`dc_register`, from the compile-time `FIRMWARE_VERSION` in CMakeLists.txt), the server
  stores it in `devices.firmware_version`, and `device-card.tsx` already renders it as
  "fw <version>". The plumbing exists end to end.

  **The actual gap was that it was captured ONCE, at pairing.** The status heartbeat
  carried mountedDiskId, desired version, error, psramFree and rssi -- not the firmware
  version -- and a device does not re-register after an update. So the value shown in the
  Devices tab was whatever the board had when it was paired, and went stale the first time
  anyone reflashed. That is worse than showing nothing, because it looks authoritative.

  **BOTH of the two small pieces below are DONE as of 2026-09-22 (§3ai).** The heartbeat
  carries the version, and the version identifies a build. Read §3ai, not this paragraph,
  for what actually exists; the two items are kept here because they explain why:

  1. Add `firmwareVersion` to the status report -- firmware side in `dc_report_status`,
     server side one more optional field in the status schema and `recordStatus`. The
     heartbeat's own spec note already says "send everything the firmware knows, every
     time", so this is closing a gap rather than adding a concept.
  2. **Make the version identify a build.** It has read `4b.0` throughout every firmware
     change in this file's history, including the whole display, capture and decoder work,
     so today it distinguishes nothing. A version that does not change when the image does
     cannot support rollout, rollback or anti-rollback, all three of which the update design
     above depends on.

  **RP2350 hardware secure boot is a ONE-WAY DOOR** (it burns OTP fuses) and should not be
  part of a first increment. Note it, do not reach for it until the software path has been
  proven on boards that can still be recovered.

  **AUTOMATIC UPDATES SHIP OFF. OPT-IN, per device** (operator's decision, 2026-09-13 --
  reversing an earlier default-on reading of the same conversation, so do not "restore" it).
  A board never reflashes itself until someone has said it may.

  * **"Off" means the device never updates ITSELF.** A manual update stays available, behind
    the same password confirmation. That is the distinction worth drawing: the objection
    people have is to hardware changing under them unannounced, not to updating at all.
  * **A setting that gets overridden is not a setting.** There will be a temptation to force
    "critical security updates" through regardless. Do not. If someone has said no, the
    answer is to tell them loudly -- in the Devices tab, and on the panel -- that an update
    is waiting and why it matters. Silently updating a device whose owner declined is the
    thing that makes people distrust every other switch in the product.
  * **Per device. Operator-confirmed 2026-09-13 as the right granularity**, so each board is
    enabled or disabled for updates on its own. Keeping one pinned while the rest move is
    the ordinary case: it is how you keep a known-good device beside an Amiga that matters
    while trying a new build on another. An org-wide default may sit underneath it, but the
    per-device setting is the one that decides. The Devices tab should show, at a glance,
    which boards are opted out and which are behind -- an invisible opt-out becomes a fleet
    nobody realises is stale.

    **The default is OFF.** Recorded explicitly because a default is exactly what drifts
    when a setting is built months after it is specified.

    **What opt-in costs, and therefore what it obliges:** most boards will never be
    enrolled, because most people never visit a settings page -- so the fleet's normal state
    is stale, and "there is an update" has to reach someone who is not looking for it. That
    makes the visibility work below load-bearing rather than nice-to-have, and it is the
    part most likely to be dropped for time. If only one thing gets built beyond the flag
    itself, make it **the prompt at pairing**: that is the single moment the operator of a
    board is already paying attention to it.
  * **Enforce it ON THE DEVICE, not only in the server's logic.** A flag the device holds in
    its config store and refuses to act against is meaningfully stronger than one the server
    merely honours, because it survives a compromised server. Be honest in the UI about
    which kind it is: as a purely server-side flag it is a convenience control and NOT a
    security boundary, since a server that can ignore the flag can push firmware anyway.
    The device-side version is the one worth building.
  * Changing the setting needs the same step-up auth as an update, or the choice is
    trivially undone by whoever it was protecting against. That now cuts both ways: turning
    updates ON is the privileged operation, because it is the one that grants a remote party
    the right to run code on that board.

  **Making "off by default" honest rather than negligent.** Three things, in the order they
  matter:

  1. **Ask at pairing.** The one moment someone is demonstrably looking at that device.
     Offer it plainly -- neither pre-ticked nor buried -- and record the answer.
  2. **Show the state, not just the setting.** The Devices tab should say which boards are
     enrolled, which are behind, and by how much. An opt-in scheme whose UI shows only a
     toggle tells you what you chose, not what you are running.
  3. **Say when it matters.** A security-relevant release should surface against every
     un-enrolled device that is behind -- loudly, and without updating it. Per the rule
     above, a declined or unelected update is still declined; the answer is to tell someone,
     never to decide for them.

- **ARCHITECTURE DECISION 2026-09-13: the device keeps streaming FLUX, not ADF.**
  Raised while starting write support -- storing ADF on the Pico and encoding MFM there
  would cut the per-mount download by 2.25x (2,027,536 -> 901,120 bytes, ~3.2 s -> ~1.4 s
  at the measured 630 KB/s) and free ~2.4 MB of the 4.26 MB two slots currently take. Real
  wins, and the write path would have been simpler: a decoded track IS ADF.

  **Rejected because WFMF is FORMAT-AGNOSTIC and ADF is not.** The device streams whatever
  flux the server hands it, so a copy-protected disk, an HFE or an IPF can ride the
  existing path with NO FIRMWARE CHANGE. ADF cannot represent any of them. The operator's
  call, and the backlog entry below is what it buys.

- **Superseded by 3an (the real feature, read-only).** **HD floppies -- 2026-09-26 SPIKE DONE ON THE BOARD: both unknowns answered, feasible.** Throwaway code on branch `spike/hd-floppy` (worktree `.claude/worktrees/hd-spike`, commits `c996ee6`, `3aa7fc6`; not merged, not pushed). Kept from it for the real feature: `firmware/src/adf_mfm.c` (C ADF->MFM encoder, DD and HD, byte-identical to `src/lib/adfmfm` on 5 real disks x 160 tracks and to Greaseweazle HD fixtures) and the PIO `drive_id` program in `floppy.pio`. Results on hardware (Pico Plus 2 W, Kickstart/Workbench 3.1): **(1) encode time:** one HD track (22 sectors, 202,688 bits) takes median 3.7 ms from SRAM, 4.1 ms reading the ADF from PSRAM, worst seen 4.9 ms; well inside the ~15 ms head settle, so ADF-on-device with on-demand encoding stands. **(2) drive ID:** a PIO SM on pio0 (clkdiv 1) answering one bit on RDY per motor-off SEL0 select works: the DD build answered 32 selects and booted Workbench normally. **The phase is off by one select:** putting the logical HD ID `0xAAAAAAAA` on the wire made the Amiga read an invalid ID (black screen, DF0 never accessed); putting `0x55555555` on the wire made it see an HD drive -- it read the DD Workbench disk with 22-sector geometry, started to boot, and failed with "read error on block 56" (the first block where DD and HD layouts disagree), while the log shows 32 ID selects then steps and track reads. The real feature must shift the responder by one select (the motor-latch reset select should not carry bit 31, or the Amiga samples one select later) and prove `0xAAAAAAAA` logically, with a host test for the phase. Next: design the real feature (HD blank disk + adffs with root block 1760 in the browser, 1,802,240-byte upload, HD mount, per-disk ID, on-demand HD encoding). Board restored to release 1.3.1+g0ab8ce6 afterwards.
- **SHIPPED: HD read/write/history/editing, fw 1.5.1 2026-09-28 (3ao); rev B WDATA retest and bench steps 4-7 owed.** **HD floppies -- 2026-09-24 RESEARCH ADDED, STILL DEFERRED until the operator has the board to test on** (operator: "HD implementation will come later when I have the board you can test on"). Findings, sources in `docs/superpowers/research/2026-09-24-hfe-and-hd-floppies.md` Part C: (1) the ADF-on-device ruling below holds, and the unknown is CPU: an HD track (22 sectors, ~25 KB MFM) encoded on demand is ESTIMATED at ~1-10 ms on the RP2350 against ~15 ms of head settle -- measure it on the board before designing around it. (2) **The board answers NO drive ID today** (`dskchg.c`: removed because a GPIO ISR could not catch the 1-4 us select pulses). Amiga IDs: `0xFFFFFFFF` DD, `0xAAAAAAAA` HD, `0x00000000` none. HD needs a dedicated PIO state machine to shift the HD ID on RDY. (3) Kickstart 3.0+ for HD is still UNCONFIRMED by source (operator ruling stands). The planned first step when the board is back: a spike that ports the ADF->MFM track encoder to C (byte-identical to `src/lib/adfmfm`), times it on the board, and proves a PIO can answer the ID.
- **SHIPPED (see the entry above).** **HD floppies: 1.76 MB images, on a par with the 880 KB ones today. DEFERRED by the
  operator 2026-09-13**, same day it was raised -- kept here with its findings intact so
  picking it up again costs nothing. Requested as: create them, add files to them, mount them. The operator's own
  estimate that the MFM would be ~4 MB is right: an Amiga HD disk is 22 sectors per track
  against DD's 11, and the drive spins at 150 rpm rather than 300, so the SAME 2 us bitcells
  and the same 500 kbit/s cover a revolution twice as long. (An earlier version of this entry
  said "1 us bitcells" in the same sentence as "the same 500 kbit/s"; those contradict each
  other -- 1 us would be 1 Mbit/s, which Paula cannot take and is the reason HD drives spin
  at half speed. Verify against Greaseweazle's HD definition before relying on either.)
  160 tracks x ~25,000 bytes is ~4.0 MB per image.

  **OPERATOR RULING 2026-09-14: HD images are held on the device as ADF, not as flux.** The
  reasoning, as given: no NDOS games or demos were ever released on 1.76 MB disks, so there
  is no copy protection to preserve and the flux-not-ADF decision (README, "the device
  streams flux rather than holding ADFs") buys nothing for HD. HD drives were rare -- only
  the big-box Amigas had one natively. The use case is not software preservation but
  **getting files larger than 880 KB onto an Amiga simply**: build an HD disk in the browser
  (3u/3v already edit AmigaDOS volumes), mount it, copy off. That use case needs READ only,
  so it does not wait on write support.

  What the ruling changes:
  * **The PSRAM blocker below mostly dissolves.** An HD ADF is 1.76 MB, so two slots are
    ~3.5 MB against today's 4.26 MB for two DD flux slots -- the two-slot publish property
    survives. The cost moves to CPU: the device must build each track's MFM itself.
  * **A C port of the ADF->MFM encoder on the device**, producing one track on demand into
    the track buffer (an HD track is ~25 KB of MFM; `TRACK_MAX_BYTES` is 13,312 today).
    Verify it byte-for-byte against `src/lib/adfmfm` and Greaseweazle, the same way the DD
    encoder was verified -- never against its own fixtures.
  * **Measure the encode time before committing to it.** Core0 answers a seek in 1 ms median
    against ~15 ms of head settle (4a); encoding 22 sectors (checksums plus odd/even split)
    has to fit inside that margin, or be done ahead of the seek.
  * **Two image kinds on the wire:** the poll/image protocol needs to say "flux container" or
    "raw ADF", and `image_loader` needs a second parser. DD stays flux.

  **THE BLOCKER WAS PSRAM -- for HD-as-flux, which the ruling above no longer requires.** The part is 8 MB
  and today two slots of DD cost 4.26 MB (`SLOT_COUNT 2`, `TRACK_MAX_BYTES 13312`). Doubling
  the track size for HD makes one slot ~4.26 MB and two of them ~8.5 MB -- **over the part**.
  So HD forces a choice: a single slot (losing the fetch-the-next-disk-while-the-current-one-
  plays property that `psram_publish_slot()` exists to provide, and with it the guarantee
  that a failed fetch leaves the Amiga holding the disk it had), or a bigger PSRAM part on a
  future board. Decide that first; everything else is ordinary work.

  **What else it touches:**
  * `src/lib/adfmfm/constants.ts` -- SECTORS, TRACK_BITS, the gaps, ADF_BYTES and WFMF_BYTES
    all assume DD. They are measured values verified against Greaseweazle, so the HD set
    needs verifying the same way rather than derived by doubling.
  * NOT the PIO clock divider: HD keeps 2 us bitcells (see the correction above). What changes
    is the revolution: twice the bits per track, so the DMA wrap and INDEX come every
    ~400 ms instead of ~200 ms.
  * `src/lib/adffs/` -- AmigaDOS scales to HD but the root block moves (block 1760 on an HD
    volume, not 880), so anything that hardcodes ROOT_BLOCK needs to take it from the
    volume's size.
  * The 901,120-byte checks: `setDesired` refuses anything that is not exactly a DD image,
    and the ingest path and `toAdf()` assume the same. Those become "one of two valid sizes".

  **Which Amigas can read HD -- CORRECTED by the operator 2026-09-14.** An earlier version
  said an A500 cannot. Wrong: Paula is the same in every Amiga, and the 150 rpm spindle is
  exactly what keeps an HD disk inside Paula's data rate, so the chipset is not the limit.
  Aftermarket HD drives were sold for older models for this very use case. What remains to
  settle is not Paula but the two things the Amiga uses to decide a drive IS HD:
  * **The drive ID.** With the drive selected and the motor off, the Amiga clocks a 32-bit
    ID off RDY; DD and HD drives answer with different patterns. The board must answer with
    the HD one while an HD image is mounted -- and the DD one otherwise.
  * **trackdisk.device support -- OPERATOR RULING 2026-09-14: HD requires Kickstart 3.0 or
    later.** The operator's understanding is that 3.0 is where HD support arrived, and that
    a ROM upgrade on an older Amiga is common and reasonable to require; the current
    Kickstart for all models is 3.2.3 (as of 2026-09-14). So this is a documented
    requirement of the feature, not a blocker. The UI should say so where an HD disk is
    created or mounted, since a 1.3 machine would simply fail to read it.

- **Licences (2026-09-27/28):** software MIT (`LICENSE`); hardware CERN-OHL-P-2.0 (`wifi-floppy/hardware/LICENSE`,
  `NOTICE.md`), applied 2026-09-28 after Shanshe's grant on PR #3
  (https://github.com/stefanskotte/webadf/pull/3#issuecomment-5864414711). Still open: move the firmware to
  cyw43-driver v2.0.0 (MIT) once a pico-sdk release bundles it, then drop the RP-only note in THIRD-PARTY-NOTICES.md.
- ~~**Redesign the create-ADF menu**~~ DONE 2026-09-28 (`33d852c`): a "New disk" panel with Size (880 KB | 1.76 MB)
  and Filesystem (FFS | OFS) switches plus a Create button. Popover on desktop, bottom sheet under 640 px; both
  switches reset to 880 KB / FFS on every open. Full e2e 389/389 (one ECONNRESET flake in tosec-scan passed on rerun).
- **Passthrough to a physical DF0 on the same cable** **RULING 2026-10-08 (operator):** DEFERRED to the next PCB revision (rev C). (operator, 2026-09-28): let a real floppy drive share the
  ribbon with the board so the Amiga can use it too (the board answers only when its own disk is selected).
  Feasibility study 2026-09-28 (read-only, nothing measured): `docs/superpowers/research/2026-09-28-df0-passthrough.md`.
  In short: rev B can step aside in FIRMWARE ONLY (all six outputs are open-drain FETs; it never drives a host line),
  but passthrough must also switch OFF write capture, or the physical drive's writes land in the mounted image as
  a new library version. It is one-way: a physical drive on SEL0 (even empty) spoils the board's DF0, so a true
  toggle needs an SPDT on the drive's pin 10 (second pole to GP26 so firmware follows it), or a rev C header.
  Bench items owed: SEL1 on pin 12 of the A500 cables, VOL with two terminated devices, unflashed-board boot.
  **DECISION (operator, 2026-09-28): deferred to rev C, as a second floppy connector on the PCB** (study §3c: J5
  "DRIVE" header, all conductors straight from J1 except pin 10, which the board drives). Why: people keep their
  existing single-drive cable instead of hunting for one with two drive connectors. The firmware passthrough mode
  (outputs released, write capture off, eject/insert handshake) is still needed and lands with rev C. No rev B bodge.
- ~~**An NFC card for swapping disks within the mounted game or utility**~~ DONE 2026-09-28, see 3ap (operator, 2026-09-27): a dedicated tag
  that, when tapped, advances the drive to the next disk of the title that is mounted (rather than naming one disk).
  Relates to the multi-disk item below.
- ~~**Review Shanshe's updated PR #3**~~ DONE 2026-09-28: merged (`e2eb1f5`), hw:verify passes, BZ1 has a 6.5/5 mm double footprint. (operator, 2026-09-27): the buzzer footprint must be 6.5 mm pitch for the
  SEA-1295Y (comment posted 2026-09-27); run `pnpm hw:verify` on the PR's OWN files (the script checks the files
  next to it) and check BZ1's pad pitch.
- ~~**Context help for functions not everyone will understand**~~ **DONE 2026-10-05** (master d48bafb): "?" popovers +
  /help, 8 topics in `src/lib/help/topics.tsx` (one typed source; each claim cites its code). Deferred: the HFE "?"
  repeats per HFE row; nav pill width estimate predates the Help item. (operator, 2026-09-28). Example: "Write a Next-disk
  card" on the Devices page means nothing until you know what the card does. Options to decide between, not designed:
  - short inline hints: a small "?" beside such controls opening a popover with one or two sentences and a "More" link;
  - a Help subpage (e.g. /help) with a section per feature (NFC cards, Next disk and preloading, disk sets, write-back
    and history, write protection, HD disks, firmware updates), linked from those "?" popovers;
  - likely both: one-line popovers for the "what is this", the subpage for the "how and why".
  Candidates beyond the Next-disk card: the NFC fob button, "Disk set" / Add disks / Reorder, the preload line,
  write-protect WP/RW, "Extract as ADF" for HFE, the time machine (history / restore), firmware update states.
  Must work at 390 px (popover, not hover-only tooltips).
- ~~**Disk groups for sets without disk numbers**~~ DONE 2026-09-29 as "Disk sets", see 3aq (operator, 2026-09-28): an OS or application install such as Workbench
  3.1 (Install, Workbench, Locale, Extras, Fonts, Storage) is a set of disks mostly needed together, e.g. installing
  Workbench to a hard drive, but the disks carry no "disk N of M". Today each one lands as its own one-disk title
  (the live library has `amiga-wb31_workbench` as a lone disk 1), so Next disk and the Next-disk card (3ap) can't
  step through them. Not designed. Starting points:
  - reuse the title as the group: let a person put existing disks into one title and order them (the rule in
    `src/lib/next-disk.ts` already works on disk numbers, so a group is just ordered disk numbers under one title);
  - or a separate "group" that references disks across titles, if a disk must also stay its own title;
  - suggest groups: TOSEC names carry set info (e.g. "Workbench v3.1 (1993)(Commodore)(Disk 2 of 6)(Extras)"),
    and volume names (Install3.1:, Workbench3.1:, Extras3.1:...) are recognisable;
  - an install asks for a disk by VOLUME NAME, so "insert Extras3.1:" could one day pick the right disk of the
    mounted group automatically (relates to multi-disk idea 4, detecting "insert disk 2").
  - **Real example (operator, 2026-09-28): the official AmigaOS 3.1.4 release** ships as `Install3_1_4.adf`,
    `Workbench3_1_4.adf`, `Extras3_1_4.adf`, `Storage3_1_4.adf`, `Fonts.adf`, `Locale.adf`,
    `ModulesA1200_3.1.4.adf` (plus Documentation/ and ROMs/ folders). No disk numbers, no TOSEC name, and only some
    files share the `3_1_4` suffix, so filename matching alone would miss Fonts and Locale. Better signals: the
    disks were uploaded together in one batch, and their VOLUME names (read with adffs) belong to one release.
  - **Operator requirements if groups are suggested:** a group must have a NAME the person can set (e.g. "AmigaOS
    3.1.4"), and a wrong suggestion must be fixable by hand: move a disk in or out, break a disk out of the group,
    and reorder (Install first).
  - **Not the same thing as the higher-level grouping (operator, 2026-09-28).** The library already groups at a higher
    level: the type (Games, Demos, Utilities) and user collections. A disk group is a lower level: the disks that
    make up ONE thing (an OS release, an install set), mounted and swapped together. The UX must keep the two
    clearly apart and be intuitive:
    - a distinct name in the UI ("disk set" rather than "group", so it can't be read as a collection);
    - it lives where a title's disks already live (the title page and card: "Disk 2 of 7" style), not in the
      collections rail;
    - a set sits INSIDE a type and can be filed in collections like any title.
    Design this with mockups (visual companion) before any code.
- **Multi-disk games while playing: a smart way to advance to the next disk.** **RULING 2026-10-08 (operator):** investigate ideas 3+4. A real external DF1 may be present, so the second drive must be a per-board SETTING. Research: `docs/superpowers/research/2026-10-08-df1-second-drive.md`. Ideas 1 (Next disk) and 2 (preload) DONE 2026-09-28, see 3ap; ideas 3 (answer as DF0+DF1) and 4 (detect "insert disk 2") still open. Requested by the operator
  2026-09-26. What the board already has to build on:
  - it knows the set: every mount carries diskNo/diskCount ("disk 1 of 2" on the OLED);
  - two PSRAM image slots (SLOT_COUNT 2), one idle while playing;
  - a working disk-change (CHNG) path, so a swap looks like a real eject + insert to the Amiga;
  - rev B wires SEL1 (pulled up), the second drive's select.
  Ideas, simplest first:
  1. **One action "Next disk"**: in the drive chip's menu, and as a long-press / double-tap of the game's
     NFC tag (must not clash with "same tag = no-op"). Server side it is setDesired(next disk of the game).
  2. **Prefetch the next disk into the idle slot** as soon as disk N mounts, so any swap is instant instead
     of a ~5 s fetch (needs the loader to fill the non-active slot without disturbing the served one).
  3. **Answer as DF0 AND DF1 at once** (disk N on SEL0, disk N+1 on SEL1, one per slot): many multi-disk
     games read disk 2 from DF1 and never ask for a swap. Needs two-drive emulation in firmware; hardware
     is on rev B.
  4. **Detect "insert disk 2"**: a game waiting for a disk usually re-reads the same track in a loop; spot that
     on an unchanged disk, show "Disk 2?" on the OLED and swap on a tap or after a delay. Risk of false
     positives -- measure real games first (log seek/read patterns while a swap prompt is on screen).
  Suggested order: 1 + 2 (cheap, predictable), then 3, with 4 as an experiment.

- **SHIPPED fw 1.3.0 (3am); bench acceptance owed; see the open NFC regression entry.** **NFC "tap a card to mount" on the board (PN532, I2C, read AND write).** Requested by the operator
  2026-09-24: a PN532 module reads a disk's hash off an NFC card, the board calls the web app, and the
  web app mounts the matching ADF. The module connects over I2C. **REVISED 2026-09-25: the board
  must also WRITE tags** — the operator has no other NFC writer, so for testing (at least) the same
  board has to put a disk's identity onto a blank card, e.g. "write the mounted disk to the next
  card tapped". The PN532 writes NTAG21x natively, so this is firmware work, not a hardware change.
  **Clarified the same day: writing is a DEV TOOL that Claude drives, not a web-app feature.** The
  operator says "write the hash of diskxyz.adf to the NFC tag" and Claude does it: resolve the
  disk's sha256 (from the file, or the DB by name), send it to the board over the USB CDC console
  (e.g. an `nfc write <sha256>` command the firmware accepts), and report the read-back. No UI, no
  server endpoint for writing. This answers the "how cards get written" question below.
  **THE MODULE IS ON THE BENCH AND READS TAGS (2026-09-25), branch `nfc-identify`.** It is NOT a
  PN532, whatever the listing said: it is an **HW-147C with a Si512** (sanded chip; the operator's
  vendor pack `~/Downloads/HW-147C-V0.0.1-20240904-1` names it, with datasheet and example code).
  Measured: I2C address **0x28** (vendor `SLA_ADDR 0x50`, 8-bit), no answer to the PN532 protocol
  at 0x24 or 0x28, VersionReg 0x82, 7 of 8 MFRC522 reset values match (ModeReg 0x3b, not 0x3f).
  It is a **PN512-style part**: it answers RC522 register access, but **reads no tag until
  ControlReg's Initiator bit (0x10) is set** -- two tag watches saw nothing without it. With the
  vendor's `PCD_SI512_TypeA_Init` copied line for line (Initiator, TxMode/RxMode 0, ModWidth 0x26,
  RFCfg 0x68, 25 ms timer, 100 % ASK, ModeReg 0x3D), both kit tags read at once: white card UID
  73 4a 0f 29, blue fob 24 19 b6 01, both ATQA 04 00 = **MIFARE Classic 1K** (writing the 32-byte
  digest needs Crypto1 auth, default key FF..FF; NTAG stickers would be simpler), 173/173 WUPA
  clean. Wiring: VCC pin 36 (3V3), GND, SDA pin 24, SCL pin 25 shared with the OLED; DIP switch 1
  ON, 2 OFF. **A loose SDA/SCL lead makes it vanish from the bus while the OLED carries on** --
  seen once, the boot scan's missing 0x28 line is the tell. `src/nfc_probe.c` is a BENCH probe:
  it blocks boot 20 s for a tag watch (skipped on trial boots, whose ROM deadline it would miss),
  so it must not ship. *(Superseded 2026-09-26: the board now runs release 1.3.0, seq 10 -- §3am.)*
  Flash backup from before: `~/.webadf/board-backups/2026-09-25-192817-before-nfc-identify.bin`.
  **`picotool reboot -f` does NOT reboot this firmware** (it reports success; USB never drops), so
  every bench install needs the operator's BOOTSEL. And `cat` of the CDC port does not raise DTR
  on this Mac; a reader that sets DTR with TIOCMBIS works.
  Nothing designed yet. Facts to start from:
  - **The I2C bus already exists.** The OLED is on I2C1, GP18 (SDA) / GP19 (SCL), header pins
    24/25 (`floppy_io.h:57-58`). The PN532's I2C address is 0x24 and the SSD1306's is 0x3C, so
    they can share the bus. Check the pull-ups and the PN532 board's own level/DIP settings (I2C
    mode, 3.3 V) before assuming.
  - **Keep it off core0.** An I2C transfer is milliseconds (`activity_led.h:17`: ~20 ms per OLED
    write) and core0 is the real-time floppy side. Card polling belongs on core1, next to the
    display and the network, and it must share the bus with the OLED code (one owner, or a lock).
  - **What the card holds.** A SHA-256 is 32 bytes (64 hex characters), which fits an NTAG213
    (144 bytes of user memory) as an NDEF text record. Decide raw digest vs a disk id. A digest is
    content, and one org can have several disk rows with the same bytes (the disk id is what
    `readDesired` resolves). A disk id names exactly one row but only means something inside one
    org.
  - **The boundary is the device's org, not the card.** The card is untrusted input: the server
    must mount only what the device's own org is entitled to (the same entitlement check
    `/api/device/image` makes), answer "not found" identically for an unknown and a foreign
    digest, and go through the same holder/`setDesired` path the web UI uses, so write-back and
    mounted-disk rules still hold. It needs a new device-authenticated endpoint (for example
    `POST /api/device/mount` with the digest), bumping `desiredVersion` like a web mount.
  - **Open questions for the operator:** what the card stores (digest vs disk id), how cards get
    written (a "write NFC card" helper in the web app for a phone, or an external tool), what a
    tap does when a disk is already mounted (replace, or ignore until eject), and whether a tap
    of the mounted disk's own card should eject it.
  - Bench-only: needs the module wired to a board, so it waits for the board like HD.

- **Support HFE and IPF, for copy-protected games.** **HFE v1 IMPLEMENTED 2026-09-24, see §3al (bench acceptance owed; v3 later).** **2026-09-24: IPF IS RULED OUT** by the operator ("riddled with licensing": the CAPS/SPS decoder library's terms), so do not propose it again. HFE, including v3, is being planned. Requested by the operator 2026-09-13,
  and the direct payoff of the decision above: both are flux/bitstream formats, which is
  exactly what WFMF already carries, so the work is server-side conversion into the
  container the device already streams. **No firmware change, and no board change.**

  **The two are NOT equal in difficulty, and the difference is licensing, not code.**

  * **HFE** (HxC Floppy Emulator) is an open, documented format: a header plus per-track
    bitstream at a stated bitrate. Converting it to WFMF is mechanical -- both sides are
    bitstreams -- and it is the one to do first. It also gives the whole path a test that
    does not depend on owning a protected disk.
  * **IPF** (SPS/CAPS) has no published specification. Reading it in practice means the
    SPS `capsimg` library, which is closed source, and its redistribution terms must be
    read BEFORE any work starts -- not after. Treat "can we even ship this" as the first
    question, the same way PaulaNET's missing licence turned out to be the first question
    there. Do not assume; check.

  **What still cannot be emulated regardless of format:** protections that depend on
  physical media properties rather than on flux we can replay -- weak/fuzzy bits that read
  differently each revolution, and long-track timing. Some of those the WFMF container
  could carry with work (multiple revolutions per track); some cannot be done by any
  emulator on a 500 kbit/s interface. Worth establishing which before promising a title
  list.

- **Disk set "Add disks..." leaves disks in Uncategorized (operator, 2026-10-10).** Disks added to a set from
  inside the set (its "Add disks..." function; seen creating "Workbench 3.2") stay in the library's Uncategorized
  section; they should move to where the set lives, as dragged-in disks already do. **FIXED 2026-10-10 (0bc4f3b):**
  the cause was not placement (both paths share addDisksToSet) but the dialog listing only the 20 newest titles with
  no sign of more; all 35 disks of that upload share one created_at, so 13 were never offered. The dialog now says
  "Showing N titles — there are more." with Show more. The operator's 13 disks (Storage, GlowIcons, HDSetup, ...)
  still sit in Uncategorized: add them via Add disks… > Show more. No data was changed.
- **SHIPPED: the redesign roadmap's Phases A-C, 2026-10-23..27 (Current order above).** **A new design for the web app (operator, 2026-10-13).**
  - **The product is renamed webfloppy, hosted at https://webfloppy.io** (operator, 2026-10-18: "for the redesign,
    the product name changes to webfloppy - so all hosting will be on https://webfloppy.io").
  - **The rename touches more than the UI:**
    - visible names: the UI, help text, emails, the README and the board's OLED/portal strings;
    - the default server host the firmware ships with, plus a path for boards already paired to webadf.vercel.app
      (keep the old host answering, or redirect it, until every board has moved);
    - Vercel domains and DNS, auth callback URLs and cookie domain, the Resend sender domain;
    - GitHub repo/release names, if those change too;
    - the self-host image name.
  - **Plan it with the redesign. Never break a paired board's server host.**
  - Based on the design canvas
  https://claude.ai/artifact/66QQLv1VK4Ye2gBNaV4F6S#page-7942877721ad ("webfloppy retro"). **Areas the canvas does
  not draw are to be inferred** from it (operator's words: "missing areas should be inferred").
  - **The canvas has two pages.**
    - **Retro**, "beige hardware UI": Devices, Library, Title, Upload, five Admin screens (Overview, Users,
      Invites, Scan, Firmware) and the headers.
    - **Modern**, the canvas's launch page: Devices, a Devices display modal, the header and its multi-drive menu,
      Library (collections, grid and table), Title detail, Upload, Disk files (Workbench 3.1), plus components (a
      disk icon with specimens, and the board display).
    - **Target: Modern** (operator, 2026-10-18: "the redesign should use "modern" as its a proper mix of old and
      new in one"). Retro is reference only, e.g. for Admin, which only Retro draws.
  - **Read the canvas on 2026-10-13** (`project/canvas.json`: 22 artboards). Not drawn on Modern, so to be inferred:
    - Admin (drawn only on Retro);
    - Help and its "?" popovers;
    - collections and disk-set pages;
    - the disk page's history, time machine and Mount bar;
    - the device card's second-drive setting and Network checklist (PaulaNET Phase 3);
    - the display editor, beyond the modal;
    - sign-in, sign-up and account;
    - search;
    - empty, error and loading states;
    - all phone layouts (the app must stay usable at 390 px, 3j).
  - **Approach, when it is picked up:** this is architectural. It needs a brainstorm, a spec and a plan, then a
    page-by-page reskin behind the existing test ids, so e2e keeps passing. Keep the rules already learned:
    - `--amber-text` for amber text;
    - the device-card bezel (3ay);
    - show both values of a state;
    - help text changes with behaviour.

- ~~**Accept `.dmz` (gzipped DMS) uploads (operator, 2026-10-12).**~~ **DONE 2026-10-13 (merge 9856cca): gunzip capped at 4 MiB, then the DMS path; everywhere `.dms` is accepted except the CLI (it uploads raw). No real DMS packer here: the CI fixture is NOCOMP; an opt-in test gzips adf-archive/powerglove.dms.** `.dmz` is a DMS archive compressed with gzip, as
  `.adz` is to `.adf`. Today the dropzone and `src/lib/archive/disk-image.ts` take `.adf/.dsk/.adz/.dms/.hfe`
  (`DISK_IMAGE_PATTERN`, `accept=".adf,.dsk,.adz,.dms,.hfe"` in `src/components/ingest/dropzone.tsx`), so a `.dmz`
  is refused. The shape is to gunzip it with the same bounded inflate as `.adz` (the gzip-bomb limit), then pass the
  result to `readDms`, with `from: 'dms'` (or a new `'dmz'`) and `adfName` mapping `.dmz` to `.adf`. Also check:
  - every place that lists the extensions (the URL ingest in `url-ingest.ts`, the CLI, the help text, the
    default-name rule in HANDOFF 3as that keeps `.adf/.adz/.dms/.hfe/.ipf`);
  - a test with a real `.dmz` fixture, including one that is gzipped but not DMS inside, which must be refused
    cleanly.
- **SHIPPED: LZ4 in fw 1.16.0+; Rob PR #6 open (#5 for raw RLE).** **LZ4 as an alternative to RLE for PaulaNET payloads (operator, 2026-10-12).**
  - **2026-10-13: research done and our own 68k module BUILT (branches pushed, not merged).**
    - `research/paulanet-lz4`: measurements and a DRAFT protocol for Rob (`docs/superpowers/research/2026-10-13-paulanet-lz4.md`). Linked LZ4 takes HTML to 41 % and text to 71 %. The model gives +18-69 % download speed on compressible data even on a 68000. Uploads stay RLE below a 68030/40.
    - `feat/lz4-68k`: `m68k/lz4/`, MIT, self-contained, with register-call and C entry points.
      - **Decoder:** never writes outside [dst, dst_end). Measured 22.3 c/B on text (checked), against Carré's 20.0. An assemble-time `LZ4_68K_UNCHECKED_READS` drops the two match-source checks: 20.9 c/B, writes still safe.
      - **Encoder:** 126-130 c/B on text, bit-exact with its C model; linked/prefix mode; table 256-16384.
      - **`test.sh`:** liblz4 round trips, fuzz, >64K runs, memory-trace tail and odd-address checks, for both builds.
      - **Review:** found a 64 KB overwrite (fixed), an encoder mismatch (fixed) and an overstated attribution (fixed: the fast path uses Carré's technique, no code copied). The re-review says READY TO SHARE.
    - **Next:**
      - the operator shares the module and the draft protocol with Rob;
      - agree the protocol (open questions in research §7);
      - board side (liblz4 BSD, state size vs SRAM);
      - a bench measurement on the A500.
  - **Today:** batches in both directions are RLE-compressed (`pnet_mfm.c` `pnet_rle_encode/decode`). Cylinder 76's
    `flags` = 3 (`PNET_ST_FLAGS_RLE_BOTH`) tells Rob's driver to use RLE. RLE only shrinks runs, so ordinary IP traffic
    (TCP payloads, already-compressed files) gains almost nothing. LZ4 typically saves far more on text and protocol
    headers.
  - **The constraint:** Rob's unmodified `PaulaNET.device` (Phase 2/3 decision: no copy of our own) understands only
    RLE. LZ4 therefore needs one of:
    - (a) Rob adding it upstream, signalled by a new `flags` bit on cylinder 76, so old drivers keep RLE;
    - (b) a driver of our own, which the operator ruled out for now.
  - **Board side:** the RP2350 can do LZ4 cheaply both ways. Keep RLE as the fallback, and pick per batch whichever is
    smaller.
  - **Amiga side:** LZ4 decompression on a 68000 is fast, since well-tuned 68k decoders exist. Compression (Amiga to
    board) is the expensive direction on a 7 MHz CPU. A first step could be LZ4 board-to-Amiga only, with RLE kept
    for Amiga-to-board.
  - **Measure first:** capture real batches from the Phase 2/3 bench (ftp, http, DNS) and compare RLE against LZ4
    sizes on the host before asking Rob or designing anything.
  - **Investigate both directions separately (operator, 2026-10-12):**
    - **Download-only:** the board compresses with LZ4 and the Amiga decompresses; the upload stays RLE.
    - **Both ways:** the Amiga also compresses.
    - Weigh both against the CPU. On a 7 MHz 68000, time spent compressing can cost more than the floppy-link time it
      saves, so measure on the A500 bench:
      - decompress and compress cycles per KB;
      - the KB/s the floppy link saves, against the throughput already measured (47.5 KB/s, Phase 2 §3bi);
      - the effect on the driver's busy-poll and on Workbench responsiveness.
    - **Possible outcome:** LZ4 is enabled per direction, depending on the Amiga's CPU. For example, download-only on a
      68000, and both ways on a 68020/030 or faster.
    - **How the CPU would be known:** the driver reads `AttnFlags` from ExecBase. It reports the CPU to the board, or
      the board advertises what it supports in cylinder 76's `flags` and the driver picks.
    - Either way this needs Rob's driver to take part (see the constraint above).
  - **Rob is on board (operator, 2026-10-12):** he agrees to LZ4 support in his driver, so route (a) is open. It is
    GO, after Phase 3. The first step is still the host measurement above. The flag bit, the CPU gating and the frame
    format are then agreed with Rob before either side implements anything.
  - **Research done (2026-10-13, branch `research/paulanet-lz4`, not merged).** See
    `docs/superpowers/research/2026-10-13-paulanet-lz4.md` and `tools/lz4-measure/`.
    - **Sizes (measured):** linked LZ4 cuts HTML to 41 % (RLE 97 %), C source to 57 % and text to 71 %. Random data
      and single small frames do not shrink.
    - **68000 decode (emulated):** 300-510 KB/s.
    - **Our prototype compressor:** 29-87 KB/s, byte-exact against its C model.
    - **Recommendation:**
      - LZ4 board-to-Amiga on every CPU (an estimated +18-69 % download speed on the A500);
      - uploads stay RLE below a 68030/40.
    - **Draft protocol for Rob:** in the research document.
    - **Rob's experimental LZ4 is not standard:** his match offset is big-endian. The draft proposes the standard.
  - **Decision (operator, 2026-10-13): our own LZ4, both the decoder and the compressor, in 68000 assembly.**
    - We use no third-party 68k code, even permissively licensed code such as Carré's MIT decoder.
    - MIT-licensed, as a self-contained module Rob can embed in his driver.
    - Verified bit-exact against the reference lz4 library on the host, as tools/netloop does for RLE.
    - The decoder's target is at least the measured third-party figure: 300-510 KB/s on a 7 MHz 68000, with an
      output-end bounds guard.
- **SHIPPED: fw 1.20.2 + Transfer 2.1 (3cc, 3cd).** **Upload from the Amiga to the web app (operator, 2026-10-16).** The reverse of Phase 4: a file on the Amiga goes
  into the web app, as a library disk if it is an ADF, otherwise as a plain file. Constraints known today:
  - The board's local path caps frames from the Amiga to the board at 256 bytes (`PNET_LOCAL_A2B_MAX`, 3bm). That cap
    was fine for Phase 4's acks, but bulk data from the Amiga needs it raised, or the frames sent out by radio.
  - The firmware's upload to the server reuses the board's session, as write-back does.
  - Amiga side: a `Send` beside `Receive` (same tools/receive core and protocol style), or a mode of Receive.
  - Where the files land in the web app follows from the Upload page split (Phase 4 increment 3).
  Not started.
- **SHIPPED as Send to Amiga (Phase 4, 3bv).** **Drop files onto the Amiga's RAM: (operator, 2026-10-09; after PaulaNET works).** A drop zone in the web app that
  copies the dropped files straight into the running Amiga's RAM disk. Needs PaulaNET online first. Shape to
  decide then: a small Amiga-side receiver (started from the driver disk / WBStartup) that the board or the server
  pushes files to over TCP and that writes them to RAM:, vs. driving an existing Amiga FTP/server tool. Questions:
  how the web app reaches an Amiga behind the user's router (via the board's existing server session, not inbound
  connections), size limits vs. free RAM, and file names/protection bits (the ADF file-operation code already maps
  these). **Operator, same day:** a small Amiga config program sets where drops land (default RAM:, e.g. a
  directory on the IDE drive), stored Amiga-side (ENVARC:) so the receiver reads it; the web drop zone could show the
  current target.
- **SHIPPED in phases (Phase 3 fw 1.11.0; Phase 4 Receive -> Transfer 2.1; Amiga->web uploads fw 1.20.2).** **Amiga networking over the floppy port (PaulaNET-style).** **Shape decided (operator, 2026-10-09):** the network
  is a third DF1 mode (Off / Disk / Network, the existing `secondDrive` setting), while DF0 keeps serving full
  80-cylinder disks -- no track-map conflict. Scope is **Workbench only**; games that take over the hardware are out
  of scope. Paula has one disk DMA channel, so DF0 and network traffic interleave per track request (a DF0 copy
  raises ping to several hundred ms and shares the ~43 KB/s; idle DF0 gives the network all of it). Next: a
  research spike (PaulaNET's protocol and how it gets packets onto Wi-Fi -- NAT vs bridging; board headroom: core1
  heap, lwIP pbufs, core time with DF1 serving generated tracks) before any code. **Research DONE 2026-10-09:**
  docs/superpowers/research/2026-10-09-paulanet-df1.md -- recommends L2 sharing of the board's own MAC (Amiga gets
  its own router lease, board demuxes by IP; DHCP client-id needed), PaulaNET's protocol on cylinder 77 only with
  Rob's written grant (draft email in the doc, section 7), and Phase -1 (AmiTCP_NG on the A500 with Kickstart 3.1,
  no code) then Phase 0 (track-77 loopback, measured on the A500) before anything else. **Operator, 2026-10-09:**
  the bench A500 has **1 MB chip + 8 MB fast RAM and an IDE controller (on the 8 MB expansion)** -- Phase -1 installs
  a basic Workbench 3.1 to the IDE drive, then AmiTCP_NG onto it (the realistic target: stack on HD, DF0/DF1 free); **Rob granted permission to use all of PaulaNET (protocol, driver,
  code) as long as the overall licence is respected** -- keep his notice and credit him; ask the operator for the
  written message to store under docs/ for provenance. Phase -1 is the operator's (AmiTCP_NG v4.1.8 ADF:
  https://github.com/MW0MWZ/AmiTCP_NG/releases/download/v4.1.8/AmiTCP_NG-v4.1.8.adf). **Phase -1 PASSED
  2026-10-09:** AmiTCP_NG v4.1.8 installed on the A500's IDE Workbench (KS 3.1); `ping 127.0.0.1` replies; `avail` with the
  stack running: 446,544 B chip free, 7,713,448 B fast free (acceptance bar was >= 100 KB chip). **Phase 0 GO (operator, 2026-10-09):** Rob's framing only (his grant makes PaulaNET-compatible the
  choice; the MFM alternative is dropped), and the bar to continue to Phase 1 is >= 15 KB/s and a median round trip
  <= 250 ms on the A500. Plan: docs/superpowers/plans/2026-10-09-paulanet-phase0-loopback.md. **Phase 0 PASSED 2026-10-11 (3bg): 18.3 KB/s at N=8000, median 51 ms at N=64.** **Phase 1 PASSED 2026-10-11 (3bh): the A500 leases its own address through the board; ARP 1000/1000, median 51 ms.** **Phase 2 PASSED 2026-10-12 (3bi): AmiTCP_NG online through Rob's unmodified PaulaNET.device, 47.5 KB/s.** **Phase 3 PASSED 2026-10-13 (3bj): Network (PaulaNET) is a DF1 setting in release 1.11.0, with the driver disk served as DF1 (DF0 empty or changing included) and Install on it. Phase 4 (drop files onto the Amiga) is next, spec 2026-10-12 §9; its first step is the spike on board-Amiga local reachability.** **Stack decided (operator, 2026-10-09):** the Amiga-side TCP/IP stack behind the PaulaNET device is AmiTCP_NG, https://github.com/MW0MWZ/AmiTCP_NG. Check its licence alongside PaulaNET's, and how its SANA-II driver interface meets PaulaNET's device. **UNBLOCKED 2026-10-09:** RobSmithDev replied that he has no issue with us implementing PaulaNET, as long as the licences are respected. Check PaulaNET's licence terms (code and protocol) before any design, and credit him as the licence requires. Not started. Raised by the operator
  2026-09-13 after finding RobSmithDev's PaulaNET. Genuinely attractive, and explicitly a
  SECOND PRODUCT on the same board rather than an increment to disk serving: it makes the
  Amiga itself reach the internet, and does nothing to make disks load better.

  **Our hardware already is his hardware.** PaulaNET is a Pico W / Pico 2 W on the external
  floppy port with 2N7002 level shifters and the CYW43439 radio; this board is an RP2350B
  (PIM726) on the floppy port with BSS138 level shifters and the same radio. Every signal it
  needs is already broken out, WDATA (GP7) and WGATE (GP8) included. **No board change, and
  rev B does not need to account for this.**

  **How it works, so nobody has to re-derive it:** the Amiga sees a floppy drive (DF1:) and
  moves data with plain `trackdisk.device` raw commands, `ETD_RAWREAD` / `ETD_RAWWRITE`.
  Tracks 0-74 hold a small AmigaDOS disk carrying the driver; **75 is AP scan results, 76 is
  device configuration, 77 is ethernet data**. An RLE scheme chosen so its output can always
  be locked onto by Paula avoids MFM's 2x cost; without it the rate halves. Measured at
  ~43 KB/s with 80-120 ms ping on an unaccelerated A1200 -- about 70% of the 500 kbit/s the
  port can carry, which independently confirms the "floppy speed" finding recorded below.

  **THE TRACK MAP IS A REAL CONFLICT, not a detail.** A standard ADF uses all 80 cylinders, so
  a drive cannot serve a real disk and carry a network on tracks 75-77 at the same time.
  Either the device switches modes (network only while nothing is mounted) or networking gets
  its own drive, which is what PaulaNET assumes by sitting on DF1.

  **Licensing, which decides the shape of the work.** PaulaNET carries NO licence --
  "Copyright (c) 2026 RobSmithDev. All rights reserved." -- so neither its firmware nor its
  `PaulaNET.device` may be copied or vendored. **The operator is asking Rob directly
  (2026-09-13), noting this project is open anyway.** Until that answer comes back, assume
  nothing of his can be used, and do not start a clean-room reimplementation on the
  assumption that it must be: an email is cheaper than a SANA-II driver.

  **What we would actually have to write is the Amiga side, and that is most of the job.**
  A SANA-II network device driver (VBCC), which is Amiga systems programming this project has
  never touched. The Pico half is comparatively small once write support exists.

  **Stack: AmiTCP_NG** (https://github.com/MW0MWZ/AmiTCP_NG), named by the operator.
  GPL-2.0, actively maintained, a fork of AmiTCP/IP 3.0b2 offering a Roadshow-compatible
  `bsdsocket.library` ABI. It consumes **any SANA-II device** through its `device=` setting
  and is already hardware-validated against `wifipi.device` on PiStorm -- so there is a
  working precedent for exactly this shape of driver.

  **The layering also settles the licence question for our own code:** a SANA-II driver talks
  to the stack over Exec device I/O, not by linking against it, so such a driver is not a
  derivative work of AmiTCP_NG and its GPL does not propagate into it. That also means the
  stack stays the user's choice -- Roadshow or AmiTCP_NG -- rather than something we bake in.
- **SHIPPED: Docker self-host P1-P3 merged 2026-10-16 (3bp-3bs); OMV install kept.** **Self-host on the local network: Docker containers, a local URL, local hardware.** **RULING 2026-10-08 (operator):** DEFERRED for later. Requested by
  the operator 2026-08-31 as a nice-to-have. Substantial but not exotic — the shape of the work is
  known, and most of it is swapping two managed services for local ones. What it actually touches:

  - **Blob storage.** `src/lib/storage.ts` is built on `@vercel/blob`, including presigned upload
    tokens. Needs an S3-compatible backend (MinIO) or a filesystem store behind the same
    `diskStore` interface — that interface is already the seam, so this is a re-implementation
    rather than a rewrite of callers.
  - **Postgres.** The app uses `@neondatabase/serverless`'s HTTP driver, and that single choice is
    why this codebase has **no transactions** and leans on `db.batch()` everywhere (see
    `src/lib/admin-delete.ts` and `src/lib/tosec-apply.ts`). On a plain local Postgres with
    `node-postgres`, `db.transaction()` genuinely works — so self-hosting would *simplify* those
    modules, not complicate them. Worth knowing before anyone assumes the batch style is
    load-bearing everywhere.
  - **Scheduling.** `vercel.ts`'s `crons` has no meaning off-platform; the nightly scan needs a
    real scheduler (a container running cron, or a loop calling the route with `CRON_SECRET`).
  - **Function limits.** The `maxDuration` exports and the sweeper's ~240 s wall-clock budget are
    shaped around a 300 s serverless ceiling that does not exist in a container. The budget can
    stay (it is harmless and keeps runs bounded) but is no longer a constraint.
  - **Build.** `next.config.ts` sets no `output` mode; a lean image wants `output: 'standalone'`.
  - **`BETTER_AUTH_URL`** and the session cookie settings need the local origin — and note the
    recorded warning that touching `crossSubDomainCookies` or `sameSite` removes the only CSRF
    defence the mount and eject routes have.

  **The part that is genuinely awkward, and the reason this is more than a packaging exercise:**
  the firmware's `WEBADF_HOST` is **compile-time** (`wifi-floppy/firmware/CMakeLists.txt`, currently
  `webadf.vercel.app`), and that was a deliberate security decision in plan 4b — making it
  portal-editable would let anyone who reaches the provisioning AP point a board at a server of
  their choosing. So pointing boards at a local instance means **reflashing them**, and the
  device connects over TLS with mbedTLS: a local instance needs either a publicly-trusted
  certificate for its LAN name or its CA baked into the firmware image. Neither is hard; both
  need deciding before this is usable with real hardware rather than just in a browser.

  **Operator note 2026-10-09:** when self-hosting, the server URL the boards talk to has to be
  dynamic somehow -- a per-build reflash per site is not acceptable. Options to weigh against the
  4b decision above: a server URL set at pairing time and stored with the token (the pairing code
  already proves the user owns the server); a signed "server binding" the hosted service issues;
  or set only over USB (picotool/serial), never from the open AP. Each still needs the TLS answer
  (public cert for the LAN name, or a CA pinned per server at pairing).

  **Operator note 2026-10-14 (backlog): an override config ON THE BOARD.** For hosting your own web app, the board
  should accept an override file stored on the board itself, holding at least: the remote server URL; whether
  HTTPS is required; whether the certificate must be valid (chain + name) -- "and such" (to decide in the spec:
  e.g. a pinned CA or certificate fingerprint, port). No default changes: without the file the board talks to the
  compiled-in `webadf.vercel.app` over verified TLS as today. Fits the "set only over USB, never from the open AP"
  option above (physical access is the trust boundary); open points: how it is written (a file dropped on the
  BOOT/USB drive, or serial), and that a weakened setting (plain HTTP, unverified cert) is shown on the OLED and the
  card, never silent. Not started.
- ~~**Rename the "Ingest" nav item to "Upload".**~~ **Label DONE 2026-08-31** — the nav now reads
  "Upload"; nothing asserted on the old text, so no test changed. **The route rename is still
  open and is deliberately not done:** `/ingest` is referenced in `src/proxy.ts`'s matcher, the
  page, `game-grid.tsx`, several `src/lib` modules and their tests, and e2e URL assertions, and
  the `/api/ingest/*` namespace is baked into the CLI and the design docs. That is a much wider
  change and should be its own decision.
- ~~**Refuse web-UI writes to a disk that is currently MOUNTED on a device.**~~ **DONE -- 409 `mounted`, see 4h.** Requested by the
  operator 2026-09-13, while an Amiga was reading a disk he could also have edited in the
  browser. Browsing a mounted disk is fine and should stay; editing it is not.

  **Why it is worse than it sounds.** Editing an ADF in the browser writes a NEW blob with a
  new digest and repoints the disk row. A device holding the old image keeps serving the old
  bytes -- it has no idea -- so the two diverge silently, and the Amiga is reading a disk
  that no longer exists anywhere else. Worse, the version bump makes the device re-fetch and
  remount at whatever moment its long-poll returns: the disk changes UNDER a running Amiga,
  which is exactly the eject-mid-use that produced today's read errors. AmigaDOS has no
  concept of the media changing without the change line, so it is entitled to corrupt
  whatever it was doing.

  **Where the check goes:** every mutating path in `src/lib/adffs/write.ts`'s callers -- the
  file add/rename/delete routes and the drop-staging commit -- not just the UI, since the UI
  is not the only caller and a disabled button is not a guarantee. The query is already
  available: `devices.desiredSha256` matching the disk's current digest, org-scoped.

  **Offer the way out rather than only refusing:** "this disk is mounted on <device>; eject
  it to edit" with an eject button, since the operator will usually be standing next to the
  Amiga. A refusal that does not say what to do is a dead end.

- ~~**Propagate a write-protect flip to a device that already has the disk mounted.**~~ **DONE -- see 4i/4j.** Requested by
  the operator 2026-08-31, and it is part of the design's intent rather than a new feature. It
  does not work today, and the reason is specific: `PATCH /api/disks/[id]` updates only
  `disks.write_protected` — it does **not** bump `devices.desired_version`. The long-poll is
  version-gated (`version > clampedFrom` in `src/app/api/device/poll/route.ts`), so a board
  holding that disk sits in its 25 s poll and never learns the flag changed.

  **CORRECTED 2026-09-18: bumping the version IS enough.** `dc_handle_poll_body` in
  `device_client.c` already skips the fetch when the polled digest equals the mounted one and
  applies `writeProtected` in place. So a flag-only bump costs one poll, not a re-download. The
  paragraph below predates that check, and write-back's spec
  (`docs/superpowers/specs/2026-09-18-write-back-and-disk-history-design.md` §3.5) builds on
  the correction.

  **(Superseded) The fix is not simply "bump the version", and that is the part worth knowing before planning
  it.** A version bump is what tells the device its *desired disk* changed, and the device
  reconciles by fetching the image — roughly 2 MB of WFMF over TLS — and remounting. For a
  flag-only change that is an unrequested eject-and-remount of a disk nobody asked to touch,
  which is what disk-change spec §1 rule 1 forbids. So this needs a protocol answer for "same
  disk, changed flag": either a separate counter the device can act on without re-fetching, or a
  poll payload the firmware can apply to `WPROT` alone. Firmware already asserts `WPROT`; what is
  missing is a way to change it in place.

  Note the standing caveat that `disks.write_protected` is inert until write-back is designed —
  so this is only observable on hardware once the board actually honours the flag.
- ~~**Let a person edit their own titles' details — and never have a scan overwrite them.**~~
  **DONE 2026-09-03**, see 3m. The entry's own warning about the three source columns was right,
  and understated: the columns were not merely separate, they were unread — every sweep guarded
  on `metadataSource` alone.

- ~~**Show each disk's real filename, and let a human download the ADF.**~~ **DONE**, merged
  and live. `disk-row.tsx` shows both names — `disks.tosecName` and, when it differs,
  "uploaded as `entitlements.sourceFilename`" — because "the actual filename" really is two
  different columns. `GET /api/disks/[id]/adf` serves the raw 901,120-byte ADF under the
  canonical TOSEC name, scoped by the caller's org **entitlement** rather than by
  `disks.orgId`, which can drift. `e2e/adf-download.spec.ts` covers the bytes, the naming
  precedence, and that another tenant gets a 404 rather than a 403.

- ~~**A type pill in the library grid, and a type column in the list view.**~~ **DONE
  2026-09-01**, merged and live. Both surfaces show `Game` / `Demo` / `App` / `Educational` /
  `Coverdisk`, derived in `src/lib/game-kind.ts` from the TOSEC set name. The notes below are
  kept because they are what the implementation actually did, and the last one still bites:

  **The type already exists and is already imported — it is the TOSEC set name.** The seven
  Amiga `[ADF]` sets are exactly this taxonomy: `Games`, `Games - Public Domain`,
  `Demos - Various`, `Applications`, `Applications - Public Domain`, `Educational`,
  `Coverdisks`. The path is `disks.sha256` → `blobs.tosecEntryId` → `tosec_entries.setName`.
  Nothing needs to be invented or inferred, and OpenRetro's `tags` is NOT the right source —
  that is genre (`pinball, scrolling`), which is a different question and already renders.

  **Derive it once at apply time, not per render.** `listGames` is already a grouped aggregate
  over a `leftJoin`; adding a second join through `blobs` to `tosec_entries` puts a third table
  in a query that runs on every library page load. Writing a `games.kind` column inside
  `applyMatch` (`src/lib/tosec-apply.ts`) is cheaper and fits the existing authority rule —
  it is machine-authored metadata like `publisher`, so it belongs under `MACHINE_SOURCES` and
  must never overwrite a human edit.

  **Two things that will look like bugs and are not.** A game's disks can come from different
  TOSEC sets, so a game needs a stated rule for disagreement — `pickKind` uses most-common,
  unmatched disks abstain, ties break alphabetically so the value cannot change between two
  renders. And **about half of a real library has no type at all** — TOSEC recognises 45.9% of
  the operator's archive — so "unknown" is the common case: the table prints an em dash to hold
  the column's place, and the grid prints nothing at all.

  **What was NOT done as planned:** the notes above said to write a `games.kind` column at apply
  time. It is derived per request instead, in a second query beside the covers one. That needs
  no migration and no re-sweep, and works immediately for every already-matched game — the
  performance objection was about joining onto `listGames`' aggregate, which a separate query
  avoids entirely.

- **~~Typeahead search with debounce, over titles and descriptions.~~ DONE 2026-09-02 — see 3h.**
  Requested by the operator 2026-08-31. The planning notes below are kept because three of
  them shaped what shipped and one of them was wrong:

  **`games.description` exists as of the OpenRetro increment but is nearly empty**, and that is
  the first thing to check before promising description search. It is written only for blobs
  OpenRetro recognises, which on the operator's archive is 4 disks resolving to ONE game. A
  search that advertises "matches descriptions" would today be searching a single row. Either
  the TOSEC-identity matching described in §3d lands first, or the feature ships as title
  search with description as a quiet bonus.

  **What the notes got wrong:** they framed description search as the risk. It is a non-issue —
  description is matched but never advertised, costing nothing in the `or(...)`. The real risk
  was the disks join (D-5-5), which these notes never mention.

  **`sortTitle` is already normalized lowercase** and `games_org_sort_idx` is on
  `(orgId, sortTitle)`, so a prefix search is fast today with no migration. Anything better —
  infix matching, or ranking titles above descriptions — wants a trigram or tsvector index,
  which IS a migration and should be decided up front rather than bolted on when ILIKE
  `%foo%` turns out not to use the index.

  **The route must be org-scoped through `orgFilter()` like every other query here**, and it
  must not become a cross-tenant existence oracle: `/api/ingest/check` is a deliberate global
  oracle on digests (D13), but titles are not digests and there is no equivalent decision
  covering them. Scope it, and return nothing rather than a 404 that distinguishes cases.

  **Debounce belongs in the client, and the request needs cancellation, not just delay.** Without
  aborting the in-flight fetch, a fast typist gets responses out of order and the grid flickers
  back to a stale result — the classic typeahead bug, and the one most worth a test.

- **Add / edit / delete files through the browser.** ~~Create blank ADFs~~ **DONE 2026-09-03,
  see 3n** -- the button, the format writer and the bitmap all shipped; what remains is the
  file operations.

  **SPECCED AND PLANNED 2026-09-04, not yet built.**
  `docs/superpowers/specs/2026-09-04-adf-file-operations-design.md` is binding and
  `docs/superpowers/plans/2026-09-04-adf-file-operations.md` has the twelve tasks. Two operator
  rulings are recorded there: any disk is editable but an identified one warns that the edit
  drops its TOSEC identity (D-W-3), and editing a disk a device has mounted is **refused**
  rather than propagated (D-W-4), which is what keeps this increment free of any protocol
  question on hardware that has never run.

  **Read §1 of that spec before starting.** Four of the five "hard parts" listed below are
  already written, in `synthetic.ts` -- the name hash including INTL, OFS data-block headers,
  file headers, hash-chain insert and `T_LIST` extension blocks. Only the bitmap allocator is
  absent. **But xdftool rejects all four synthetic volume shapes** with
  `Bitmap Block Count Mismatch`, because `syntheticVolume()` writes no bitmap at all and our
  reader ignores bitmaps. Every fixture-based test in `src/lib/adffs` has therefore been
  validated against a disk no Amiga tool would mount, which is why repairing it is task 1.
  The PRODUCTION path is unaffected: `pnpm adffs:verify` still passes all ten checks, and the
  reader's 80.3% on the real archive comes from `archive.test.ts`, which uses real disks. Requested by the operator 2026-09-01. The reader was a hard prerequisite and
  so, now, is the bitmap: allocation has somewhere to come from.

  **What 3n already settled, so it need not be re-litigated:** blobs are immutable and an edit
  is a new blob (proven by the rename path), `disks.id` never changes, devices are repointed on
  `desired` only, authored disks are flagged and stamped outside MACHINE_SOURCES, and
  `pnpm adffs:verify` exists to check a writer against amitools rather than against ourselves.

  **What is still ahead, and none of it is in the blank-disk path:** allocation FROM the bitmap
  (3n only marks two blocks used and never frees one), hash-chain insert and -- the fiddly one
  -- relink on delete, whose hash function differs under INTL, OFS's 24-byte data-block header,
  and file extension blocks.

  **The constraint that shapes everything: `blobs` is content-addressed and immutable.** Editing
  a disk produces different bytes, therefore a different sha-256, therefore a NEW blob. There is
  no in-place edit. So an edit is really "write a new blob and repoint `disks.sha256`" — and
  that has consequences the UI must not hide:

  - **`disks.id` must still never change** (the standing rule), but `disks.sha256` now does, and
    **`devices.desiredSha256` is what a board polls on**. Repointing a mounted disk is a real
    disk change to the hardware and has to bump `desiredVersion` deliberately, not incidentally.
    Compare the write-protect-propagation entry above: same protocol question, opposite answer —
    there the flag changed and the bytes did not.
  - **The old blob may still be entitled to other tenants**, so it is never deleted on edit. The
    blob-GC rule in `src/lib/blob-gc.ts` is what decides when it becomes reclaimable.
  - **An edited or hand-built disk has NO TOSEC identity, and that is the intended outcome, not
    a failure** (operator ruling, 2026-09-01: "I create floppy disks myself and decide the
    content"). It will hash to something no DAT contains, so the sweeper will stamp
    `match_state = 'none'` — correct, and it must not be reported as a miss in any rate that is
    meant to measure preservation coverage. **The rate published on `/admin/scan` should exclude
    user-authored disks**, or it degrades every time the operator makes a disk.
  - **Therefore the write path must set `games.metadataSource` OUTSIDE `MACHINE_SOURCES`.** That
    is the existing Authority rule doing exactly the job it was built for: a value the machine
    does not recognise is treated as a human decision, so `applyMatch` will never retitle a
    hand-built disk and `mergeDuplicates` will never absorb it. Getting this wrong is not
    cosmetic — a merge DELETES the losing `games` row.
  - **`disks.writeProtected` stops being inert.** It currently has no enforcement anywhere; the
    moment editing exists it needs one, and it is per-org by design.

  **What the reader can skip and a writer cannot:**

  - **Bitmap blocks.** The reader ignores them entirely. A writer must allocate and free blocks
    and keep the bitmap and its checksum correct, or the disk corrupts on a real Amiga.
  - **Checksums on every modified block**, not just the ones whose contents changed.
  - **Hash chains on insert and delete.** This is the fiddly part: removing an entry mid-chain
    means relinking, and the hash function differs under INTL (6 of the operator's 49 readable
    disks are INTL).
  - **Both OFS and FFS write paths.** The archive is 29 OFS / 24 FFS, so neither can be skipped,
    and OFS additionally maintains a 24-byte header on every data block.

  **Start with the blank ADF.** Bootblock + root block + empty bitmap is small, self-contained,
  and immediately verifiable — a blank disk this code writes should mount on a real Amiga and
  read back through the reader from increment 3. That is the honest first milestone.

  **Plan it together with "write-back and layered disks"** (disk-change spec §5). A disk edited
  in the browser is a write-back from a different source, and that entry already argues the first
  increment should record WHICH BLOCKS changed rather than a flattened result. Designing these
  separately would produce two incompatible answers to the same question.

- ~~**A read-only ADF browser**~~ (disk-change spec §5) — **DONE 2026-09-01, see 3f.** Parses
  OFS/FFS out of a stored ADF with no mounting involved; reads 49 of the operator's 61 disks
  (80.3%). Left listed because the reason it was wanted — a review queue for disks TOSEC does
  not recognise — was NOT built, and is still worth having: the reader is what makes it
  possible, since a Workbench disk TOSEC misses has a perfectly readable volume name.
- **Moving ADF→MFM encoding onto the Pico** (spec §13) if server-side encoding
  (9.6 ms/disk, ~2 MB over TLS) ever turns out not to hold up. `adfmfm` is written
  dependency-free specifically so this would be a transliteration, not a rewrite.
- **REV B RECEIVED AND MERGED 2026-09-26 (Shanshe, PR #1, `22d3556`); it is the primary PCB.**
  Checked with the new `pnpm hw:verify` and by reading the netlist:
  - **Matches the firmware:** every Pico pin (GP0-13 floppy in `floppy_io.h` order, GP18/19 I2C
    to J3 OLED and J4 NFC, GP21 buzzer, GP22 LED), every J1 floppy pin, GP14-17 unconnected.
    Inputs through U2 74LVC541A at 3.3 V; outputs through BSS138 open-drain FETs.
  - **Buzzer:** GP21 → R5 1k → Q7 gate, R6 10k pull-down, BZ1 fed from +5V, Q8 (gate tied to
    source) as the flyback diode. LED: GP22 → R4 1k → D2.
  - *(Fixed in PR #2)* J2 was inside U1's 'RF Copper Keep Out'; it now clears it by a hair.
  - *(Fixed in PR #2)* Pull-ups now on all eight host-driven lines; resistors renumbered (1k:
    R1-R9, R11; 10k: R10).
  - **Assembly BOM (the operator's side -- Shanshe only does layout and placement files; the
    operator orders and sources parts on LCSC):** U1, U2, J1, J2, J4, BZ1 are DNP (U2 is the SMD
    74LVC541A); C1, C3, D1 and the BSS138s have no LCSC number.
  - **First rev B batch ordered at JLC 2026-09-27/28 from design commit `5b25572` (before PR #3):** has all eight
    1 kΩ pull-ups (WDATA R3, WGATE R2, STEP R4, DIR R5, SIDE R1, SEL0 R8, SEL1 R7, MTR R6) and the Q8 flyback, but
    NOT R12 (22 Ω) and only the 5 mm BZ1 footprint. The operator will fit the buzzer later / in a separate order;
    the SEA-1295Y can go in with bent legs and no resistor (~120 mA, within the BSS138's rating, just louder).
    PR #3 (R12 + double 6.5/5 mm BZ1 footprint) merged 2026-09-28 (`e2eb1f5`); later orders get it.
  - **PENDING TEST ON REV B (when the batch arrives):** rerun the large HD copy (HANDOFF 3ao step 3) and check that
    no capture's `write: backlog ... ns <min>-<max>` shows a minimum below ~3,500 ns -- and read the `short <N>`
    field the same log line now carries (fw 1.5.1): it must be 0. On the rev A2 bench board
    with the A500 (no floppy-line pull-ups on either side) one capture of 28 had a 1,640 ns spike and decoded to
    nothing (3ao bench notes); rev B's WDATA pull-up should remove it. Also re-check the A500 bus reads idle-high.
  - **Buzzer change requested from Shanshe (2026-09-26):** BZ1 → magnetic passive 5 V S&S SEA-1295Y-0520-42Ω-38P6.5
    (LCSC C2687681; Ø12×9.6 mm, pins Ø0.6 mm at 6.5 mm) with a 22 Ω in series from +5 V (Gotek style). The TDK piezo
    would only click once: nothing discharges a piezo behind a low-side switch. See wifi-floppy/hardware/SOURCING.md.
    Also found: Nano-Tek's speaker diode D1 is in SERIES and reversed (K on SPK-, A on Q1 collector) -- its speaker
    should be silent as drawn; it was meant as a flyback across the speaker.
  - GP20 (optional NFC reset) is not wired; ERC has 54 symbol-library warnings and the known
    VSYS/GND Pico-symbol quirks; parity reports DNP flags that differ between schematic and board.
- *(History)* **Rev B respin is OUTSOURCED (operator, 2026-09-25).** A contractor, Shanshe, is making it and
  will return a COMPLETE KiCad project. When it arrives, fold it into `wifi-floppy/hardware/`
  (replacing, not merging by hand), then run `pnpm hw:verify` and check it carries what rev B owes:
  the LED series resistor, 1k pull-ups on the floppy lines (4c), PIM726 for U1 (the PSRAM part),
  ideally the Amiga-reset wire (3al-a), and **I2C connectors for the OLED AND the NFC reader**
  (operator, 2026-09-25): two 4-pin headers (3V3/GND/SDA/SCL) on GP18/GP19, or Qwiic/STEMMA-QT
  style JST-SH sockets, so both plug in instead of sharing flying leads -- a loose lead cost most
  of the NFC bench session. 3V3 only (the modules pull SDA/SCL up to their own VCC; RP2350 pins
  are not 5 V tolerant). **Pin plan, final (operator 2026-09-26, Shanshe building to it):**
  **GP20 (pin 26) = NFC reader reset (RSTPDN), optional; NFC IRQ is NOT wired** (the reader runs fully
  polled over I2C, proven on the bench). **GP21 (pin 27) = Gotek-style buzzer**: a PASSIVE buzzer (firmware
  drives the frequency: step clicks and tones; PWM slice 2B) switched low-side by an N-MOSFET (AO3400/2N7002),
  ~100 R–1 k gate resistor, **10 k gate pull-down** (silent through boot), buzzer fed from 5 V (VSYS/VBUS) not
  3V3, flyback diode if magnetic, a solder jumper/2-pin header to silence it. GP26/27/28 stay free (the only
  ADC pins, for rail sensing); GP14-17 unusable (antenna keepout). Firmware support for the buzzer comes later.
  Diff the netlist against rev A2's, don't eyeball it.

- **SHIPPED: weekly on Sundays, BLOB_GC_DELETE=1.** **Blob garbage collection** **RULING 2026-10-08 (operator):** BUILD IT as a WEEKLY job. — reclaiming blobs whose last referencing disk is gone. Needs
  cross-org reference counting and deletion from Vercel Blob as well as Postgres. Deferred at
  the operator's direction during the super-admin design; the admin cascade delete deliberately
  never touches `blobs`, because they are shared across organizations.
- **Proof of possession at ingest** **RULING 2026-10-08 (operator):** DEFERRED for now. (encoder spec / disk-change spec §6) — required
  *before* opening registration beyond invite-only, not before shipping the device image
  endpoint as it stands today.

---

## Open questions the operator still owns

From `INTEGRATION.md`, plus one from me. Three of the four are now answered by plan 3a;
`INTEGRATION.md` itself carries the same resolutions inline.

1. **Which disk is mounted. ANSWERED.** `devices` carries a desired state
   (`desired_sha256`, `desired_game_id`, `desired_disk_no`, `desired_version`), not a job.
   The device long-polls `GET /api/device/poll?since=<version>` and fetches the bytes
   itself from `GET /api/device/image/<sha256>` once the version has moved. See
   `2026-08-29-device-plane-disk-change-design.md` §2–4.
2. **Write-back.** Still open. Unimplemented both sides. `WPROT` is asserted,
   `http_post_track()` is a stub, `psram_image_next_dirty()` exists but nothing calls it.
   `disks.write_protected` exists now and rides the poll payload, but it is inert until
   write-back itself is designed. The disk-change spec §5 records a layered-disk approach
   (base blob + diff layers, so dedupe and history survive writing) as the leading idea,
   not yet committed to.
3. **Disk identity.** Unchanged — webadf keys everything by SHA-256, as already decided,
   and plan 3a's protocol confirms it: `desired_sha256` and `GET /api/device/image/<sha256>`
   both key on it directly.
4. **(Mine) SETTLED.** `requireDevice` throws a `DeviceAuthError`; `deviceAuthResponse` in
   `src/lib/device-auth.ts` converts that into the `401` a device-facing route returns, via
   `const r = deviceAuthResponse(e); if (r) return r; throw e;`. Reconciled in plan 3a's
   first task (commit `02e2b4a`), before any of the three device endpoints was written, so
   the `catch (e) { return e }` → 500 failure mode never shipped.

---

## Things that will bite you if you don't know them

Learned the hard way; several cost real debugging time.

- **The two-hook organization bootstrap in `src/lib/auth.ts` is load-bearing and was got
  wrong twice.** `signUpEmail` wraps its whole handler in `runWithTransaction`, which sets
  an AsyncLocalStorage flag **regardless** of the drizzle adapter's `transaction: false`.
  So `user.create.after` is *queued* and flushed after the handler — meaning
  `session.create.before` runs **first**, and its self-heal is what actually creates the
  organization on essentially every sign-up. Do not reorder or "simplify" those hooks.
- **`drizzle.config.ts` must keep `schemaFilter: ['public','auth']`.** Without it,
  drizzle-kit silently skips a schema. (`db:push` itself was removed 2026-10-15, 3bp: use
  `db:generate` + `db:migrate`.)
- **`getDb()` must stay a plain lazy `let`, never a JS `Proxy`.** A Proxy breaks
  better-auth's adapter introspection and hangs with no error.
- **Vitest cannot render async Server Components.** Pure logic → Vitest; pages and flows
  → Playwright.
- **`isBoot` is not guaranteed.** `groupDisks` marks disk 1 as boot; a set with disks 2
  and 3 and no disk 1 gets none. **7 games in the live database currently have zero boot
  disks.** Never assume one exists — fall back to the lowest `diskNo`.
- **No toast in this app was visible until 2026-08-31.** `src/components/ui/sonner.tsx` existed
  but no layout rendered `<Toaster/>`, so every `toast()` call in nine components — mount, eject,
  pair, write-protect, invite issue/revoke, user delete, scan and DAT upload — displayed nothing.
  Every failure path reported silence, including in the super-admin plane that shipped to
  production that morning. Fixed by rendering `<Toaster/>` in the root layout.

  **There is still no `next-themes` ThemeProvider anywhere, and that was NOT harmless — this
  note used to say it was.** `sonner.tsx`'s `useTheme()` fell back to `"system"`, sonner
  resolved that against `prefers-color-scheme`, and on a dark-mode machine it applied its own
  rule `[data-sonner-theme='dark'] [data-description] { color: hsl(0,0%,91%) }`. That colour is
  **hard-coded, not read from a custom property**, so none of the `--normal-*` overrides could
  reach it — while the background *is* tokenised and stayed white, because `.dark` is never
  applied to `<html>`. Result: #e8e8e8 description text on a white toast, **1.23:1**, with the
  title unaffected at 15:1. So every admin toast showed a readable headline over an invisible
  explanation, and all of them pass a `description`. **Fixed 2026-09-01** by pinning
  `theme="light"` (this app has exactly one theme; following the OS was the defect) and stating
  the description colour from `--muted`. `next-themes` remains a dependency with no provider and
  now no meaningful consumer.
- **A presigned URL is a live credential.** Never log it, never put it in the DOM.
- **dnd-kit's default collision detection resolves a drop from the DRAGGED ELEMENT's rectangle,
  not the pointer** — and in this app that is wrong. A library card is ~178x200 and a rail row is
  ~198x31, so one card overlaps three or four rows at once and `rectIntersection` picks the one
  with the greatest overlap, which is routinely NOT the row under the cursor. A title landed in
  the collection above or below the one being aimed at, with nothing on screen explaining why.
  `collectionCollisionDetection` in `collection-provider.tsx` uses `pointerWithin` instead (with
  a `rectIntersection` fallback for the no-pointer case, e.g. a keyboard sensor). **The rail's
  drop highlight reads dnd-kit's own `isOver`, deliberately** — computing it independently from
  pointer position or bounding boxes could disagree with the collision detection and would be
  worse than no highlight, because it would point confidently at the wrong row.
  `e2e/collections.spec.ts` asserts the highlighted row IS the row that receives the title;
  that pairing is the test, not the highlight's existence. Reported by the operator as "hard to
  spot which collection you are actually hitting" — the aiming was the bug, the missing
  highlight only hid it.
- **The logo is three shapes and one drawing, kept in two places by hand.**
  `src/components/shell/logo.tsx` is the mark; `src/app/icon.svg` is the same drawing with the
  slot and the label's ruled lines removed and the keyline at 7 instead of 6, because a
  sub-pixel outline is the first thing a browser tab throws away. There is no build step
  generating one from the other and there does not need to be — but **change one and change the
  other**. `favicon.ico` carries six frames (16-256) each rendered at its NATIVE size rather than
  downscaled from one raster, because a LANCZOS downscale turns that keyline to mush.
  **The keyline is painted OUTSIDE the silhouette** (`paintOrder="stroke"`), which is what lets
  one artwork sit on the dark header and a white card with no reversed variant; a plain stroke
  would straddle the path and eat 3 units into the body. Its colour is `--grad-4` (#c8cfd3), NOT
  `--on-dark` — at #eef3f6 it read as white and glared — and the same value drives the label
  plate, so the mark has one light value, not two. Colours are literal, never `var(--…)`: the
  same drawing renders inside `icon.svg`, where the app's custom properties do not exist.
- **A page with no `glass-card` puts shadcn's defaults straight onto the gradient, and they are
  invisible there.** `--foreground` is `#252525` because shadcn assumes a white page;
  `bg-page-gradient`'s top stop is `--grad-top` `#1b2534`. That pairing measures **1.01:1**. It
  shipped on `/sign-in` and `/sign-up`, the only two pages in the app with no shell, and looked
  like a *partial* problem only because the gradient lightens downward — the lower fields
  drifted into legible territory, so it also changed with window height. Fixed 2026-09-01 with
  an `(auth)` layout that centres a `--glass-strong` panel. **`e2e/contrast.spec.ts` now
  measures the composited pixels** on both pages and on a toast; extend it rather than trusting
  a review, because in both defects the offending colour came from a stylesheet no file in this
  repo names.
- **`--accent-amber` (`#f5822e`) is fill-only** and fails WCAG AA as text. Amber text is
  `--amber-text` (`#a8560f`).
- **Next 16:** `params`/`searchParams`/`cookies()`/`headers()` are Promises.
  `PageProps`/`RouteContext` are ambient — never import them. The guard is `src/proxy.ts`
  exporting `proxy`, nodejs-only. `cacheComponents` stays off.
- **shadcn v4 is Base UI, not Radix.** Any Radix-era snippet is wrong here.
- **Pushing `master` DOES deploy to production. Assume every push ships.** Confirmed
  repeatedly on 2026-09-02 and 2026-09-03: each push to `master` produced a `Production`
  deployment that was Ready in 30-40 s. Ask before pushing anything you are not ready to
  publish.

  **The history below is kept because the headline used to say the opposite**, and a reader
  who skims headlines would have got exactly the wrong answer. Until 2026-08-30 the Vercel
  project's Production Branch was **`feat/foundation-library`**, taken from the GitHub repo's
  default branch when the project was created. This file said "merged to `master`, in
  production" for three plans running, which read as though merging shipped. It did not.
  Discovered immediately after merging plan 3b: both pushes produced `target: null` builds
  while `webadf.vercel.app` still served the previous day's.
  - **To ship after a merge today:** promote the master build explicitly —
    `npx vercel promote <the master deployment url>`, or `npx vercel --prod`. Plan 3b was
    shipped this way (`dpl_B6PcDSRqyWhs2VybYK35CRcf3vWk`).
  - **FIXED 2026-08-30 by the operator.** Production Branch is now `master`, so a push to
    `master` deploys to production normally and no promote step is needed. Verified by two
    builds of the same commit `bb9533a`: Preview at 15:17 before the change, Production at
    15:42 after it. The paragraph above is kept because it explains three plans' worth of
    "merged to `master`, in production" that never actually reached production.
  - If it ever needs setting again it is a **dashboard** change — project `webadf` →
    Settings → Git → Production Branch. **Not settable through the API:**
    `PATCH /v9/projects` rejects `productionBranch`, `gitRepository` and `link` alike as
    unknown properties, and the only other route is re-linking the repo, which risks the
    GitHub connection.
  - **Verify with `npx vercel inspect webadf.vercel.app`** and read `target` and `created`.
    `vercel ls`'s Environment column makes a preview-only push easy to skim past.

---

## Two sessions running e2e will kill each other's dev server

**Operator's reading, 2026-09-25:** the "intermittent cross-spec interference" logged in 3aj/3ak
was most likely this environment rather than the code: a VS Code `rg` process eating memory, and
processes from other chats being killed by pattern (`pkill -f`, since forbidden). Do not open a
bisect for it. If a full run on port 3100, with a dev server you started and logged yourself,
still fails a spec that passes alone, THEN it is real.

**AND A MECHANISM, measured the same day: separate ports do NOT isolate two runs.** There is one
database. Every run's `globalTeardown` (and per-spec cleanup) deletes ALL `@example.test` users,
so it deletes the other run's users mid-test: 307s to /sign-in, HTML from JSON routes, sign-ups
that never reach /library. Two of my subagents on 3100 and 3200 hit exactly this; a lone run
straight after was 362/362. **Run e2e one at a time across every session and chat.** The real
fix is a Neon branch for the suite (3aj's note).

`playwright.config.ts` takes `PORT` (and hands `BASE_URL`/`BETTER_AUTH_URL` to the server it
spawns), so two chats can run the suite at once -- **but only if they pick different ports.**
Twice on 2026-09-21 a full run died mid-suite with `ECONNREFUSED`: the dev server was gone, with
no crash trace, no stack, and no memory pressure (RSS was sampled through a whole run and sat at
1.3-1.9 GB). That is what a killed process looks like, not a crashed one -- the other session had
been told to use the same port and its own teardown swept the listener away. The tell is that the
failures are `ECONNREFUSED`/`ERR_CONNECTION_REFUSED` rather than assertion failures, and that
everything before the death passed.

**Agree the port before starting**, and if in doubt take an unusual one (4100 rather than 4000).
Re-running the affected spec alone on a free port is enough to tell a killed server from a real
regression: the same file that failed 3 tests went 9/9.

## The e2e suite leaves live invite codes behind

`e2e/admin-invites.spec.ts` issues real invite codes, and `cleanupSeeded` does **not** remove
them — it tracks shas, games, disks and devices, not invites. Six live codes were left after
the 2026-08-31 runs and were deleted by hand (unconsumed rows only; a consumed row is the
record that an account exists). **Check `select count(*) from invites where consumed_at is null
and expires_at > now()` after any run of that spec** — a live code is a working registration
credential for seven days, and registration being invite-only (D13) is what bounds the ingest
oracle recorded under "Known accepted risks".

Worth fixing properly by having `cleanupSeeded` track issued invite codes the way it tracks
everything else.

## The live database's catalog was emptied on 2026-08-31

`games` and `disks` are **0 rows**. This was not a bug in shipped code: plan 5 of the
super-admin plan prescribes a mutation proof that removes the `org_id` predicate from the
cascade's `games` delete, to confirm a test catches an unscoped delete. Run against the live
database — which is what every e2e in this repo uses — that mutation is a literal
`DELETE FROM games`, and it cascaded to `disks` via `disks.game_id`. The test caught it, which
was the point; the rows are gone, which was not.

**What survived:** all 826 `blobs`, all 902 `entitlements`, every `devices` row, and every
account including the operator's. So the uploaded ADF bytes are still in Vercel Blob and every
organization's claim on them is intact — what was lost is the catalog *metadata* (titles, disk
numbering, boot flags), which would have to be re-ingested. The operator had confirmed
beforehand that they had no data they needed in the system.

**The lesson, for the next destructive mutation proof:** a mutation that drops a tenant
predicate is not scoped by the test that runs it. Point the run at a scratch database, or accept
in advance that it empties the table for everyone. This repo has no such database today — every
e2e runs against live Neon — so "accept in advance" is currently the only option, and it should
be an explicit decision each time rather than a side effect of following a plan step.

### 4l. THE TIME MACHINE: BROWSE ANY VERSION, PUT ONE BACK — 2026-09-21 (write-back piece 3)

**What the operator can now do.** Every disk page has a **History panel**: each version, what
changed in it as files (added / changed / removed, with a sector count), who or what made it (an
edit, a board's write-back with the device's name, a rewind), newest first, the newest 20 with a
"show all". Two controls per row: **Browse** opens `/disks/[id]/files?version=<seq>` — the whole
file tree of that version, read-only, with a banner saying which version is on screen and every
edit control disabled — and **Restore**, which puts that version's image back.

**Restore ADDS a version; it never rewinds in place** (spec D2, "history only grows"). The target
version's image is materialised and recorded on top of the CURRENT head as a new version with
`source: 'rewind'` and `rewindOf: <seq>`, so everything between the target and the head is still
there afterwards and can itself be restored. Restoring the head, or a version whose bytes already
equal the head, records nothing and answers "nothing moved" rather than inventing a version that
never happened -- `recordVersion` already returns null for identical bytes, and `restore.ts`
honours that instead of treating it as an error.

`restore.ts` deliberately copies `applyDiskEdit`'s shape (`src/lib/disk-write.ts`), because the
rules are the same ones and only the source of the new bytes differs: entitlement-scoped lookup
(a disk outside the org's entitlements answers 404, never 403), `findHolder` **before any read or
write** so a mounted disk is refused 409 with the same wording the eject flow uses,
`recordVersion` as the sole writer, `StaleHeadError` -> 409 conflict, and `repointLateMounts` for
a board that asked for the disk between the holder check and the commit.

**The defect the review caught was a cost, not a bug.** The first history loader called
`materialise()` once per version, so a disk with N versions did O(N²) blob reads -- 45 reads for a
9-version disk, and it grows with every write the Amiga makes. It now walks the chain once,
carrying the previous raw image forward: a snapshot costs one read, a delta costs one read and an
`applyDelta`. Same 9-version disk: **9 reads**. There is a regression test that asserts the read
count, not just the output, because the output was never wrong -- only the bill was.

**THE WHOLE-BRANCH REVIEW EARNED ITS KEEP AGAIN** (it is the only pass that has ever caught a
Critical on this project, and this is the fourth time). Three findings, all real, all fixed in
`c496fc5`:

- **Critical: the files page caught one of three throw classes.** `loadHistory` throws
  `HistoryError` for a broken chain, `DeltaError` for a payload that will not decode, and a plain
  `Error` from `diskStore.read` for a blob that is missing or unreachable. The page caught the
  first and rethrew the rest -- and there is no `error.tsx` anywhere under `src/app`, so ONE
  transient blob read failure on ONE old version replaced the entire page (tree, toolbar, volume
  header, chrome) with Next's default error page, for a disk whose current bytes are perfectly
  fine. Those reads are `useCache: false`, one per version, so the odds rose with history length.
  The SDD ledger had "no test triggers DeltaError" logged as a cosmetic minor; it was pointing
  straight at this. Note the shape of the mistake: Task 2 defined the throw contract, Task 5 wrote
  the catch, and each per-task review saw only its own half.
- **Important: the history walk was unbounded.** It read and parsed EVERY version to render a
  panel that shows 20 rows. History grows by one version per Amiga save, so the cost rose forever
  with the operator's own use of the board, on the disk page's primary route. Now the newest 25
  get real file-level changes and everything older renders the sector count already in its
  metadata row, at no I/O at all; the walk starts at the nearest snapshot, which `nextKind` keeps
  within MAX_CHAIN_DEPTH. **110 versions: 90 reads instead of 111, and the bound does not move
  again.** The page also sets `maxDuration = 60`, which every other byte-touching handler already
  did.
- **Important: restore's holder check ran up to 65 sequential reads before its record.** A board
  that mounted inside that window opens a write session, and `closeSession` deliberately lets an
  already-open session outlive a version bump (§4g), so `repointLateMounts` would not have stopped
  the Amiga's save landing on top of the rewind -- while the person who clicked Restore was told
  it worked. Checked again immediately before recording. NOT fixed by moving `materialise` after
  the check: that would read a disk's bytes before refusing it, against D-W-4.

**And the full suite caught something no reviewer did.** `mobile.spec.ts`'s press-and-hold drag
started failing on this branch: the History panel made the files page taller than a phone
viewport (1332px against 844), so the page now SCROLLS -- and dnd-kit auto-scrolls a container
whenever a drag's pointer sits in its top or bottom quarter. Mid-drag the page scrolled 488 -> 314
and the drop zone slid 174px out from under a finger that, being scripted from coordinates
measured beforehand, could not chase it. Proved rather than assumed: master's `src` passes the
same test, the branch's fails at both 30 s and 180 s, with no page error and no failed request.
**A person gets that auto-scroll on purpose** -- it is how you drag a file to a folder that is
off-screen -- so the product is right and the test's assumption ("this page does not scroll") is
what stopped being true. The test now puts both rows mid-viewport first. **If you make this page
taller again, that test is the thing that will tell you.**

**Gates:** 903 unit tests green, production build clean, full Playwright suite green on port 4000
(the port is configurable now, so two sessions can run e2e at once). `e2e/time-machine.spec.ts`
covers the list, read-only browsing, restore, the mounted refusal and a foreign tenant's 404 --
and **each was proved non-vacuous by breaking the code it covers**: with restore's `recordVersion`
short-circuited the restore test fails on the content that should have come back, and with the
`findHolder` refusal removed the mounted test gets 200 where it demands 409. The restore test
carries an explicit 120 s budget (a describe block, not a global change): it signs up, creates a
disk, uploads twice, restores, then downloads the ~880 KB ADF from the live database, measured at
~70 s, which is past Playwright's 30 s default for reasons that are not the code's fault.

**Known and accepted, from the SDD ledger** (the review re-examined each and agreed, except where
noted above): `diff.ts` sorts with `localeCompare` and no pinned
locale; no test triggers `DeltaError` or a bare blob-read failure inside `materialise` (both
answer 503/500 by argument, not by coverage); and the panel's proactive mounted banner is only
computed when the head bytes read OK, so a mounted disk whose head blob is unreadable shows
Restore enabled -- the server still refuses it and the panel then says so, making the cost one
wasted click. `?version=0` on a never-edited disk 404s, and no link in the product produces that
URL. **Also still true and not this branch's doing:** `pnpm lint` reports 5 errors, all in files
this branch never touches (`devices/page.tsx`, `games/[id]/page.tsx`, `(app)/layout.tsx`,
`pair-button.tsx`, `live-refresh.tsx`) -- they arrived with the live-state work in §3ag and are
identical on master.

### 4k. THE BOARD KEEPS ITS CONNECTION OPEN — 2026-09-21

**Measured first, twice.** Every request the board made was its own TLS connection: ~1.25 s each,
of which DNS was ~0 ms (cached) and the handshake was everything. Session tickets were tried
first and looked like they barely helped (1302 ms "full" vs 1215-1253 ms "ticket offered") --
**that measurement was wrong, and the review caught it**: only
`MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_EPHEMERAL_ENABLED` is defined in this build, so the
client's pre-shared-key writer is compiled out, mbedTLS 3.6 defaults client NewSessionTicket
handling to off, and the SDK's altcp_tls swallows `MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET`
anyway. `mbedtls_ssl_set_session()` returns 0 regardless, so the log said "ticket offered" while
running a full handshake: the comparison was full vs full. The ticket code is gone.

**What shipped instead: keep-alive.** `tls_close()` hands a connection back rather than closing
it, and the next `tls_connect()` to the same host and port reuses it. **After: one handshake in
three minutes of polling, with the 2 MB image fetch and the status report riding the connection
the poll opened** (before: one per request).

**The whole difficulty is knowing when a connection is safe to keep**, and two review rounds went
into it:
- `transport.h` gained **`abandon()`** — the thing `close()` could not say. Every non-clean exit
  from `dc_attempt` (connect failure, a write that stalled after a partial request, a read error
  or timeout, a malformed response) abandons. Without it, `tls_close()` could not tell "the
  response finished" from "we gave up while it was still coming", and a kept socket would have
  made **every later response belong to the previous request, permanently** -- it never
  self-heals, because each exchange then finds a complete stale response already waiting.
- A response being **complete is not the same as being framed**. `http.c` declares
  `body_complete` at end-of-headers for a close-delimited response, so the keep now also requires
  explicit framing (Content-Length, chunked, or a bodyless status) and no `Connection: close` and
  no bytes seen after completion. `Transfer-Encoding: gzip, chunked` is matched by token, not by
  prefix. A 1xx resets the parser instead of being taken for the response.
- **The retry is deliberately narrow.** A kept connection can die while idle with nothing to say
  so, so `dc_exchange` retries once -- but only when the connection was reused AND not one byte
  arrived, and never for `/api/device/register`, whose pairing code is single-use (a resend would
  turn a lost response into a terminal `invalid_or_used_code`). A request the server has begun
  answering is never resent.
- **Idle connections are released, not just refused.** `tls_idle_expired()` is the single
  comparison behind both `tls_can_reuse()`'s refusal and `tls_release_if_unreusable()`, which
  core1 calls once per pass of each waiting loop. An earlier version guarded "before a sleep of
  10 s or more" and missed every busy-wait -- notably the uploader's, which backs off to 60 s in
  50 ms naps. The connection is also released on every way out of the loop (DC_HALTED, a rejected
  pairing code, and the portal catch-all), where it used to be held across an AP episode with
  ~32 KB of mbedTLS buffers.

**Gates:** host suite 22 binaries green (device_client 220 checks, http 185, uploader 144),
device build clean, measured on hardware as above. `transport_tls.c` and `main.c` are excluded
from the host build by name, so the idle release and the loop wiring rest on the argument and the
measurement, not on a test.

**Next, if uploads still feel slow:** the remaining per-request cost is one round trip, not a
handshake. What has NOT been measured is a burst of track uploads over a reused connection --
that needs an Amiga write.

### 4j. A WRITE-PROTECT FLIP ON THE MOUNTED DISK IS ANNOUNCED AS A DISK CHANGE — 2026-09-20

**Branch `feat/wp-reinsert`.** AmigaDOS reads a disk's write-protect state only when it believes
a disk was inserted — a real floppy's tab sliding while it sits in the drive changes nothing
until it is re-inserted. The board can flip WPROT live (the server bumps it for a flag-only
change, or the uploader forces it, §4i), so a flip on the SAME mounted disk now has to be told
to the Amiga the way an insert is: `/CHNG` asserted until the next STEP, same as
`dskchg_image_inserted()`'s normal path (`src/reinsert.c/.h`, `src/dskchg.c`, `src/main.c`).

**Verified on hardware TWICE — the second time on this exact build, with the board's log
running** (2026-09-20, Install disk, one boot, no reset between steps):

    218.1-219.4  write: trk 80/19/80 applied      -- t1.txt, disk writable
    243.6        close: 6610d5958801
    254.4        wprot: changed on the mounted disk -- announcing a disk change
    254.4        reinsert: /CHNG asserted until the next step (write-protect changed)
    254-295      (t2.txt attempted here -- NOTHING captured: the Amiga refused it itself)
    295.1        wprot: changed ... announcing a disk change   -- writable again
    314.0-316.3  write: trk 80/20/19/80 applied   -- t3.txt
    330.2        close: 3d16e0ac320d

The server's history gained exactly those two versions (9: `6610d5958801`, 10: `3d16e0ac320d`),
and xdftool reads `t1.txt` and `t3.txt` in the head image with no `t2.txt`: the refused write
created nothing, anywhere. Both announcements fired in the same millisecond as the flag change
(the Amiga was idle), so the 15 s forced path below was never needed and logged nothing.

**Review found the first cut's idle window could be defeated, and its "may we announce" gate
could starve; both are fixed here:**
- The idle window before announcing (`REINSERT_IDLE_MS`, 3 s) used to key off
  `g_write_last_ms`, stamped only when a capture was *applied*. A rejected capture — torn, a bad
  checksum, the wrong track, an overflow — left it stale, so the gate could pass immediately
  after the Amiga had just finished writing: exactly the case the window exists to avoid. A new
  `g_wgate_last_ms` is now stamped in the WGATE ISR on both edges (a volatile store only, no
  logging — it is an ISR), and the window is measured against the later of the two timestamps.
- The gate itself could starve: `dskchg_motor_on()` only changes when the Amiga next selects
  DF0, and a powered-off Amiga leaves WGATE reading asserted forever. A pending request now
  carries a deadline (`g_reinsert_raised_ms`, `REINSERT_FORCE_MS` = 15 s): past it, the board
  announces anyway — a step clearing `/CHNG` early is recoverable, since the next flip re-raises
  it — and logs one `WF_WARN` saying it was forced, so a request that never fires is never
  silent.
- The gate is now a pure function, `reinsert_may_announce()` (`src/reinsert.h/.c`), taking every
  input — `now`, when the request was raised, motor state, WGATE state, the last-activity
  timestamp — as a parameter and returning the decision plus whether it was the forced case.
  `main.c`'s core0 loop keeps only the volatile reads and the `dskchg_image_inserted()` call.
  Host-tested (`test/test_reinsert.c`): idle-and-quiet announces; motor on waits; WGATE asserted
  waits; inside the idle window of a write (applied OR merely attempted) waits; past the 15 s
  deadline announces forced; and unsigned time wraparound is handled with the same
  `(int32_t)(now - x) >= 0` idiom `uploader.c` uses, not treated as a special case.
- `reinsert_on_wprot()` (`reinsert.c`) no longer lets an empty disk id (the poll omitting
  `diskId`) overwrite the remembered one — it kept the "never claim an empty id is the same
  disk" rule for the CURRENT pass, but used to still stomp the stored id with `""`, so the next
  poll that DID carry the real id looked like a different disk and swallowed the flip it should
  have announced. Three-pass test added: id, empty, id + flip → announces.
- Two minor items from the same review: the read-then-clear of `g_reinsert_req` in `main.c` is
  not atomic against a concurrent set from core1, and a comment at the clear site now says why
  that is harmless (core1 always stores the new WPROT pad state before setting the flag, so
  whichever announcement fires still conveys the newest state); and `dskchg.c`'s `st` is now
  `volatile` (written by the STEP ISR, polled from the main loop — safe today only because there
  is no LTO).

**Known, not yet exercised on hardware:** `up_forces_wprot()` (`src/uploader.h`) — a `409
write_protected` answer, or a parked uploader — also forces WPROT true, and clearing it forces
WPROT back, so both edges now go through this same announce path. Defensible (the Amiga has to
be told either way), but it has only been exercised host-side so far, and an application holding
an open file on the volume when it fires can see "You MUST replace volume ...".

### 4i. THE AMIGA'S WRITES REACH THE SERVER — 2026-09-19 (write-back piece 2b)

**Verified on hardware** (board WifiFloppy1, rev A2, the Workbench 3.1 disk the operator marked
writable). Plan `docs/superpowers/plans/2026-09-19-write-back-piece-2b-firmware-upload.md`.
`WF_WRITE_BACK`, `WF_WRITE_CAPTURE` and `WRITE_BACK_IMPLEMENTED` are gone: write-back is on in the
normal build. Gate: host suite green, vitest 853, device build clean with the new code confirmed
linked (`nm`), full Playwright suite on the branch before merge.

**What the board does now** (src/uploader.c, pure and host-tested; main.c wires it):
- Each dirty track goes up as `POST /api/device/write?...&session=<per-boot token>&seq=<n>`, one
  request at a time on core1. **Every attempt spends a seq** (a lost response must never make the
  next track reuse a seq the server already staged: it would be answered `duplicate` and
  dropped). The close sends the last seq attempted; a lost last upload converges through `409
  incomplete`.
- 3 s after the last applied write the board hashes all 160 decoded tracks (src/sha256.c) and
  closes; on 200 it adopts the digest (no re-fetch). A write landing mid-hash postpones the close.
- While writes are pending the uploader runs **instead of** the 25 s long poll, and
  `dc_set_hold` stops a swap or eject from releasing the disk (D7).
- A status report owed after a mount-version change goes out before any upload, and counts only
  on a 2xx: the server decides `not_mounted`/`behind` from the mountedVersion it last heard.
- `409 mismatch` / `write_protected`: the server's image wins (dirty tracks discarded, forced
  re-fetch even of the same digest). `not_mounted` / `behind` / 404 / 400 / 422: **parked** —
  hold released, WPROT forced until the mount changes. Offline and 5xx: back off (1 s doubling,
  60 s cap) and keep holding.
- The OLED pencil became a cloud on writable disks: plain = synced, up-arrow = unsent writes,
  struck = unsent and the server unreachable. Read-only keeps the padlock.
- `mfm_decode_track` is now called from both cores; `mfm_decode_track_r` takes caller-owned
  scratch (the final review found the shared static buffer could splice sectors with valid
  checksums across cores).

**Hardware results (operator-confirmed, server checked with xdftool, not the app's reader):**
| test | result |
|---|---|
| `echo >DF0:wb2b.txt` | uploads trk 69, 80 (~1.6 s each), close; `disk_versions` 0 original + 1 amiga (4 sectors); xdftool reads the file |
| board restart | re-fetched the post-write image; after Ctrl-A-A `type` printed the file |
| write then eject within 3 s (D7) | 3 uploads + close at 436.1 s, EJECT at 439.0 s; server image has both files |
| board blocked on the UniFi, then write | 4 failed attempts (DNS), backoff 1.1→9 s; unblocked → seq 5, 6, close; server image has the file |

**Measured:** TLS handshake ~1.1 s per request (every request was a new connection then; see 4k),
so ~1.6 s per track and ~2.7 s for the close including the 160-track hash. Write-to-synced split
by what core1 was doing: **5.7 s** when it was free, **12.3 s** when the write landed inside a 25 s
long poll. Offline recovery: attempts every ~7 s (DNS), backoff 1.1 → 2.2 → 4.5 → 9.0 s, and ~11 s
from the block lifting to the save being on the server. After four saves the server held 0
`original` + 3 `amiga` deltas (4, 5 and 4 sectors), with xdftool reading `wb2b.txt`, `wb2b-2.txt`
and `wb2b-3.txt` in the head image.

**Found on the bench and fixed (6bb5454):** a write landing during the long poll waited for it
(6 s) **and the cloud read plain meanwhile** — up_sync was only recomputed on core1. core0 now
shows the up-arrow whenever the active slot has dirty tracks.

**Still open:**
- **Upload latency behind a long poll**: a write that lands mid-poll waits up to ~25 s before the
  first upload (the cloud is honest about it now). A shorter server hold, or an early return,
  would fix it.
- ~~**One connection per request**~~ **FIXED 2026-09-21 — see 4k.** Keep-alive: one handshake per
  three minutes of polling instead of one per request. What has still never been measured is a
  burst of track uploads over a reused connection; that needs an Amiga write.
- The **struck cloud** was not seen by the operator during the offline test (they looked before
  the first failed attempt); the dc hold path was not exercised on hardware either (polls are
  suppressed while pending, so the eject was only seen after the close). Both are host-tested.
- ~~**Acceptance 4 (restore): built and merged 2026-09-21 (4l), never driven on hardware.**~~
  **PASSED ON HARDWARE 2026-09-22.** The operator ran all six steps and every one behaved as
  written: Restore was refused while the board held the disk, it succeeded after an eject, and
  after a re-insert the Amiga showed the earlier content. The live database agrees. On disk
  `cf490572…`, v11 is the Amiga write (18:54 UTC) and v12 is `source='rewind', rewind_of=10`
  (18:55), whose `image_sha256` is byte-identical to v10's (`3d16e0ac…`). v11 was kept (D2). The
  board then reported `mounted_sha256 = 3d16e0ac…` with desired = mounted = 81. The refusal in
  step 3 is the operator's report only, because a 409 leaves no row. The
  panel has no distinct "parked" state.
- Two vitest failures appeared once in the worktree before a crash and did not recur (853/853).
- Deferred minors from the reviews (none blocking): the ~50 ms `wifi_rssi()` radio query during
  waits; a failed owed status report sent twice in one pass; the dead-token log undercounts
  sent-but-unclosed tracks; torn-read retries without delay; a parked slot's dirty flags are not
  cleared after replacement; stale comments in uploader.h/.c and main.c; `PENCIL_W`/test wording;
  `http_build_head` duplicates `http_build_request`'s header pattern.

~~**Next: piece 3, the time-machine UI**~~ **DONE 2026-09-21 — see 4l.** History panel, Browse
and Restore are merged and live. ~~**What is left is hardware acceptance 4**~~ **PASSED ON
HARDWARE 2026-09-22** (see the acceptance-4 bullet above for the rows that confirm it). The
Amiga reads the restored content after a re-insert, so the board side of restore
(`findHolder` refusing, then the board picking up the rewound image) has now run on real
hardware, not only in e2e and unit tests.

### 4h. A MOUNTED DISK IS CHANGED ONLY FROM THE AMIGA; THE FILES-EDIT FLAKE WAS A TIMEOUT — 2026-09-19

**Merged (`682f127`) and live.** Gate on the merged tree: 853 vitest, tsc and build clean,
**276/276 Playwright** (48.5 min, no flakes).

**The rename lock settles 4g's open decision.** The operator's rule, verbatim: "if a volume is
mounted, it cannot be modified by the server. If modifications should happen, these must come
from the (mounted) Amiga side of things." Renames (`PATCH /api/disks/[id]/volume-name`) are now
refused like file edits: 409 `{error:'mounted', reason}` for a disk any device in the org has
mounted or desires, from the one `findHolder` (`src/lib/disk-holder.ts`); the library card shows
the field disabled with the reason (wording from `src/lib/mount-wording.ts`, client-safe). The
write-protect flag is a setting and still applies live; title/metadata edits do not touch the
disk. Spec §3.5 records it.
- **The race it had to close:** a board can start wanting the disk after the refusal check and
  before the edit is recorded. `repointLateMounts` moves exactly those boards onto the new head;
  it never runs when the edit changed nothing, was refused, or hit a conflict.

**`e2e/disk-files-edit.spec.ts` flaked about one run in three, and it was the test, not the
product.** Its post-edit tree assertions used Playwright's default 5 s. Each UI edit is two
sequential round trips to the live DB from a dev machine: the edit route (median ~2.2 s, max
4.4 s) and then the `router.refresh()` re-render (median ~1.1 s, max 1.9 s). Click-to-refresh-
complete had a median of ~3.4 s and a tail of 4.95 s over 77 traced edits. **75 of 75 completed
refreshes carried the edited tree; 0 stale.** The failures were refreshes still streaming when
the 5 s expired. The earlier note's "20 ms refresh with the old tree" was time-to-headers, with
the body never delivered. Delaying every edit by 2 s (a `page.route` hold) failed 5/5 UI-edit
tests unfixed and 0/7 fixed. It failed 3 of 5 runs on the commit before piece 2a, so 2a did not
cause it. Fix: `AFTER_EDIT = { timeout: 15_000 }` on those assertions (the same 15 s that
`mobile.spec.ts` and `disk-drag-drop.spec.ts` already use); 5/5 solo runs green since.
**If this spec fails again, read the trace's RSC refresh first:** `receive -1` means a cut
stream (latency), a completed body without the edit would be a real staleness bug.

### 4g. THE SERVER SIDE OF WRITE-BACK — 2026-09-18 (write-back piece 2a)

**Merged and live; not yet exercised by a board.** Plan
`docs/superpowers/plans/2026-09-18-write-back-piece-2a-server.md`, spec §3 of
`docs/superpowers/specs/2026-09-18-write-back-and-disk-history-design.md`. Migrations 0015 and
0016 are applied (`db:push`, 2026-09-18). Gate: 850 vitest, build clean, **275/275 Playwright**
(47.8 min, no flakes).

**What exists:**
- `disk_versions`, `disk_write_sessions`, `disk_write_tracks` (`src/db/schema/disk-history.ts`).
- `src/lib/disk-history/version.ts` (pure: `overlayTracks`, `planNextVersion`) and
  `store.ts`: **`recordVersion` is the only writer of a new disk image.** Browser edits
  (`applyDiskEdit`) and renames (`volume-name`) now go through it, so every browser edit
  already makes history in production.
- `recordVersion` refuses a **stale head** (`StaleHeadError`: the history's last image is not
  `disks.sha256`, or a concurrent writer took the same seq). Edit routes answer 409
  `{error:'edit_failed', reason:'conflict'}`, volume-name 409 `{error:'conflict'}`.
- `src/lib/device-write.ts` behind `POST /api/device/write` and `/api/device/write/close`.
- Live write-protect: `PATCH /api/disks/[id]` bumps `desiredVersion` for every device that
  desires the disk.
- TOSEC `authored_none` treats any `disk_versions` image with `seq > 0` as decided.
- e2e: `reclaimDeltaBlobs` (e2e/device-helpers.ts) runs before every disk delete; both blob GCs
  and `releaseEntitlements` treat anything `disk_versions` names as referenced.

**The device protocol plan 2b must implement — it differs from the spec text in four places:**
1. **`session=<token>` on upload and close** (1-64 chars `[A-Za-z0-9_-]`), random per session,
   kept until close resolves. A new token at the same mount discards the old session's tracks.
   *Why:* a reboot does not bump `desiredVersion`, so without it the rebooted board's seq 1..N
   were swallowed as duplicates.
2. **A session's `mount` is fixed from open to close.** Keep sending the mount the session
   opened under even after the poll reports a bumped version for the same disk (live WP,
   another board's close). Only opening a session needs the current version.
3. **Write-protect is decided at open.** An open session keeps accepting tracks; only a new
   session is refused `write_protected`.
4. **Close answers:** 200 `{sha256}` (adopt it, no re-fetch); 200 `{sha256, unchanged:true}`;
   409 `mismatch` (the server's image won; take the bumped poll and re-download — do not
   re-close); 409 `conflict` (the session is KEPT; retry with backoff, cap it); 409
   `incomplete` (`seq` ≠ the session's last seq — the session is kept; re-upload its tracks);
   409 `not_mounted`. Opening a session (the first upload of a token) can also answer 409
   `{error:'not_mounted', reason:'behind'}` (see below). A nothing-staged close with a digest
   that differs from the head now
   answers `mismatch`, so a lost 409 cannot turn into a silent 200.
   Close overlays the staged tracks onto the session's **base** image (the head when it
   opened), so the digest matches the board's; it is then recorded on top of whatever the
   head is now — **last writer wins, the other write stays in history.**

**Operator decision, SETTLED 2026-09-19 (see 4h):** renames of a mounted disk are refused, so a
browser rename can no longer be superseded by an Amiga save. Last writer wins still governs two
boards.

**The four items parked at the final review — settled 2026-09-19:**
- **FIXED (e8f817f):** a session opened while the board had not yet acknowledged a same-disk
  bump took the new head as its base, not the image the board holds. Opening is now refused
  with **409 `{error:'not_mounted', reason:'behind'}`** while `desiredDiskId = disk and
  desiredVersion > mountedVersion`; an already open session still continues and closes.
  Write-protect is checked first (turning it on bumps the board as well, and the flag is the
  real reason). **Plan 2b: on `behind`, take the bumped poll and re-download, like
  `not_mounted`.**
- **FIXED (e8f817f):** a close retried after a crash between `recordVersion` and its device
  batch recorded nothing the second time and so never bumped the other boards. The other-board
  bump is now keyed on `desiredSha256 <> head`, run on every close: a retry repairs them, and a
  close that changed nothing bumps nobody.
- **Firmware requirement for 2b, not fixable server-side:** an old boot's upload still being
  processed when the new boot's first upload lands discards the new token's session (random
  tokens have no order). It surfaces as a close `mismatch` (the server image wins, the board
  re-downloads), never silently. Accepted as force majeure; a boot counter in the token would
  let the server order them if it ever matters.
- **Firmware requirement for 2b:** a status report in flight can overwrite the `mountedSha256`
  a close just set. The rename lock is not weakened (`findHolder` also matches
  `desiredSha256`, which the close sets); the board only reads as unconverged until its next
  report. **Keep one request in flight across the uploader and the status reporter.**

**`db:push` re-emits constraints every time, harmlessly.** It drops and re-adds the composite
PKs on `entitlements`, `collection_games`, `demozoo_dismissals`, `demozoo_suggestions`, and the
`disk_write_tracks` → `disk_write_sessions` FK (its generated name exceeds Postgres's 63 chars
and is stored truncated). Verified intact after both pushes, rows unchanged. Giving that FK an
explicit short name would stop one of them.

**`e2e/disk-files-edit.spec.ts` flaked during the build.** Root-caused and fixed 2026-09-19: a
5 s timeout against two live round trips, not a race and not stale data. See 4h.

### 4f. THE BOARD APPLIES WRITES — 2026-09-18 (write-back piece 1)

**Verified on hardware**, rev A2 board, `-DWF_WRITE_BACK=ON`, Workbench 3.1 marked writable
on the server and then remounted (the flag is read at mount until piece 2).
- `echo "written by the amiga" >SYS:wb-test`, then `type`: correct.
- **After a Ctrl-Amiga-Amiga reset**, which discards AmigaDOS's own buffers: still correct,
  so the file came back from the board's copy.
- A `Copy SYS:Utilities RAM:u ALL` / `Delete` / `Copy back` round trip, then a reset:
  `dir SYS:Utilities` complete.

Operator-confirmed. **32 track writes over 14 distinct tracks, every one applied, 0 rejected,
0 partial, 0 overflowed, 0 apply failures.** Apply time (verdict + encode + PSRAM store) was
2.4–5.7 ms. Two `record(s) dropped` lines, both outside the write window (reboot read bursts).

**What exists** (spec `docs/superpowers/specs/2026-09-18-write-back-and-disk-history-design.md`
§2; plan `docs/superpowers/plans/2026-09-18-write-back-piece-1-board-applies-writes.md`):
- `mfm_encode_track()`: a C port of `src/lib/adfmfm`, byte-identical to the golden tracks.
- `write_back.c`: the verdict applies only a whole, clean track on the disk that was mounted
  when WGATE asserted (spec D5). The apply re-encodes it and stores it DIRTY in the active slot.
- `track_cache_invalidate()`: SRAM copies are keyed on (track, token), and a write changes
  neither, so without this the old bytes would keep being served. A test asserts that failure.
- `main.c`: wired behind `WF_WRITE_BACK`, with a boot banner and `write: trk N applied in U us`.
  **`write_track`/`write_token` are snapshotted once per capture.** The whole-branch review
  found the ISR could rewrite them mid-block when the next track's write began, which would
  have stored track N's data under track N+1's number. All three per-task reviews had passed it.
- `write_back.c` was missing from CMake's source list in the plan; Task 3 added it.

**Still NOT done:** writes are lost at eject and power-off, because nothing goes upstream.
That is spec piece 2 (upload, sessions, server history, live write-protect, the cloud icon),
followed by piece 3 (the time-machine UI). The normal build is unchanged, and WPROT is always
asserted there.

**Log capture misses the first ~12 s of boot** on `picotool load -x` + `cat`, twice today, so
the banner and `pio claims:` lines have never been read. Worth a look before piece 2's bench
work.

### 4e. A SECOND DRIVE WORKS: THE BUS IS GATED ON SEL0 — 2026-09-18

**Verified on hardware** (`0ece072`), rev A2 board, real external DF1 on an A500-class machine:
Workbench 3.1 boots from DF0, a DOS floppy in DF1 shows its real name (Sysinfo), and `dir df0:`
and `dir df1:` both list. Over 10,684 log lines: **2,063 DF0 steps followed, 250 DF1 steps
ignored, 0 TRACK-MISS, 0 records dropped, 0 errors.** Operator-confirmed.

**Why it was needed, measured first on the ungated firmware (same day, same drive):** every DF1
disk-change click moved DF0's head one cylinder (30 -> 79 in two minutes); DF1's 80-step
recalibrate on insert walked it back to 0; and the floppy came up as `DF1:????`, because the
board's flux was on the shared RDATA line while DF1 was selected.

**What changed.** The design is the one §4d's research sketched:
* **Outputs.** `status_gate` (pio1) owns INDEX, CHNG, WPROT, RDY and TRK0 and drives them only
  while SEL0 is asserted, with a ~33 ns loop. `bus_out_set()` is the only writer: one shadow word
  under a hardware spinlock, because it is written from the DMA IRQ, the STEP ISR, dskchg and
  core1's poll loop. **`gpio_put()` on those pads now does NOTHING, silently**, so `test/run.sh`
  fails on one (mutation-checked). `flux_out` pulses RDATA only while SEL0 is asserted, with
  every path still exactly 8 cycles; the stream keeps turning while deselected.
* **Inputs.** `step_dir` samples SEL0 with DIR at STEP's fall (`bus_step_decode`); another
  drive's steps are counted (`sel0: ignored N step(s)`), not acted on. `sel_mtr` (pio1) latches
  MTR on SEL0's falling edge like a real drive, replacing the MTR edge interrupt. WGATE is
  captured only with SEL0 asserted, read at interrupt time, which is enough because the Amiga
  holds the select for the whole ~200 ms write. **That last one is a write-back prerequisite:**
  without it a DF1 write would be applied to DF0's image.
* **Pure half:** `bus_gate.c`, 45 host checks.

**The radio is on pio2, not a free block.** `pio_claim_free_sm_and_add_program_for_gpio_range`
searches pio2 FIRST (it counts down), so CYW43 has always sat beside `step_dir`. The old
comment claiming otherwise was wrong. pio1 is now the gate's: `status_gate` 6 + `sel_mtr` 12 +
sniffer 13 = **31 of 32 instructions** in a sniffer build. There is no room for another program
there. A boot line, `pio claims: pio0=.. pio1=.. pio2=..`, records the real assignment, **but it
has not been read yet:** the capture attached 12 s late and missed it. Read it on the next boot.

**PIO budget after DF1 Task 9 (supersedes the pio1 figure above):** `flux_in` and the sniffer moved to
pio2 (sniffer on IRQ1; `step_dir` keeps IRQ0). pio0 = flux_out 7 + drive_id 15 = 22/32; pio1 = status_gate 6 +
sel_mtr 12 = 18/32; pio2 = flux_in 7 + step_dir + radio 6 (+ sniffer 13 = 30/32 in a `WF_BUS_SNIFF` build).
The `pio claims:` line now prints after the radio is up and should read `pio0=3 pio1=3 pio2=7` (`pio2=f` with
the sniffer); a WARN line says so if the radio lands anywhere but pio2.

**The sniffer changed** (`-DWF_BUS_SNIFF=ON`, not yet run): it is on pio1, samples GP0..13
without WDATA/RDATA, and logs `a` as a plain GPIO mask. It also counts any status output
asserted while SEL0 is released (`sniff: N sample(s) ...`, as an ERR). That is the direct
electrical check of the gate; the DF1 test above is the functional one.

**`f55d415` is now verified too:** a clean WB boot, and at Amiga power-ON (not off, as §4d
predicted) one `write: WGATE pulse, 33 intervals, not a write` line in place of an empty decode.

**Known limits:**
* A read pulse already under way when SEL0 releases runs out its 750 ns.
* SIDE is deliberately not gated: the Amiga sets it before selecting, so a latch would miss it.
* The board is DF0 only. Every program takes the select pin as a parameter, so becoming DF1
  on a big-box machine is small. Nobody has asked for it.
* Every other DF1 click reads outward when checked late but was latched inward at the edge. The
  Amiga may change DIR in the same CIA write as STEP for DF1. Those steps are ignored now, so it
  no longer matters to us.

### 4d. AN AMIGA WRITE IS CAPTURED WHOLE — 2026-09-15

**The capture path works on real hardware.** Rev A2 board, 1 kΩ to +5 V on WGATE, WDATA and
MTR, `-DWF_WRITE_CAPTURE=ON`, Workbench 3.1 marked writable on the server, `echo hello
>SYS:t5` in a Shell. Three tracks written (80, 69, 80), every one: **`sec 0x7ff ALL bad 0`**,
track number matching the head at WGATE assert. Ring backlog peaked at 711 of 4,096 words,
service-loop gap 3 ms or less. Writes are still decoded, logged and DISCARDED --
`WRITE_BACK_IMPLEMENTED` is 0 and nothing reaches PSRAM or the server. `6c1395f`.

Four defects stood between the first WGATE and that line, and none of them could be seen
before a real Amiga wrote:

1. **WDATA's pad was never initialised** (`95ce393`). An RP2350 pad is isolated from reset
   until `gpio_set_function()` clears ISO, and PIO reads it as 0. It looked exactly like the
   floating WGATE line, and a pull-up did not change it -- 0 V across the resistor, both
   legs high, was the reading that separated them. See §4c's follow-up.
2. **The drive-ID shifter made the Amiga ignore DF0.** With MTR finally pulled up, motor-on
   edges arrive, the ID phase runs, and Kickstart **does** read DF0's ID at power-on (the
   file's comment said DF0 ignores it): 33 selects in ~141 µs, each held 1-4 µs, then 34 for
   DF1. The GPIO ISR caught **0 of 33** and missed the 3 µs motor-on pulse too. The Amiga
   then never selected DF0 again and asked for "DF0: in any drive", while polling DF1 -- the
   board drives RDY without looking at SEL, so it answers DF1's ID too. A/B on the same
   board and Amiga: shifter skipped, SEL0 2,128 edges, Workbench boots. **`WF_DRIVE_ID` now
   defaults OFF.** Doing it properly needs something as fast as the select (PIO, or a level
   held through the whole read), and the board should stop driving its outputs for
   selects that are not its own.
3. **`mfm_decode_track` searched for sync on byte boundaries.** A capture begins at whatever
   edge came first, so the Amiga's bit grid lands at any of eight offsets. Two captures of
   the same track, histograms ten intervals apart in 48,850, decoded 10 sectors and 0. The
   existing "mid-track" test rotated by whole bytes, which is exactly the case that passes.
   Sync is now found at every bit and each sector realigned from its own.
4. **It demanded 1,084 bytes after a sync; a sector has 1,080** (the extra 4 are the NEXT
   sector's preamble). A write is gap first (~13,264 bits) then eleven sectors, ending at bit
   108,980 of a 108,992-bit capture -- so the last sector was never tried, every time.
   Carried over from the byte-aligned version. Found by logging where decoded sectors sit.

Each of 2-4 has a host test that failed first with the board's own signature (0x000,
0x01f/0x3ff). 1,989 host checks. A false "track says 69, head is on 70" also went: the
track is now sampled when WGATE asserts, not when the decode is logged.

**Instruments that paid for themselves tonight, all still in:** per-write lines for sector
positions, ring backlog, loop gap and the interval histogram (`write: first id..`,
`write: backlog..`); an `id:` line per motor-on counting SEL0 edges the ISR saw. The first
write line was being truncated at `WF_LOG_MSG` (88) and hid `OVERFLOWED` -- now shortened.

**Capture tip:** start the log reader in the same command as `picotool load`. Attaching
~25 s late let the Amiga's polling fill the 64-slot ring and drop the `wprot`/`MOUNT` lines.

**Sustained write, same night (23:45):** `AddBuffers DF0: 200`, then `Copy SYS:Utilities RAM:u
ALL`, `Delete SYS:Utilities ALL`, `Copy RAM:u SYS:Utilities ALL` -- a round trip that needs no
free space on a full disk, and writes nothing the server keeps. **31 WGATE assertions over
55 s, 31 captures, every one `0x7ff ALL bad 0`**, no wrong-track warnings, no overflows, 15
distinct tracks (0-5, 69, 80 six times, 154-159). Backlog peaked at 668/4,096, loop gap 3 ms.
0 log records dropped in the write window (the two drops were at Amiga power-off and during
the boot reads, both minutes earlier). No error on the Amiga either -- AddBuffers kept
AmigaDOS from re-reading blocks the board had discarded.

**Harmless noise to know about:** at Amiga power-off WGATE (pulled up to the Amiga's own
+5 V) falls, the capture arms, and the log shows the 400 ms timeout plus an empty
`write: trk N 0 iv` decode. Skipping zero-interval captures would silence it.

**Follow-ups taken 2026-09-16 (flashed and verified 2026-09-18, see §4e):** the drive-ID shifter is
deleted outright (operator agreed: nothing measured needs an ID answer, and a broken one
behind a flag invites being switched back on), and a capture of fewer than 2,176 intervals
-- less than one sector can hold -- logs `write: WGATE pulse, N intervals, not a write`
instead of an empty decode. Host suite green, normal and capture builds clean. **To verify:**
flash normal firmware, power-cycle the Amiga, expect a clean Workbench boot with 0
TRACK-MISS and, at power-off, the one-line pulse message.

**Still not done:** a write reaching the image (history model undesigned); a full-disk
write (a format); **SEL-gated outputs -- DONE 2026-09-18, §4e. Originally REQUIRED, operator 2026-09-16:** a second drive
(external DF1 on A500/600/1200, or a second internal drive on big-box machines) is optional
but must work, and today the board drives all six shared open-collector outputs regardless
of which drive is selected. An interrupt cannot gate them (selects last microseconds), so
this is PIO work that changes pin ownership; design before building.

  **Research for that design, 2026-09-16 (nothing built, nothing approved):**
  * **Measured, from the 2026-09-15 no-ID sniffer boot:** 2,672 SEL0 selects after the ID
    read -- median **56 us**, 95% under 100 us, minimum 5 us. The Amiga reads CHNG/WPROT/
    TRK0/RDY inside those windows, so outputs must follow SEL0 in PIO time, not ISR time.
  * **Inputs need gating as much as outputs.** The board counts STEP, follows MTR/SIDE and
    captures WGATE whoever is selected. With a real DF1, the Amiga's DF1 disk-change stepping
    would move DF0's cylinder, and a DF1 write would be captured -- and once write-back
    exists, APPLIED -- as a DF0 write. So this is a prerequisite for write-back, not polish.
    All 1,838 STEP falls in that boot came with SEL0 asserted, so qualifying STEP on SEL0 at
    the falling edge loses nothing real.
  * **Pin facts:** outputs are GP0 INDEX, GP1 CHNG, GP10 WPROT, GP11 RDATA (pio0 `flux_out`
    side-set), GP12 RDY, GP13 TRK0; GPIO high = bus asserted. Releasing by output-disable is
    too slow (pad pull-down into a BSS138 gate is ~ms), so gating must drive the pin low.
    INDEX and TRK0 are written by the CPU from the DMA IRQ and the STEP ISR today.
  * **Direction under consideration:** a PIO status-gate machine owning INDEX/CHNG/WPROT/
    RDY/TRK0, fed a shadow value by the CPU and forcing them released while SEL0 is high;
    `flux_out` checking SEL0 per bit cell with both paths still 8 cycles; `step_dir`
    sampling SEL0 with DIR; MTR latched on SEL0's falling edge like a real drive; WGATE
    captures only while selected. Verify by extending the sniffer to the output pins
    ("nothing asserted while SEL0 is released") and, if a second drive is available, by
    real DF1 traffic with DF0 mounted.

### 4c. THE READ ERROR WAS A MISREAD STEP DIRECTION — FIXED 2026-09-14

**Cause, measured.** The Amiga drives DIR only for a window around each STEP pulse:
low ~150 µs before STEP falls, released ~25-40 µs after it. The GPIO ISR read DIR with
`gpio_get()` when the ISR *ran*, not when the edge happened, so any interrupt latency past
~30 µs read an inward step as outward. Each misread left `cur_cyl` two cylinders behind the
Amiga, which was then served valid MFM for the wrong cylinder. On 2026-09-14 the Amiga
asked for cylinder 72 (track 145, block 1598) three times and got cylinder 70 each time,
with a misread in each of the three seeks.

| evidence | |
|---|---|
| one-step reversals mid-seek | present in all 9 earlier captures, both builds |
| inward seek WITH a reversal -> Amiga re-homes | 44 of 59 (75%) |
| clean inward seek -> Amiga re-homes | 10 of 102 (10%) |
| read-only build (write capture compiled out) | same error, same block |

**Fix: `step_dir` in `floppy.pio`**, on pio2, latches DIR within two PIO cycles (~13 ns)
of STEP falling and pushes one word per pulse; `step_pio_isr` drains it. STEP and DIR are no
longer GPIO interrupts. Measured on the same disk and workload afterwards: Workbench 3.1
boots, `dir df0: all` completes with **no read error**, **0 reversals in 2,283 steps**,
**0 of 46** inward seeks followed by a re-home. `DIR-LATE` traces and the periodic
`step: N pulses; an interrupt-time DIR read would have been wrong on M` line count the
misreads the old read would have made in the same run: **20 of 2,291**, every one on an
inward step.

**Two instrumentation facts that cost time and will again:**
* The console prints **milliseconds**; records hold microseconds. "SIDE edges <1 ms apart"
  meant "same millisecond", which hid the structure until a µs field was added.
* The SDK's GPIO IRQ handler dispatches pending edges in **ascending pin order**
  (SEL0=2, DIR=5, STEP=6, SIDE=9), and each callback reads the pin's *current* level. Log
  order inside one millisecond is pin order, not time order.

**Why 4b called step tracking exact:** it was measured on a 70-step seek *outward*, and
outward steps never misread (DIR idles high, which is outwards). Check which case a
measurement covered before calling a mechanism ruled out.

**SIDE: MEASURED, UNDERSTOOD, AND DELIBERATELY LEFT ALONE (2026-09-14).** Captured with
`-DWF_BUS_SNIFF=1`, a PIO logic analyser on all eight inputs (`bus_sniff` in `floppy.pio`)
that logs every change in exact order -- the GPIO ISR cannot, see the pin-order note above.
Boot plus `dir df0: all`: 17,213 bus changes, 0 dropped, 0 FIFO overflows.

What the Amiga does on every selection: one write asserts SEL0 with the SIDE (and DIR) it
wants; it holds them for the whole selection; then it releases SIDE, then DIR, then SEL0, in
separate writes microseconds apart. A track read is one long selection (~224 ms, one
revolution). Idle polls and each step are selections under 0.1 ms.

| | |
|---|---|
| long selections (reads) with SIDE constant from select to release | **183 of 183** |
| stream restarts landing inside a read | **0** |
| reads starting with the wrong side streaming (3 ms grace) | **0 of 196** |
| short selections where SIDE moves inside the hold | 144, all step sequences <0.1 ms |

The firmware reacts to every SIDE edge, including the release writes and edges while
deselected, so it restarts the stream after most selections -- but never during a read, and
both runs read clean. **That is churn, not a fault, so it was not changed:** last night's
SIDE change broke mounting for reasons never pinned down, and there is no failure here for a
new one to fix. If an index-sensitive loader or write support ever needs the stream left
alone, the model is: honour SIDE only while SEL0 is asserted, and ignore the release writes
before the deselect. The sniffer data is enough to test that rule offline first.

**FOUND ON THE WAY, AND IT BLOCKS WRITE SUPPORT: WGATE and WDATA read LOW (asserted) in
every sample with the Amiga on**, write-protect asserted and nothing writing. A line that
never moves produces no edges, which is consistent with 4b never capturing a real write.
Unconfirmed hypothesis: the Amiga's WGATE/WDATA outputs are open-drain and rely on the
drive's pull-ups, and this board has no resistors at all (see `bom.csv`) -- the '541's CMOS
inputs are high-impedance, so a released line sits low. Measure first: J1 pin 22 (WDATA)
and pin 24 (WGATE) to ground with the Amiga on; ~0 V supports it, ~5 V does not. The fix, if
it holds, is hardware -- a pull-up on the J1 side of U2 (the '541 inputs are 5 V tolerant);
the RP2350's internal pulls are on the wrong side of the buffer.

**NEXT BOARD REVISION: floppy-line pull-ups -- THE RESISTOR TEST CONFIRMED THE CAUSE
(2026-09-15), operator decision 2026-09-14.** Rev B as routed has no resistors at all; the
table below goes on the next PCB.

*Result, rev A2 board, `WF_BUS_SNIFF` capture, Amiga powered on with no disk and left idle:*
with 1 kΩ from J1 pin 24 to +5 V fitted, **WGATE read high in 339 of 339 samples over 61 s,
with 0 edges** once the power-on storm (the first ~20 µs, one dropped-sample flag) had passed.
Before the resistor it read low in every sample. So WGATE was floating, not driven low.
In the same window, **WDATA read low in 339 of 339 with 0 edges, and so did MTR (J1 pin 16)**.
A released MTR is high (motor off), and an idle Amiga with no disk never held the motor on
for a full minute from power-on, so both look like the same floating-line signature WGATE had.
SEL0, SEL1, DIR and STEP toggled normally (183, 68, 76 and 46 edges) and SIDE sat high:
those are driven. MTR reading "always on" is also why reads never noticed it.
Capture: 360 records from power-on at 748.7 s to 811.8 s.

*Follow-up, same board, 2026-09-15 evening, 1 kΩ to +5 V on pins 24, 22 and 16:*
**MTR is confirmed floating** -- high in 858 of 861 samples over 100 s from power-on, low
only for a ~ms pulse 4.2 s in (the Amiga's boot probe). **WDATA was NOT a floating line: it
was a firmware bug** (`95ce393`). It still read low in every sample with its resistor fitted,
and the meter read 0 V across the resistor -- both legs at +5 V. `PIN_WDATA` was missing from
main.c's input init loop because only PIO reads it, and an RP2350 pad stays isolated from
reset until `gpio_set_function()` clears ISO; PIO reads an isolated pad as 0 whatever the
pin carries. With the pad initialised, from an Amiga power-on: **WDATA, WGATE and SIDE high
in 1051 of 1051 samples over 86 s, 0 edges; MTR high in 1048, 2 edges**; 0 records dropped,
0 dropped-sample flags. So `flux_in` could never have seen a write edge -- a second reason 4b
never captured a real write, alongside the floating WGATE. **Whether WDATA needs a pull-up is
now UNMEASURED:** the bug hid its idle state, and the resistor was already fitted when the
bug was fixed. Removing that one resistor and re-running the capture would settle it.

*The test:* Amiga off, 1 kΩ from J1 pin 24 (WGATE) to +5 V (J2 pin 1); Amiga on, read WGATE
from a `WF_BUS_SNIFF` capture. Reads high when idle -> the line was floating and the table
below goes on the board. Still low -> something drives it low; rethink before routing
anything.

*The reference designs, read from their own schematics 2026-09-20:*

- **OpenFlops** (github.com/SukkoPera/OpenFlops, V1 and V2rc3, identical floppy nets): 15
  resistors `PU1`-`PU15`, **1 kΩ to +5 V, one per Shugart line, both directions**, always
  fitted, no jumper. FlashFloppy configures every bus input as floating (`src/floppy.c:
  GPI_bus GPI_floating`), so those resistors are the only termination.
- **Nano-Tek** (github.com/stefanskotte/Nano-Tek, the operator's own Gotek-class board:
  STM32F105 + 74LCX07, FlashFloppy, OpenFlops-derived) fits **six 1 kΩ pull-ups and no more**,
  and its sheet says why: *"1K pull-ups on host-driven inputs"* — R6 SEL0 (10), R11 DIR (18),
  R7 STEP (20), R8 WDATA (22), R9 WGATE (24), R10 SIDE (32). Nothing on the drive-side outputs
  (INDEX, TRK0, WPROT, RDATA, RDY, CHNG): its 74LCX07 is open-drain and the Amiga pulls those
  up itself. **Pins 15/16 are unconnected** — a Gotek-class board drives RDY from the select
  line and never reads MTR, which is why it needs no resistor there and we do.
- **FlashFloppy's wiki** documents **1 kΩ from pin 16 (MTR) to +5 V** as a hardware mod: the
  same pin and value as our fix, arrived at independently.
- **Why the split exists:** the Amiga's outputs TO the drive (MTR, WGATE, DIR, STEP, SIDE,
  SEL, WDATA) leave an open-collector stage with no pull-up on the motherboard, while the
  lines the Amiga READS (RDY, TRK0, WPROT, CHNG, INDEX) are pulled up on the motherboard.
  That is exactly the split measured here — the host-driven lines floated, the drive-side ones
  never needed anything. Blog-grade (two Amiga-facing emulator builds), not schematic-verified,
  but it matches the measurement.
- **The value:** 5.25"/8" drives used 150-330 Ω; modern practice for short cables into CMOS
  receivers is 1 kΩ, where both boards above sit. At 1 kΩ/5 V that is 5 mA per line, ~40 mA
  worst case for the Amiga's drivers to sink. Nothing suggests 1 kΩ is too strong or too weak.
- Their inputs go straight to the MCU (OpenFlops) or through an open-drain 74LCX07 (Nano-Tek);
  ours pass through the 74LVC541A, whose inputs are 5 V tolerant, so 5 V pull-ups on the J1
  side are safe. **The '541 is push-pull, not open-drain**, so every line it buffers must stay
  an input on our side — a pull-up and a driven output would fight.

Full research, with sources and what is schematic-verified versus forum/blog-grade:
`docs/decisions/2026-09-20-floppy-bus-pullups.md`.

**DECIDED 2026-09-20 (operator): copy Nano-Tek verbatim — its six 1 kΩ pull-ups to +5 V on the
host-driven inputs — plus MTR, which only we read.** The operator confirmed all six of Nano-Tek's
are needed on that board. Nano-Tek's rail is **+5 V** (its pull-up column sits under the +5 V
symbol; the +3V3 nearby is the 74LCX07's supply, labelled "Open Drain Buffers to 5V TTL"), so
"verbatim" and OpenFlops agree on both value and rail. The one thing NOT copied is the buffer:
theirs is open-drain (74LCX07), ours is push-pull (74LVC541A), so every pulled-up line must stay
an input on our side — a pull-up and a driven output would fight.

**All 1 kΩ to +5 V. Fit the host-driven seven; leave the drive-side six off (footprints optional).**

| lines | J1 pins | fit? | why |
|---|---|---|---|
| WGATE | 24 | **required** | confirmed floating 2026-09-15; write support depends on it. Nano-Tek and OpenFlops both fit it |
| MTR | 16 | **required** | confirmed floating 2026-09-15; reads low (motor on) permanently without one. FlashFloppy documents this exact mod; Nano-Tek does not use the pin at all |
| WDATA | 22 | **fit** | both references fit it and write support depends on the line -- but OUR need is still unmeasured: what looked like floating was the pad bug fixed in `95ce393`, and the resistor was already on when it was fixed. Removing that one resistor and re-running the capture would settle it |
| DIR, STEP, SIDE | 18, 20, 32 | **fit** | host-driven, same as Nano-Tek's six; they toggle and read fine today without, so this is insurance, not a fix |
| SEL0 (SEL1 optional) | 10 (12) | **fit SEL0** | host-driven; OpenFlops and Nano-Tek pull up only the select line in use |
| INDEX, TRK0, WPROT, RDATA, RDY, CHNG | 8, 26, 28, 30, 34, 2 | **pads, unpopulated** | the Amiga pulls these up on its own motherboard, our side drives them through FETs, and Nano-Tek ships without them. OpenFlops fits them (it pulls up everything); keep the footprints in case a long cable ever argues for termination or a faster RDATA edge |

The activity LED's missing series resistor (backlog, "activity LED on GP22") belongs in
the same respin.

### 4b. The write path on real hardware, and a read error still unexplained — 2026-09-13

> **Superseded by 4c:** the read error is solved. "STEP tracking is exact" and ruled-out
> diagnosis 2 below were measured on an outward seek only, and are wrong for inward ones.

**WRITE CAPTURE EXISTS AND IS UNPROVEN.** `-DWF_WRITE_CAPTURE=1` builds an image that
releases WPROT so the Amiga will write; the flux is captured, decoded and logged, then
DISCARDED. Deliberately not done by flipping `WRITE_BACK_IMPLEMENTED`, which still means
"a write reaches the image" and is still 0. **No write has ever been captured**: every
WGATE assertion seen so far has been a bus-wide edge storm at a single timestamp -- the
Amiga powering on or off -- and never a real one.

**WPROT has three gates and now says which is closed.** No disk, the server's
`writeProtected` flag, or the firmware's own willingness. A write test produced nothing at
all and diagnosing it meant inferring a pin's state from the absence of an event, so the
state is now logged on every change with the reason. The first line it printed answered the
question immediately.

**A flip of `writeProtected` does NOT reach a device that already holds the disk** -- the
backlog entry on that is real and was hit in practice. Eject, flip, re-mount.

**AN UNEXPLAINED READ ERROR, and four wrong diagnoses worth recording so they are not
repeated.** An Amiga reading Workbench 3.1 intermittently reports "read error on block N"
(1598, 1617) and recovers on retry. What the board's own record says, across every session:

  * `TRACK-MISS` after a mount: **zero**, always. Every track asked for was present.
  * Every serve is **101,344 bits** -- the full `TRACK_BITS`, never short.
  * `STEP` tracking is exact: a 70-step seek moved `cur_cyl` 69 -> 0 with no dropped pulses.

Ruled out, each after being proposed with confidence and then killed by the data:
  1. *SIDE bounce restarting the flux stream.* Real (3,725 edges <1 ms apart) and fixed --
     the loop now SAMPLES the SIDE level rather than chasing its edges, which is correct
     regardless -- but the log it was measured on had **2,091 dropped records**, and the
     error persisted afterwards.
  2. *Dropped STEP pulses causing cylinder drift.* Measured: zero drops.
  3. *STEP bursts random-walking `cur_cyl`.* Real and worth fixing (16 edges in one
     millisecond with 7 direction reversals) but occurred **once**, in a session without
     the error.
  4. *A corrupt disk image.* The image is byte-intact, but see below.

**The one real finding, and it came from an independent tool.** `xdftool` refuses the
operator's Workbench 3.1 image outright: `L/PPaint/Animations/PPaint.anim` lists 64 data
blocks for a declared 24,576 bytes (48). Our own reader walked 163 files and called the
volume healthy, because it only warned when a file had FEWER bytes than claimed and
silently truncated the opposite case. Fixed and tested. **Whether that damage is what the
Amiga trips on is NOT established** -- the failing block is a directory block and the file
is elsewhere.

**IT FOLLOWED TO A SECOND, DIFFERENT DISK** (`amiga-wb31_workbench.adf`, a different digest
and 141 of 1,760 blocks different from the first, including block 1598 itself). So it is not
that image. The two are 92% identical Workbench 3.1 disks, which is why `dir df0: all` walks
a near-identical tree and lands on the same block -- the repeated block number is a
coincidence of similar disks, not a positional fault.

**THE WHOLE SOFTWARE CHAIN IS NOW PROVEN, END TO END. The fault is after it.**

| stage | how it was verified |
|---|---|
| operator's file -> stored blob | sha256 of the local file matches the served digest exactly |
| ADF -> MFM | `pnpm adfmfm:diff`: **160/160 tracks byte-identical to Greaseweazle** |
| MFM -> PSRAM | `image_parse_end()` on arrival |
| **PSRAM at serve time** | **`-DWF_VERIFY_TRACKS=1`: 160 tracks re-read and decoded, 0 bad, 526 ms** |
| track served to the Amiga | correct track, full 101,344 bits, zero misses |
| the Amiga | fails to read it |

`WF_VERIFY_TRACKS` is the new diagnostic and is worth keeping: it re-reads every track out
of PSRAM after a mount and decodes it the way the Amiga will, requiring eleven sectors with
valid checksums. It found nothing, which is exactly its value -- it eliminated the one link
nothing else covered, since `image_loader` checks PSRAM once on arrival and nothing ever
looks again.

**Also measured: the Amiga does NOT retry.** Track 145 was served once, held for 224 ms
(one revolution), and the Amiga stepped away. So this is not a drive-level retry storm.

**What is left, and what would measure it.** Only the PIO's flux generation and the
electrical path to Paula remain unverified -- everything from the operator's file to the
words queued into the PIO TX FIFO is proven correct. The one mechanism that could corrupt a
read without corrupting our data is a **PIO TX FIFO underrun**, which would stall the flux
mid-track; counting those is the next instrument to build. Beyond that it wants a scope on
RDATA during a read of cylinder 72.

**THE PROCESS NOTE IS WORTH MORE THAN ANY OF THE ABOVE.** FIVE diagnoses were offered with
confidence and all five died: SIDE bounce, dropped STEP pulses, STEP bursts, a corrupt
image, and a USB adapter that turned out to be on the console side of the machine entirely.

Two rules came out of it, both learned the expensive way:

1. **Check for `record(s) dropped` before drawing any conclusion from a capture.** Two of
   the five rested on logs missing 2,091 records. It is one grep.
2. **Do not flash a speculative fix.** The SIDE change was reasoned, not measured -- and it
   turned an intermittent read error into a disk that would not mount at all, costing the
   operator a power cycle and a chunk of an evening. When the symptom it was meant to cure
   survived it, that alone should have triggered an immediate revert rather than leaving it
   in the real-time path while hunting something else.

### 4a. THE AMIGA READS DISKS — 2026-09-13

**Operator-reported, and it is the milestone this whole project was pointed at:** a real
Amiga, on the floppy cable, read disks served by the board, and it "works fine". Every
earlier entry that says the floppy side is unrun is superseded by this one.

What that single sentence actually establishes, because it is a lot: the MFM the server
encodes is correct enough for Paula; the PIO's 2 us bitcell timing and the DMA's
per-revolution restart hold up against real hardware rather than a calculation; INDEX,
TRK0, SEL, MOTOR, SIDE and STEP are wired the right way round through the '541 and the
BSS138s; `track_cache_get()` answers a seek inside the head-settle window; and the whole
chain from a click in a browser to bytes in an Amiga's RAM closes.

**MEASURED on a live session the same day**, after a first attempt found only a rotated
log ring (903 records dropped -- the ring keeping its OLDEST records exactly as designed).
A Workbench 3.1 boot, captured over the console:

| | |
|---|---|
| `TRACK-MISS` after the mount | **0** -- all 41 were before it, on an empty drive |
| Tracks served | 2,468 over 145 s, 108 distinct, reaching track 159 |
| Bit count on every serve | **101,344** -- exactly `TRACK_BITS`, never short |
| `STEP` -> `TRACK-SERVED` | median **1 ms**, p99 **3 ms**, against ~15 ms of head settle |

Zero misses after the mount is the strong result: every track the Amiga asked for was
present in PSRAM and served whole. The seek latency says core0's service loop has an order
of magnitude of headroom against the deadline that actually constrains it -- which is worth
knowing before anything else is added to that loop.

**WHAT COULD NOT BE MEASURED, and it is the commercially interesting one.** How many
REVOLUTIONS a track read costs. Two obstacles, both in the instrumentation rather than the
result: 95.5% of track loads are replaced before completing one revolution (the Amiga seeks
far more than it dwells, so `WF_EV_INDEX`'s revolution field mostly reads 0), and a RETRY
re-reads the same track without changing `want_track`, so it never fires `TRACK-SERVED` and
is invisible to every trace there is. A clean Workbench boot is practical evidence that
reads are not failing; it is not a measurement of how many revolutions they take. Answering
it properly needs a trace on the DMA wrap counter rather than on track changes.

**Still unverified, and now cheaply verifiable -- do these next time a disk is read:**
* **The track counter on the OLED.** It renders and is wired, both host-tested, but has
  never followed a real seek. A disk load walks the head across the disk; watch the panel.
* **The activity LED under real traffic.** It blinks on `WF_EV_TRACK_SERVED` and has only
  ever been seen doing its three-blink self-test.
* **How many revolutions a track read actually costs.** `WF_EV_INDEX` carries the previous
  track's revolution count in `b`. One revolution per track is the floor; two means
  something is costing a retry, which would double every load time in the product and is
  invisible without reading that field.

### 3x. Hardware bring-up begins, and a console log — 2026-09-10

**A rev A2 board, populated with J1, J2 and U1 only, ran the firmware.** What that
proved on real silicon, in order of how much it was worth knowing:

- `cyw43_arch_init()` succeeds — the **RM2 radio works over SPI**, the largest piece
  that had only ever been compiled
- the AP comes up: `wifi-floppy-6A38`, WPA2-AES, SSID built from the chip's own MAC
- **DHCP, the DNS responder and the HTTP server all work** — the form serves at
  `192.168.4.1`
- **iOS raises the captive-portal sign-in sheet by itself**, which was named
  explicitly on the unverified list
- the form's `28:cd:c1:19:6a:38` and the SSID's `6A38` agree, so `main.c`'s
  `mac_address_string()` and `portal_net.c`'s SSID construction cross-check
- no USB CDC re-enumeration over minutes: not crash-looping

**Still unrun, as of the moment this section was written:** everything past pressing
Save — AP teardown, station mode, association, the confirmation page beating the AP drop,
lease renewal, Android, TLS, SNTP, registration — and the entire floppy side.
**All of that except lease renewal, Android and the floppy side ran later the same night —
see 3y.**

**`src/wf_log.c` now exists because none of that would have been visible.** The
firmware previously wrote nothing at all: `stdio_init_all()` created the CDC device,
so a port appeared and a terminal attached, but there was not one `printf` in `src/`.
`wf_logf()` formats; `wf_trace()` takes an integer event code so it is legal inside
the flux DMA handler, and sits in SRAM (0x200001bc) beside `dma_irq`. **core0 drains,
core1 only produces** — core0's loop already sleeps 1 ms, core1's blocks for tens of
seconds in a long-poll — which is also why a wedged core1 still gets its last line
out. Drops newest when full and says so.

**It is now verified on a rev A2 board (2026-09-10), and it took two fixes to get
there.** Both were invisible to its 74 green host checks, and both are the same
shape: the host harness drives the ring directly through a sink that always accepts,
so it could not see the loop that feeds the ring or the sink that refuses.

- **`TRACK-MISS` was level-triggered and flooded the log.** `main.c`'s service loop
  gates on `want != loaded`, and the miss path did not advance `loaded` -- so a miss
  re-traced the same track every 1 ms, forever. On a freshly booted board with no
  disk mounted (`want_track == 0`, nothing in PSRAM, which is the DEFAULT state of
  every board at power-on) that measured **44,929 `TRACK-MISS` records in 48 seconds,
  40 KB/s**, burying every other event at several thousand to one. The fix is to
  latch `loaded = want` on the miss path too. Nothing is lost by not retrying:
  `track_cache_check_swap()` resets `loaded` to -1 on every mount and every eject.
- **`wf_log_drain()` was feeding a sink that discards.** A detached USB CDC port does
  not buffer -- pico-sdk's `stdio_usb_out_chars()` returns without writing when DTR is
  deasserted, and `PICO_STDIO_USB_CONNECT_WAIT_TIMEOUT_MS` defaults to 0 so boot never
  waits. Draining therefore DESTROYED records, and silently: the ring never overflowed
  so the dropped-record line never fired. The boot banner and `radio up (RM2)` were
  both gone ~560 ms into boot, before any terminal could attach. A board cannot be
  attached to before it enumerates, so **every boot-time record was structurally
  unobservable** -- precisely the window the log was added to make visible. The drain
  now holds while `stdio_usb_connected()` is false.

**The measurement, before and after, same board, same idle state:** 44,930 records /
845 KB in 48 s, no boot banner -> 4 records / 166 B, boot banner present. Attaching 65
seconds after boot now replays the whole boot history, timestamps intact:

```
[    0.004] c0 wifi-floppy boot: pimoroni_pico_plus2_w_rp2350
[    0.004] c0 TRACK-MISS   a=0 b=0
[    0.004] c1 radio up (RM2)
[    0.760] c1 portal: raising AP
```

`radio up (RM2)` had never been seen on hardware before. Four tests were added
(`test_wf_log.c`, 74 -> 87 checks) and **mutation-checked**: reverting the guard fails
all four, each in the shape of the original defect.

**What is still NOT verified about the logger**, since the board is silent without a
disk or an Amiga: the latch's retry-after-mount path (`main.c` is excluded from the
host build, and exercising it needs the fetch path that has never run); detach/reattach
cycling; and ring overflow while held. All three are host-tested only. Live streaming
was proven by the pre-fix run and that path is unchanged.

**The post-Save path is now instrumented, because it was completely silent.**
Every module downstream of the portal -- `portal_net.c`, `device_client.c`,
`transport_tls.c`, `sntp_time.c`, `config_store.c`, `token_store.c` -- had **zero** log
calls, and `main.c`'s stopped at "credentials verified and saved". Running plan 5's next
item against that would have been blind on paths that have never executed. Worse, three
of its failure modes are silent forever-loops:

- `sntp_sync_blocking()`'s result was **discarded**, and `tls_connect()` refuses to start
  a handshake while `sntp_time_valid()` is false -- so a board that cannot reach NTP sits
  in `dc_register()`'s backoff loop forever and looks exactly like broken TLS or a broken
  server. It now says `sntp: NO clock -- TLS will refuse every handshake until it syncs`.
- `dc_register()`'s retry loop logged nothing on any non-terminal failure. One line per
  attempt now, with the backoff.
- **Association SUCCESS was never logged** -- only failure -- so "did it associate?" was
  unanswerable from the console.

Added: AP-down + default route after `portal_stop()`, association success + default route
on both paths, the SNTP result, stored-token-vs-registering, pairing-code rejection,
per-attempt registration failure, and poll-loop entry. `default_route_str()` exists
specifically to settle plan 4b's oldest open question -- whether `portal_stop()` really
restores the STA netif as `netif_default` or leaves it NULL -- since a NULL there presents
as "TLS is broken" with no message anywhere.

**None of those lines has fired yet.** They are all downstream of pressing Save, and the
board is unprovisioned, so it sits at the portal. Verified only that the instrumented
build boots unchanged (same four lines, byte-identical). **This is where plan 5 is
blocked, and it is blocked on a physical act, not on code:** someone must join
`wifi-floppy-XXXX` from a phone, submit a real SSID and password plus a fresh pairing code
from `/devices`, and capture the console through the sequence. That single run answers the
whole of §3's open list at once.

**A trap for whoever adds the next trace.** `wf_trace()` from a level-triggered
condition in the 1 ms loop is a 1 kHz firehose, and the flood is worst exactly when
the board is in its default state, so it will look like the logger is broken rather
than the caller. Trace edges, not levels -- and if the condition really is a level,
latch it. `WF_EV_TRACK_WANT` and `WF_EV_WGATE` are declared but never emitted; they
are the next two candidates and both are level-shaped.

**Hardware, three revisions now.** Rev A scrap. Rev A2 in hand, working, with ground
plane under the antenna and outlines but no lettering. Rev B is current and
unfabricated: keepout at the antenna end, silkscreen at 0.2 mm with real designators
and a `WIFI FLOPPY REV B` marking, D1's cathode bar. Two things deliberately open —
the RM2's position on the module underside is still unconfirmed, and the operator is
**holding the keepout extension until a board is known to work**, since bring-up may
move other things.

**A diagnosis I got wrong, recorded because the reasoning was the problem.** I said
JLCPCB stripped the sub-minimum silkscreen and both batches arrived blank. A photo of
an assembled A2 board shows J2's and U1's outlines plainly legible at 0.12 mm. The
0.12 mm is a real spec violation, but it printed; what was actually missing was all
lettering, and that was the exporter dropping everything that was not an `fp_line`.
I inferred a fab behaviour from a spec table instead of from a board.

### 3y. Plan 5: the network stack is verified end to end — 2026-09-10

**A rev A2 board provisioned itself and registered with production.** The device appears
in the Devices tab as paired, and the poll loop has been running clean. This is the first
time anything past `cyw43_arch_wifi_connect_timeout_ms()` has executed on hardware.

```
[  138.800] c1 portal: AP down, default route now w00 ip=172.16.10.216
[  138.871] c1 portal: associated, default route w00 ip=172.16.10.216
[  138.958] c1 portal: credentials verified and saved
[  138.981] c1 associated, default route w00 ip=172.16.10.216
[  138.981] c1 sntp: clock set
[  138.981] c1 device: no stored token, registering with pairing code
[  140.147] c1 tls: handshake OK with webadf.vercel.app:443
[  140.611] c1 register: OK, token stored
[  140.611] c1 entering poll loop against webadf.vercel.app
[  141.863] c1 tls: handshake OK with webadf.vercel.app:443   <- polls, ~26.6 s apart
```

**§3's open list, answered.** Do not carry these forward as open again:

- **`netif_default` IS restored to STA after the AP tears down.** `portal_stop()` works;
  plan 4b's Critical fix is real. The board reports `w00` immediately after teardown,
  never NULL. This had been unanswered since plan 4b was written.
- **STA DHCP works after the AP netif is removed** — lease `172.16.10.216`, and the same
  address again across cold boots from stored config.
- **TLS to webadf succeeds** — full chain verification against the pinned bundle, with SNI
  and hostname checking, in ~1.2 s.
- **The confirmation page does leave the radio before AP teardown** — the phone rendered it
  and `portal: AP down` follows.
- **iOS captive-portal behaviour works end to end**, sign-in sheet through to Save.
- **The pairing-code-rejected path is correct on hardware** (spec D-4b-4): a 400
  `invalid_or_used_code` was treated as terminal, the config erased, the portal reopened
  with the reason on the form. Verified by accident, with an expired code, then again
  deliberately with a wrong one.

**Three defects had to be fixed to get here, none of which any host test could see.** The
logger's own two are in §3x. The third:

- **The board hard-panicked at `sntp_init()`**: `pool MEMP_SYS_TIMEOUT is empty`.
  `lwipopts.h` never set `MEMP_NUM_SYS_TIMEOUT`, and lwIP's default formula counts only
  its own core modules with **no term for anything under `lwip/apps/`** -- which is where
  SNTP lives. lwIP asserts rather than degrading. Not specific to the portal path: any
  board, provisioned or not, took the same route to the same panic, so nothing downstream
  of association could ever have run. Now `MEMP_NUM_SYS_TIMEOUT 12`, budget written out.
- **`altcp_tls_create_config_client()` returned NULL**, so no handshake was ever
  attempted. Cause: `mbedtls_config.h` enabled only `MBEDTLS_SHA256_C`, and **two of the
  five pinned roots could not be parsed** -- GTS Root R1 is self-signed
  `sha384WithRSAEncryption`, GlobalSign Root CA is `sha1WithRSAEncryption`. lwIP's
  `altcp_tls_create_config()` fails the ENTIRE bundle on any non-zero return from
  `mbedtls_x509_crt_parse()`, and that function is permissive -- it returns the COUNT of
  rejects, not an error. Two bad certs produced a flat NULL and every request failing
  before a packet moved.

  **How it was missed is worth more than the fix.** `mbedtls_config.h`'s own header says
  "The chain (leaf/WR1/GTS Root R1) is ... sha256WithRSAEncryption" -- correct about the
  SERVED chain, all three certs of which really are SHA-256. But a trust anchor must still
  be PARSED, and `mbedtls_x509_crt_parse()` rejects a cert whose signature algorithm it
  cannot name whether or not that signature is ever verified. The reasoning was one step
  short, and the root it stranded was the only one Vercel actually chains to.

  Fixed by enabling `MBEDTLS_SHA512_C`/`MBEDTLS_SHA384_C` (needed to PARSE, not to verify
  -- nothing on this chain is SHA-384) and **removing the GlobalSign root** from
  `tools/gen_roots.sh` rather than enabling `MBEDTLS_SHA1_C`. The operator's ruling,
  2026-09-10: "dont support SHA-1 its compromised." Verified: `MBEDTLS_SHA1_C` undefined
  and **0 SHA-1 symbols linked** into the image (the SDK compiles `sha1.c`, but its body is
  entirely `#if defined(MBEDTLS_SHA1_C)`). Bundle is four roots, all SHA-256, and still
  validates the live host (`Verify return code: 0 (ok)`).

**Still unrun after tonight:** the entire floppy side (no `SEL`/`MOTOR`/`STEP`/`INDEX`
trace has ever fired, `WF_EV_TRACK_WANT` and `WF_EV_WGATE` are still never emitted), image
fetch and PSRAM publish, Android captive-portal behaviour, DHCP lease RENEWAL over hours,
and the portal's 2-lease pool / 3 HTTP slots under MAC-randomization retry storms.

**A note on method, since it decided the outcome.** Every one of tonight's defects was
found by instrumenting first and running second, and each was invisible to the layer above
it: `register failed (rr=1)` flattened transport failure, non-200 and malformed body into
one code; `altcp_tls_create_config_client()` reports failure only as NULL; and
`mbedtls_x509_crt_parse()`'s permissive positive return had to be read directly to learn
that the number was 2. Three diagnostics deep before a cause appeared. Budget for that.

### 3z. The image fetch stalls at ~43-57 KB — FIXED, 2026-09-10/11

**A disk can be mounted from the UI, the device fetches it, and the transfer dies partway.
This is the first thing on the list that is not fixed.** Everything up to it works: the poll
returns the desired disk, the entitlement check passes, and the server serves a real body.

```
[   15.467] c1 fetch: 6f471d757147 -> slot 0 (psram ok)
[   17.027] c1 fetch: 16 KB
[   18.029] c1 fetch: 32 KB
[   48.033] c1 WARN fetch: incomplete -- exchange=FAILED status=200 complete=no
                              got=43442 of 2027536
```

**The shape, which is the useful part.** Transfer runs at roughly 16 KB/s, reaches ~43 KB,
then **stops dead** -- thirty seconds of total silence, then `DC_POLL_TIMEOUT_MS` (30 s)
fires in `tls_read()`. Not a slowdown, a full stop with the server still holding 1.9 MB it
is willing to send. Stall points observed: 43,442 and 57,344 bytes, alternating between
attempts, so it is NOT a fixed buffer boundary. The failure lands in dc_fetch_image's
`if (!ok || !r.body_complete)` branch, which deliberately never blocks the digest -- so the
board retries the same fetch forever, roughly every 35 s.

**Answered along the way, and worth keeping:** `psram ok` on every fetch line. The PIM726
carries the PSRAM the design needs. That is the U1 substitution risk 3s says no check in
the hardware folder can catch, and it is now retired on this board.

**A WRONG DIAGNOSIS, recorded because the reasoning is the lesson.** I read `on_recv()`
crediting `altcp_recved(pcb, p->tot_len)` on ARRIVAL while `tls_read()` never called it at
all, concluded the receive window was never throttling the peer, and moved the credit to
consumption. **It did not fix the stall** -- same failure, same byte counts. I had also
claimed the stall was "exactly 57,344 bytes every time" on the strength of two samples, and
the third was 43,442. Two errors: fixing the first plausible defect I found rather than the
one the evidence pointed at, and generalising a constant from two data points.

The change is KEPT, because crediting a window for bytes no one has read is incorrect flow
control on its own terms and would bite under memory pressure -- but `transport_tls.c`'s
comment now says explicitly that it is not the fix for this stall. Do not read it as one.

**Where to look next.** A dead stop with data available at the peer is either a receive
window that closes and never reopens, or lwIP exhausting pbufs and dropping silently; from
the console those are identical. `LWIP_STATS` with `MEMP_PBUF_POOL` and heap counters dumped
at the moment `tls_read()` times out separates them in a single run -- that is the next step,
and it is instrumentation, not another guess.

**THE CAUSE: `TCP_WND` was smaller than one maximum TLS record.** 8*TCP_MSS is 11,680
bytes; `MBEDTLS_SSL_IN_CONTENT_LEN` defaults to 16384, so a record on the wire is up to
~16,406. mbedtls cannot decrypt a partial record -- it yields no application byte until the
whole record has arrived -- and lwIP credits the receive window in two parts: the
application's share when we call `altcp_recved()`, and the record overhead in
`altcp_mbedtls_lower_recv`, but ONLY once a record completes
(`mbedtls_ssl_get_bytes_avail(...) == 0`). A window smaller than one record is therefore a
deadlock: the peer fills the window with an incomplete record, mbedtls yields nothing,
neither credit fires, we advertise zero, and both sides wait forever on a healthy
ESTABLISHED socket. Every earlier response was a few hundred bytes of poll JSON in one small
record, which is why nothing had ever hit it. `TCP_WND` is now 32*TCP_MSS.

**What made it findable was measuring the window itself.** The lwIP stats said pbuf
used=0 max=11 err=0 and heap err=0 -- no memory pressure at all, which killed the pbuf
theory outright -- and then `rcv_wnd=0 ann=0 (TCP_WND=11680) state=4` said the rest in one
line. Two wrong guesses preceded it; the counter did not.

**Verified end to end 2026-09-11:**

```
[   20.400] c1 fetch: verified, publishing slot 0
[   20.401] c0 MOUNT        a=6 b=0
[   20.402] c0 TRACK-SERVED a=0 b=101344
[   20.604] c0 INDEX        a=3167 b=0
```

`b=101344` is not merely plausible, it is exact: `src/lib/adfmfm/constants.ts` has
`TRACK_BYTES = 12668`, so `TRACK_BITS = 101344`, and `WFMF_BYTES = 16 + 160 * (4 + 12668) =
2027536` -- the Content-Length the device reported. The server's encoder, the container, the
2 MB transfer, the PSRAM write, the publish and core0's read-back agree to the bit. INDEX
firing means core0 is streaming flux through PIO/DMA with no Amiga attached. **PSRAM is
confirmed working on this board**, retiring 3s's U1-substitution risk.

**Throughput, measured rather than assumed.** Steady-state: 471 KB/s at 16*TCP_MSS, 599 KB/s
at 32*TCP_MSS (+27%), 621 KB/s after `DC_READ_CHUNK_BYTES` 512 -> 4096 (~4% -- so the small
reads were never the problem). A read/feed split then settled it: `read=3609 ms feed=411 ms`,
i.e. **90% waiting on network plus TLS, 10% our own processing** (2 MB into PSRAM at ~4.8
MB/s). ~575 KB/s is ~4.6 Mbit/s, consistent with commonly reported CYW43439-over-SPI figures
plus software AES-GCM (RP2350 accelerates SHA-256, not AES) -- NOT independently measured,
so treat it as an indication. The real lever is fewer bytes, not more tuning: the source ADF
is 901,120 bytes against 2,027,536 of MFM, so encoding on-device would cut a mount to ~1.6 s
-- at the cost of moving an encoder that was deliberately verified against greaseweazle
server-side. Weigh that before doing it.

**TWO MORE DEFECTS, FOUND AFTER THIS SECTION WAS WRITTEN, ONE OF THEM MINE.**

**INDEX was traced every revolution, which permanently saturated the log ring.** At 300 RPM
that is a ~5 Hz producer, and wf_log keeps OLDEST and drops NEWEST -- a policy written for
bursts. A board left mounted and unattended for 8.6 h reported `-- 151362 record(s)
dropped --`, which is INDEX alone (151362 / 4.93 Hz = 8.5 h). The ring saturates about
thirteen seconds after a disk mounts and stays that way, so any LATER event -- a TRACK-MISS,
an error, an eject -- is dropped before a terminal can be attached. The boot history
survives, which is the policy working as designed; everything after it did not. Same shape as
the TRACK-MISS defect in 3x: a per-revolution trace is a level, not an edge.

INDEX is now traced ONCE per stream, on the first wrap after start_streaming(), pairing with
TRACK-SERVED to prove the DMA actually wrapped. `b` carries how many revolutions the PREVIOUS
track completed, which is the fact the flood stood in for. A live "still spinning" indicator
is what the activity LED in the backlog is for; it is not the log's job. Measured after:
**1 INDEX line across 20 s of continuous streaming**, and 25 console lines for an entire
boot + mount + 20 s, against thousands before.

**PBUF_POOL_SIZE was left behind when TCP_WND was raised, and that one was self-inflicted.**
Raising TCP_WND from 16 to 32*TCP_MSS for throughput made the window exactly 46720/1460 = 32
segments while the pool stayed at 32 -- no slack for ARP, DNS, retransmits, or the next
segment arriving while one is consumed. The pool ran dry, lwIP silently DROPPED packets, and
the fetch stalled and timed out, presenting identically to the deadlock above:
`pbuf used=32 max=32 err=49`, three attempts and 94 s to mount what had been mounting first
time in under 5 s.

**It was LATENT while I measured throughput** -- those runs happened to succeed, which is why
it reached a commit, and it is the second time in one session that generalising from one or
two good samples was wrong. The rule it leaves: **the pbuf pool must exceed TCP_WND/TCP_MSS
with real headroom, and the two must be changed together.** Pool is now 64 against a
32-segment window.

Fixing it also RAISED throughput, because the window could not previously be used: four
consecutive cold-boot mount cycles at **695, 688, 616, 630 KB/s, zero timeouts and zero
incomplete fetches**, a whole image in ~2.9-3.2 s -- better than the 599 KB/s the paragraph
above claims for the tuning alone. Treat those earlier figures as measured on a configuration
that was quietly dropping packets.

**Still true, and now explained:** `DC_READ_CHUNK_BYTES` was
**512**, so a 2,027,536-byte image is ~4,000 read calls, each a locked drain of the pbuf
chain. Before tonight nothing on this path had moved more than a few hundred bytes in one
response, so 512 had never been under load. ~16 KB/s is slow enough to be worth explaining
even once the stall is fixed.

### 3ab. Mount and eject a disk from the library — DONE 2026-09-11, merged to `master` and live

Requested by the operator the same night the hardware first mounted a disk: "going to the
library, click on a disk, then choose to mount & eject through the list of devices". Ejecting
already worked from `/devices`; what did not exist was doing either from the disk itself.

**Nothing on the server changed.** `setDesired`/`clearDesired` and
`POST /api/devices/[id]/mount|eject` already existed and are already org-scoped, and the
whole tenancy chain was re-verified the same night (pair mints with `requireOrg`, register
binds the code's `orgId`, every device endpoint scopes by it, `/api/device/image` requires
the device's own org to hold the entitlement and 404s rather than 403s). This increment is
UI plus two columns.

**What was there before:** a Mount button that listed device NAMES and nothing else. To find
out which drive was free, or to get a disk back, you left for the Devices tab -- exactly the
trip this removes.

**What it does now.** Per device, in the picker: what that drive is holding right now, and a
button that reads the situation -- `Mount here`, `Eject` when that drive has confirmed this
disk, or `Cancel` when a fetch for it is still in flight. With one device paired the button
flips between Mount and Eject directly. The trigger itself says `In {device} ▾` when some
drive already has the disk, so the common question is answered before it is opened.

**`Cancel` is not cosmetic.** Both verbs POST to `/eject`, which means "hold nothing" -- so
calling off a pending fetch also drops whatever is still in the drive. Wording them apart is
the honest way to say that; a person who picked the wrong drive is looking for Cancel, and
`§7`'s rule that desired state must never be presented as fact is what makes Eject wrong
before anything has landed.

**Two columns added to `listDevices`:** `desiredDiskId` and `mountedDiskId`. The digests
cannot stand in for them -- two disk rows can share one sha256 (identical bytes re-uploaded
under a second title), and only the id tells them apart. `mount-choice.ts` still falls back
to the digest when `mountedDiskId` is null, because `recordStatus` leaves it null when it
could not resolve the reported digest, and reporting an empty drive that visibly holds
something would be worse than an imprecise match.

**A composition defect I introduced and then caught, worth recording as the pattern.** Each
half was right alone: the trigger said `In {name}` matched by disk ID, while the line under
the disk name came from the page's own sha256-keyed `holders` map, which by its own comment
kept only the FIRST device found. Two rows sharing a digest, device A holding one and B the
other, and the same row would say "In A" on one line and "In B" on the button. Fixed by
making `choices` the single source of truth for both -- which also retired that documented
first-match limitation for free, since per-device data can name every holder ("In A and B")
instead of silently dropping the second. **Nothing in the per-piece work would have found
this; it took reading the whole diff as one change**, which is the same lesson as 3v.

**Verified:** 581 -> 588 vitest (22 in `mount-choice.test.ts` alone), `pnpm build` clean,
lint at the standing 3-error baseline (all three pre-existing: two `Date.now()`-in-render,
one in `pair-button.tsx`), and the full Playwright suite green at 229 before the composition
fix, re-run after it.

**Merged fast-forward to `master` and deployed to production**, on the operator's say-so
at the end of the same session. The merge changed nothing: `master` was a direct ancestor,
so the tree that shipped is byte-for-byte the tree the 229-test suite ran against.

**It shipped with the device-naming gap open, knowingly.** The picker labels every drive
`Device <MAC>`, which is the weakest part of the feature and is in the backlog above. It was
raised before the merge and the operator chose to ship; with one device paired it is
invisible, and the fix wants a migration rather than a rushed one.

### 3ac. Devices can be named — DONE 2026-09-11, merged and live

`devices.name` had always held `Device <MAC>`, written by `/api/device/register` from the one
detail the device supplies about itself, with a comment saying it stood in "until a rename
flow exists". 3ab made that hurt: choosing a drive from the library means choosing between
names, and a column of same-shaped MACs is the worst thing to choose between.

**No migration.** The column existed; only the way to edit it did not.

- `src/lib/device-name.ts` -- `defaultDeviceName()` is now the SINGLE definition of the MAC
  label, and `register/route.ts` calls it rather than inlining the template. Load-bearing:
  clearing an alias RESETS to that exact string, so a drift between the two would "reset" a
  device to a label it never had. A unit test pins them together.
- `PATCH /api/devices/[id]` -- org-scoped, alias trimmed, 80 chars, and **404 not 403** for
  another tenant's device, the same boundary `/api/device/image` sets.
- An inline editor on each device card. "Name" while it still wears a MAC, "Rename"
  afterwards; Enter saves, Escape abandons; an EMPTY alias restores the MAC rather than
  leaving a nameless drive, because `devices.name` is NOT NULL and because a blank card is
  harder to pick out of a list than one wearing its MAC.

**Six e2e tests**, the load-bearing one being that two renamed devices show their aliases in
the library mount picker AND that no `Device ` MAC label remains on that surface -- the
complaint, asserted directly rather than via the rename alone. Plus cross-tenant refusal and
the over-long-alias rejection.

**A lint error I added and removed, worth a line.** Seeding the input inside a `useEffect`
trips `react-hooks/set-state-in-effect` -- the same error `pair-button.tsx` carries in the
standing baseline, which is presumably how the pattern got copied in the first place. It was
avoidable: the value is known at the moment the editor is asked for, so seeding belongs in
the click handler, not an effect. Back to exactly the 3 pre-existing errors.

**Verified:** 594 vitest, **235 Playwright**, build clean, lint at the 3-error baseline.

### 3ad. The scanner runs on upload, and the image budget became a rate — 2026-09-11

Asked for: "the scanner should run more often to update titles, but we don't want to pound
the openretro site, so it should be a differential run". Two thirds of that turned out to be
ALREADY TRUE, and finding that out changed what was worth building.

**Matching never touches openretro.org.** TOSEC and OpenRetro matching both run against
locally imported tables. The only network calls are IMAGE fetches, and `openretro-images.ts`
already states the policy in its own header: one at a time, 500 ms apart, identifying
User-Agent, never re-fetched. Politeness was never the constraint on matching titles.

**The sweep was already differential.** Every phase stamps its blob (`hashedAt`,
`matchCheckedAt`, `enrichCheckedAt`); a run with nothing new does three indexed queries and
exits.

**And it was already global rather than per-org**, which is the part that matters for handing
other people a library: blobs are content-addressed and shared, and `applyMatch` fans out to
every org holding those bytes. One user's copy of Lemmings being identified titles it for
everyone who holds the same bytes, at no extra cost. Multi-user enrichment did not need
building.

**What was actually broken was latency.** Nightly at 03:00 UTC, so somebody uploading sixty
disks at lunchtime saw sixty untitled files until the next morning.

- `/api/ingest/complete` now sweeps via **`after()`** with a 45 s budget. `after()` and not a
  bare un-awaited promise: serverless freezes the function when the response returns, which
  is exactly when fire-and-forget dies. The cron stays as the safety net that finishes long
  jobs.
- **`IMAGE_CAP_PER_RUN` (40) became `IMAGES_PER_ROLLING_HOUR` (60).** This is the change that
  makes the rest safe, and the coupling is the whole point: 40 *per run* at four runs an hour
  is 3,840 images a day arriving at a volunteer-run site that previously saw 40 a night. A
  per-run cap cannot bound a rate when the number of runs is not fixed. Counted from
  `openretro_images.fetched_at`, so every run shares one budget with no coordination and no
  new table, and it is re-read before each entry so concurrent runs converge.
- **A blob that throws is skipped for the rest of that run.** It is deliberately never
  stamped, so the todo query used to hand it straight back and one permanently-failing blob
  burned the whole 240 s budget while nothing else moved. The next run still retries it,
  which is what a transient fault needs.

**NO LOCK, and that is a decision rather than an omission.** I said I would add one. Once the
image budget became a shared rolling rate, the only thing concurrency could genuinely harm --
requests leaving the building -- was bounded anyway, and every database write here is
idempotent and stamped. A lease table would have cost a migration to prevent duplicated local
work. If sweeps ever start overlapping enough for that duplication to matter, this is the
note to revisit.

**IDENTITY MATCHING: BUILT, AND WORTH ALMOST NOTHING HERE. Measure before believing the
handoff.** 3d called title+year matching "the single change that would make this increment pay
for itself". Measured against the live catalogue before writing it:

```
TOSEC-identified blobs        29
  already enriched by hash    13
  NEW via title+year           1     <- Lemmings, and nothing else
  ambiguous                    0
  no OpenRetro entry at all   15
```

**The 15 are the finding, and they are not normalisation failures** -- checked again against a
punctuation-stripped index. They are World Construction Set (an application), and 9 Fingers,
State of the Art, Global Trash, Wayfarer, Giana Sisters Special Edition, Ray of Hope 2:
**demoscene productions**. OpenRetro is a GAMES database. No matcher can make it enrich a
demo. **The honest conclusion is that this archive is largely demos and applications, and the
source that would cover it is Demozoo or Pouet, not a better OpenRetro matcher.** That is now
the backlog item worth having.

It is kept regardless, and strictly: exact normalised title AND exact year, unique hit or
nothing -- no fuzzy distance, no year tolerance. A wrong title in somebody's library is worse
than a missing one, and unlike a hash match there is no second signal to catch it. The reason
to keep it is that the next libraries are other people's, and a collection of GAMES is exactly
the case where it pays: the one hit here was the one game in the sample. `SweepResult` reports
`enrichedByIdentity` separately so it can be judged on evidence later rather than assumed.

**A test that had to change, and why it is not a weakened assertion.** `tosec-scan.spec.ts`'s
"a disk landed after its blob was already matched" seeded a TOSEC entry with a direct DB write
and relied on the blob being undecided -- true only because nothing swept between upload and
scan. Now `/complete` sweeps, so the blob is correctly decided `none` first. Production does
not have this problem: `tosec-import.ts` clears `matchCheckedAt`/`matchState` on every decided
blob precisely so new reference data puts old verdicts back in play. The test now does the
same thing explicitly, standing in for the import route it bypasses.

### 3ae. Dropping .lha and .zip onto a disk — DONE 2026-09-11

Aminet distributes as .lha and picking two files out of a download is the ordinary case, so
an archive dropped on a disk now expands into the staging area exactly as a dropped FOLDER
does. That was the whole placement answer: `readDroppedItems()` already flattens a folder
into `{path, File}`, and an archive is the same shape, so expanding it at that point inherits
the destination selector, collision handling, Latin-1/AmigaDOS name masking and the
block-based free-space estimate without any of them knowing what an archive is.

**Zip needed no dependency.** The container is a few fixed records and
`DecompressionStream('deflate-raw')` is native. Read from the CENTRAL DIRECTORY, never by
scanning local headers -- a local header may carry zeroed sizes with the truth in a trailing
data descriptor.

**LHA is the whole job, and it is verified against the reference tool, not against us.**
`pnpm lha:verify <dir>` extracts every archive with the real `lha` and compares every byte of
every member -- the same arrangement adffs has with xdftool and adfmfm with greaseweazle.
Against five real Aminet downloads: **60/60 members byte-identical**. Methods seen: `-lh5-`
everywhere, `-lh0-` for already-compressed members. Header levels seen: **level 1 on four of
five**, level 2 on one -- so macOS `lha`'s level-2 default is NOT representative and local
fixtures alone would have tested the wrong thing.

**Two bugs only real archives could find:**

- **Level 1's extended-header chain stores each header's size at the END of the previous
  one.** Getting that wrong decodes levels 0 and 2 correctly BY LUCK -- neither derives its
  data offset from that walk -- and lands level 1's payload 26 bytes early, producing files of
  exactly the right LENGTH full of the wrong bytes. Sizes matching is what made it look fine.
- **Level 0/1 headers pack the file comment into the filename field as `name\0comment`.**
  Aminet's `l2boot.lha` decoded perfectly into paths like
  `l2remote.boot\0created 02.08.2026 00:38:42, last accessed...`. "Comments not needed"
  turned out to be load-bearing rather than a preference.

**And one the verifier found about ITSELF.** Mutation-testing it -- corrupt an archive, expect
DIFFER -- instead made `lha` reject the file, so the script skipped it and reported `0/0` with
exit 0. **A run that verifies nothing now fails**, the same rule its missing-binary check
already followed. Mutating the READER (level-1 chain off by two) then correctly reported 6/60
and exit 1.

**Protection bits, and the honest state of them.** `addFile`/`writeFileHeader` now take
optional AmigaDOS bits and write them at offset 320, which `dir.ts` already read back --
`addFile`'s signature simply could not express protection before, the same
"does-the-type-carry-enough" shape that bit 3v twice. Written UNCONDITIONALLY including zero,
because `allocate` can return a block a delete freed and `free` never clears content, so a
recycled header would otherwise wear the dead file's bits.

**But surveyed across those five Aminet archives, NOT ONE carries the 0x40 Amiga attribute
header.** They carry Unix `0x50/0x51/0x53` instead, because modern uploads are built on Linux
and Mac. So protection is usually absent, and absent means the AmigaDOS default. **No
Unix-to-Amiga mapping, by the operator's decision** -- "it wouldn't translate right", and they
are right: a Unix mode has no honest image in HSPARWED. Genuinely old Amiga-made archives
should carry 0x40 and will be honoured; today's mostly do not.

**Per-row include is the one real UI addition**, and it is deliberately NOT the existing
`skip`. A 'skip' resolution means "this collides and I choose not to overwrite", which the
resolution line and folder-merge wording both read that way; an archive member usually
collides with nothing, and overloading 'skip' would make a plain exclusion claim a collision
was resolved. Separate `excluded` set, offered on every row.

**The 25 MB cap protects the BROWSER**, where decoding happens. It says nothing about fit: an
ADF holds 880 KB and what decides fit is staging's block-based estimate, which exists because
bytes lie about it.

Nested archives and file comments are out of scope by decision, not oversight.

**Verified:** 649 vitest (39 in the archive module alone), the e2e drops a real `lha`-produced
fixture and asserts ON THE BYTES read back out of the stored image -- including that an
excluded member is absent from the DISK rather than merely greyed out in a list.

### 3af. Demozoo identification — DONE 2026-09-14, all 16 tasks, merged to `master`

Design: `docs/superpowers/specs/2026-09-14-demozoo-design.md`. Plan: `docs/superpowers/plans/
2026-09-14-demozoo.md`. Execution ledger with every ruling and its cost-if-wrong:
`.superpowers/sdd/2026-09-14-demozoo/progress.md`.

**What shipped.** Demozoo complements TOSEC for everything that is not a game -- demos, intros,
diskmags, musicdisks, tools -- the majority of a demoscene-heavy Amiga archive TOSEC and
OpenRetro cannot enrich (3ad). A weekly cron (`/api/cron/demozoo`, daily schedule, gated to one
fetch per 7 days) downloads Demozoo's ~200 MB bulk export into our Blob store and extracts only
Amiga productions into `demozoo_*` tables. A new nightly sweep phase matches every TOSEC-
identified or unidentified blob against those productions by exact title key (spec §5): TOSEC
games are always skipped; a single title match whose year or publisher/group agrees becomes an
**automatic** link (global, on the blob); anything else with a title, volume-name, or filename
hit becomes a **suggestion** a person resolves through a review queue (single-candidate rows
pre-ticked, bulk accept chunked at 50). Screenshots are copied into our image store one at a
time, capped at 60/hour, following `openretro-images.ts`'s politeness rules exactly. Unlink
restores the game's TOSEC/filename-derived title. A hand-edited title always survives a link.

**Timing gate (Task 7, measured against the live production DB):** EXTRACT 5,402 ms, RSS
857 MB (gate: fails above 200,000 ms or 1,500 MB) for 78,447 productions and 79,180
screenshots -- both inside the 70,000-90,000 expected range. WRITE (first import) 137,656 ms,
one run, result `done` (the daily cron budgets 240,000 ms and can resume across days if it
doesn't finish in one). The live cursor after that run: `step=applied`,
`last_attempt_at` 2026-09-14 18:31 UTC, `etag` null -- **the deployed cron idles until
~2026-09-21 18:31 UTC, then makes one unconditional fetch** (no `ETag` was returned to make a
conditional request possible).

**Task 16's sweep (2026-09-14, live library):** calling `sweep()` in a loop against the live
DB converged in 1 iteration, `done: true`, with every demozoo counter at 0 -- the library was
already fully matched (an admin-triggered sweep had run earlier the same day, after the
import's `applied_at` of 18:34:05 UTC; `demozoo_checked_at` was already set on all 59 live
blobs). The live totals that sweep converged to, read directly from the database: **1 applied,
6 suggested, 19 skipped_game, 33 none** (out of 59 blobs); TOSEC matched 32/59, OpenRetro
enriched 16/59; **28 Demozoo screenshots stored**, 0 failed, 7 suggestion rows across 6 blobs
(one blob has 2 candidates), against 78,447 imported productions.

**Live library per-blob outcome, by title, for this org (sfs@enhance-it.dk's library):**

| Title | Demozoo outcome |
|---|---|
| 9 Fingers (2 disks) | suggested |
| Global Trash | suggested |
| State of the Art | suggested |
| Wayfarer | suggested |
| Ray of Hope 2 | **applied** → Demozoo production 737, "Ray of Hope 2" |
| Alien Breed II - The Horror Continues (4 disks), Apidya (2), Assassin v1 (2), Giana Sisters - Special Edition (2), Project-X (4 disks) | skipped_game (TOSEC identified these as games; Demozoo never answers for a game) |
| World Construction Set v2.04 (7 disks), the five amiga-wb31_\* Workbench disks | none (no candidate; these are an application and OS install disks, outside Demozoo's demo/intro/diskmag coverage) |

The one **applied** (automatic) link was eyeballed against its local `demozoo_productions` row:
title "Ray of Hope 2" against a game already titled "Ray of Hope 2", production 737 (group
Majic 12, 1991) -- correct. This is one of the five cases the 2026-09-14 spike itself verified
against demozoo.org (spec §0.4, "Ray of Hope 2 → Majic 12"); this session deliberately made no
further requests to demozoo.org. **No wrong automatic link on the live library; the plan's STOP
condition was not triggered.**

**All blobs held only by other orgs (27 of 59, everything not in the operator's own 32-blob
library above):** 0 applied, 1 suggested, 5 skipped_game, 21 none -- computed by subtracting
the operator's org breakdown from the live totals recorded above (1 applied, 6 suggested, 19
skipped_game, 33 none), not by naming any other org or title, per instruction. This live
database is a moving target for that figure: e2e fixture organizations are created and torn
down by the Playwright suite and exist only transiently, so the count of non-operator orgs
(and their blob totals) shifts between runs -- 13 orgs held entitlements at one later review
point, most of them transient e2e fixtures present only while a suite was running. The
operator's own applied/suggested/skipped_game/none figures above are the only ones this task
treats as stable.

**Acceptance numbers (Task 16 Step 2) against the spike, final matching rule, over 7,412
distinct non-game TOSEC `(set_name, title, year, publisher)` rows:**

| | applied | suggested (single) | suggested (multiple) | none |
|---|---|---|---|---|
| **All non-game sets** (7,412) | 386 (5.2%) | 1,451 (19.6%) | 395 (5.3%) | 5,180 (69.9%) |
| **Demos set only** (2,881) | 291 (10.1%) | 1,299 (45.1%) | 375 (13.0%) | 916 (31.8%) |

Combining `applied` + `suggested (single)` as the spike's "unique" bucket (the spike predates
the automatic/suggested split): **1,590 / 2,881 = 55.2%** unique-like, **13.0%** ambiguous
(multi-candidate), **31.8%** none, against the spike's 53% / 11% / 36% -- **all three within
±2.2, +2.0, and −4.2 percentage points of the spike, well inside the ±10pp bar**; no explanation
requirement triggered, but the expected cause was checked anyway: **the broader §5.2 candidate
filter (any non-game `production`, not the spike's Demo/Intro/Musicdisk/Diskmag/Slideshow type
allowlist) admits 6,836 extra candidate rows** across all sets that the spike's allowlist would
have excluded (graphics/music-adjacent production types, coverdisk-shaped entries, etc.) --
consistent with the small increase in matched/suggested share over the spike's numbers.

**By set** (non-Demos sets, for completeness): Applications PD 839 titles (22 applied / 78
suggested-single / 9 suggested-multi / 730 none); Applications 2,252 (54/54/7/2,137);
Coverdisks 987 (0/0/0/987 -- expected, coverdisk titles like "Amiga Format Coverdisk 55" don't
title-match Demozoo productions); Educational 453 (19/20/4/410).

**The six corrections made during implementation, and every ruling that changed behaviour or
tests (R5–R18), are recorded in the spec's "Corrections made during implementation" section**
(`docs/superpowers/specs/2026-09-14-demozoo-design.md`): the daily-cron/weekly-fetch split, the
two-step resumable import, `text[]` columns, `(game_id, production_id)` dismissals,
`sha1(standard_url)` image keys, plus R5 (Demozoo ranks above TOSEC once linked), R6 (a merge
carries confirmations/dismissals to the survivor), R7 (the trigram search indexes), R8 (fixture
multi-type/multi-author coverage), R9 (`groups` is every author nick, not only releaser
groups), R10 (`writeExtract`/`runDemozooCron` test coverage), R11 (unlink always re-derives),
R12 (re-derive from the first TOSEC-identified disk), R13 (`linkInputs` is org-scoped on
disks), R14 (a failed screenshot fetch still counts against the hourly cap), R15 (the review
queue and Accept both exclude `skipped_game` games; ranked search; count-only badge query),
R16 (Unlink reachable even with no effective link), R17 (bulk accept chunked and capped), and
R18 (the queue re-derives picks from the current list and shows the source disk).

**Out of scope, per spec §11 and unchanged:** Pouet (the other scene database, a candidate if
Demozoo coverage proves short); fuzzy title matching (exact keys only -- a wrong title is worse
than a missing one); identification from disk contents beyond the volume name; the live
Demozoo API (the bulk export makes per-lookup load on a non-profit unnecessary).

**Things that will bite you here:**

- **Demozoo ranks above TOSEC for title/year/publisher once linked (R5, revised).** A later
  TOSEC DAT re-import does NOT retitle a Demozoo-linked game back to TOSEC's spelling --
  `tosec-apply.ts`'s retitle guard now excludes `metadata_source = 'demozoo'` specifically.
  If you need TOSEC's value back, that's what Unlink is for.
- **Unlink is the repair path and always re-derives (R11/R16).** It doesn't just clear a
  confirmation: whenever a game's `metadata_source` is `'demozoo'`, Unlink recomputes the
  effective link, dismisses it if one remains, and unconditionally re-derives title/year/
  publisher from the next machine source. It's also how you fix a game stuck showing a
  Demozoo title with no effective link (reachable if a later import moves a blob off `applied`
  or deletes a production) -- the suggestion card offers Unlink in that state too, not just
  when linked.
- **Bulk accept is chunked at 50, capped at 100 per request (R17).** The review queue's
  "Accept selected" posts sequential chunks of 50 and sums the result; the API route itself
  refuses more than 100 items in one call (`maxDuration = 300`). A very large accept takes
  several round trips; nothing is lost if one is cut off -- each confirm is idempotent and the
  remainder just stays visibly in the queue.
- **The deployed cron idles until ~2026-09-21 18:31 UTC, then makes one unconditional fetch.**
  No `ETag` came back from the first fetch, so the conditional-request path (§3.1) has not
  actually been exercised yet; watch the next scheduled run's log for a `304` or a `200`.
- **`db:push` drops undeclared indexes.** The `games.title`/`games.publisher` trigram indexes
  from migration 0012 were never declared in `catalog.ts` and were found missing from the live
  DB during this plan's Task 1 (R7) -- `drizzle-kit push` diffs against the schema files, not
  migration history, so anything created outside Drizzle's own tracking is drift it will
  silently drop on the next push. They're declared now; the lesson generalizes to any future
  hand-written migration SQL.
- **The ~200 MB export is copied into the Blob store weekly**, not queried live -- `demozoo/
  export.sql.gz`, overwritten each fetch, with stage 2 extracting from OUR copy so a stage-2
  failure or timeout never triggers a second request to `data.demozoo.org`.
- **The final whole-branch review's fixes (I1-I6, M2, M3) changed behaviour; each is in the
  spec's corrections.** In short: re-match after a TOSEC change; the weekly fetch is one atomic
  claim; an extract under 50,000 productions or 80% of what we hold is refused (`refused: ...`
  in the cron report, step left `fetched`, re-fetched after a week); a failure while matching
  (DB error, or anything thrown before the blob's writes) leaves the blob's prior state and
  suggestions untouched and retries next run; a failure to READ the disk bytes for the volume
  name is treated as "no volume name", so the blob can be re-stamped from TOSEC title and
  filenames alone and lose a volume_name-only suggestion until the next re-match (an 'applied'
  link cannot be demoted this way; applied only comes from the TOSEC branch, which needs no disk
  read); fetch and extract never share an invocation; screenshots only from `https://media.demozoo.org/`,
  raster types only, `nosniff` on `/api/images`.
- **Watch: the first production fetch is expected at the 2026-09-22 01:30 UTC cron run.**
  Check that the `demozoo_import` row shows a new `fetched_at` and `step` moving
  `fetched` -> `extracted` -> `applied` over the following daily runs, not only a new
  `last_attempt_at` (which alone means the claim ran but the fetch threw, or answered `304`).

**Known gaps, deferred from the final review (minor):**

- **M1:** two sweeps running at once can each read the same remaining hourly screenshot budget,
  so the 60/hour cap can be exceeded briefly.
- **M4:** a Demozoo confirmation carried onto the survivor by a merge (R6) does not retitle the
  survivor.
- **M5:** a game identified only by OpenRetro (no TOSEC identity) still gets Demozoo
  suggestions. Operator note: accept or dismiss them like any other; nothing is linked unasked.
- **M6:** every re-match of a blob that TOSEC does not decide re-reads its volume name from the
  object store (no cached volume name).
- **M7:** the e2e suite's seeded productions (ids from 2,000,000,000) are briefly visible in the
  live Demozoo search while a run is in progress; the teardown removes them.
- **3c (phase-2 sibling):** a Demozoo blob that fails matching on every run keeps `sweep()`'s
  `done` false permanently (it is skipped within a run, so there is no hot loop). The e2e helper
  `runSweepUntilDone` in `e2e/demozoo.spec.ts` gives up after 5 calls without `done`, so such a
  blob in the live DB would fail the Demozoo re-sweep e2e tests.
- **Demozoo fallback:** if `demozoo/amiga.json` is missing and the last attempt is over a week
  old, the write step's fallback re-fetches from Demozoo (still within the weekly claim) rather
  than re-extracting our stored export.
- **Screenshot redirects:** screenshot fetches follow redirects, so the `media.demozoo.org` host
  allowlist checks only the first URL (the raster content-type allowlist and `nosniff` still apply).
- **Cron drift:** the daily 01:30 cron against a 7-day gate can drift a refetch to 8 days.

### 3ce. Library table with folders (merged 4a7fcd2), fw 1.21.0 TEST core1 watchdog (merged 655ad1d), redesign gaps inferred -- 2026-10-22

- **Library table (operator design 2026-10-21):** collections are folder rows at the root, then uncategorized
  titles; inside a collection or All titles an "↑ Library" row first. Each row: small cover, title (inline rename
  for authored disks), type, year, publisher, disks, size, and the card's controls (history, mount + drive marker,
  NFC fob, remove from collection, delete) from the new shared `src/components/library/title-controls.tsx`. Rows
  drag onto a rail collection only (no reorder or disk-set drop in the table). Per-user `library.view` (grid default)
  in Settings › Preferences; `?view=` overrides; the toggle and rail keep the collection and the view. New help
  topic "Library". e2e library-table 10/10 + 105 across touched areas.
  - Final whole-branch review: ship. M2 (empty collection showed only the up row) FIXED. Deferred minors: M1
    breadcrumb from a title drops view=table; M3 root subtitle changes meaning when the inbox is empty; M4 help says
    "beside the sort" where there is none; M5 screen readers read whole rows incl. buttons; M6 folder disk count
    lags a drop until refresh; M7 an old server mid-deploy can drop library.view on save; M8 trivia (two arrows on
    the up row, div in span, missing final newline). Full list: the review in that session's scratchpad.
  - **Pre-existing e2e failures on master (not this branch):** mobile "Devices grid is two columns at 390px"
    (stale since 7aa3de0 made Devices one column) and disk-sets "Add disks… says when the list is cut". Fix or
    update both.
- **Core1 watchdog, fw 1.21.0+gd730d49 TEST seq 115, on the bench board:** core0 reads core1's boot-trail tick
  every pass (`src/core1_wd.c`, host-tested); logs the longest gap ("c1wd: longest core1 gap N ms") when it grows
  by max(1 s, 25%) and every 10 min; past C1WD_LIMIT_MS (120 s for now) it marks BT0_C1STALL and stops feeding the
  8 s watchdog; the next boot reports reset "core1-stall" (server accepts it since 655ad1d -- must be live, incl.
  self-hosters, before 1.21.0 is released). core1 now ticks through backoff waits and the OTA park; re-marks WIFI on
  each outer pass so a re-pair's portal is never judged. .bss +20 B.
  - **First reading (idle, Amiga off): longest gap 26.2 s** -- the long poll (server holds 25 s). A bad network can
    block one pass ~65 s (DNS 10 + connect 15 + write 10 + read 30), hence 120 s, not the 60 s first proposed.
  - **Bench 2026-10-22 (A500 on, Transfer 2.1):** 12 h idle 27.3 s; SEND 864,972 B in 82.4 s, web->Amiga 2 MB,
    DF0 mount + swap: all under 34 s (no new max logged); board blocked in UniFi (Wi-Fi + internet gone) 90 s
    mid-upload: 37.2 s; the same while idle: **60.4 s** -- a poll's 30 s read timeout, the retry's 15 s handshake
    timeout, then the next request's handshake, all in one pass with no tick. One request's worst timeout sum is
    105 s (write 10 + read 30, retry DNS 10 + connect 15 + write 10 + read 30) and a pass may chain requests.
  - **Limit set to 300 s** (4be4665; test_core1_wd checks >= 3x C1WD_BENCH_LONGEST_MS and >= C1WD_WORST_REQUEST_MS).
    **1.21.0 RELEASED 2026-10-22 (operator): seq 116 (1.21.0+g4be4665) promoted by its notes; GitHub
    release fw-1.21.0 (Latest, target 4be4665).** Untracked helper `.fw-promote.mts <seq> <version> <notes>`.
  - **Uploads survive a Wi-Fi/internet outage of up to 5 minutes (operator 2026-10-22, "a limited few minutes"):**
    - board: AS_UP_OPEN_GIVEUP_MS and AS_UP_STALL_MS 300 s (were 60/120 s); Transfer 2.2: RX_UP_IDLE_SECS 360 s
      (was 180); driver disk **9f58337d** (stored, read back; 36bce70c is PREVIOUS); e2e driver-disk specs 33/33,
      FS-UAE KS 3.1 send + shell scenarios all PASS.
    - **Root cause found on the bench** (debug log `amiga tcp: lost, err ...`, kept): during a Wi-Fi drop the board
      told the Amiga's driver LINK DOWN; Rob's driver (device.c:186) then goes offline and rejects every write, so
      the board<->Amiga TCP died (RST from the Amiga, err -14) although the PaulaNET link was fine. Fix:
      `pnet_link_for()` reports JOIN (online for the driver) while the board rejoins; never DOWN.
    - **Bench PASS (seq 119 = 1.21.1+ga5424b4):** UniFi block of the board for 3 min mid-SEND -> reconnected,
      "up: 1 stored 864972", Transfer "big9 864972 bytes OK".
    - **1.21.1 RELEASED 2026-10-22 (operator): seq 119 (1.21.1+ga5424b4) promoted; GitHub fw-1.21.1 (Latest).**
      Transfer 2.2's disk is live (rolls out by R16).
- **Library paging SHIPPED (2026-10-22, operator):** a page at a time in the grid and the table; per-user
  `library.pageSize` 24/48/96/192/all, default 48 (the one prefs default that is not old behaviour -- the operator's
  call), set in Preferences ("Titles per page") or the pager's "Per page". `?page=` (junk = 1, past the end = last),
  kept by the grid/table toggle, dropped by another collection, a new size or a new sort. Server-side: countGames for
  the whole view's totals, listGames limit/offset (null = all) -- **the old silent 200-title cap is gone**. Table
  folders on page 1 only, up row on every page. A drag inside a paged collection reorders the whole collection
  (listCollectionGameIds -> provider collectionOrder). e2e library-paging 8/8; library, table, collections, settings,
  in-collection drags all green. Also: cards no longer say "unidentified" (operator) -- year, publisher or
  "made here", else nothing.
- **Library table minors DONE (2026-10-22):** M1 the title links carry `?view=` when the address names one
  (useTrailView), so the breadcrumb back keeps a toggled view; M3 the root count reads "N uncategorized titles" and
  singulars are right (librarySubtitle); M4 help says "at the top of the page" / "the collections list"; M5 rows and
  cards are named by title (+ year), the sr-only Actions header is gone; M6 a drop bumps the folder's disk count with
  its title count; M8 one arrow on the up row, a div round the cover, game-grid.tsx ends in a newline. M7 not changed
  (review: only a deploy overlap or rollback). e2e: library-table 13/13, breadcrumb/adf-browser/paging/library 22,
  collections/disk-history 19, in-collection drags 11; unit 2902/2902.
- **Redesign:** the Modern canvas (https://claude.ai/artifact/66QQLv1VK4Ye2gBNaV4F6S) now has a "Modern — inferred
  pages (draft for review)" section: 5 admin pages, Devices with the four DF1 modes + network checklist + Disk at
  startup, Upload as one staging list (the operator's unified-staging idea), the folder table, disk history/time
  machine, Settings/Preferences, sign-in/up, Help + "?" popover, search, states, phone layouts. Proposals beyond
  today's app are marked in the session summary (search inside disks, sign out elsewhere, undo on mount, ...).
  Note: the Modern design puts title actions behind a "…" menu; the shipped table uses today's icon controls.
  - **DECISION 2026-10-22 (operator): Devices keeps the ORIGINAL Modern layout with the modal dialog
    (ModernDevices + ModernDevicesModal), not the inferred InfDevicesDrives page.** The original predates DF1
    Network/any-disk, the network checklist, Disk at startup, Transfer/From-the-Amiga status and the NFC reader line;
    when the redesign is built those go INTO that layout (the DF1 section and modal-style settings), not onto a new
    page. A variant drawn that way is on the canvas for approval: "Devices v2" (four DF1 modes + network checklist +
    Transfer box inside the DF1 section; a Board settings modal with Disk at startup and the NFC reader).
  - **DECISION 2026-10-22 (operator): Disk history & time machine keeps the version already in the redesign (the
    Disk files board); InfDiskHistory is not chosen. Upload = the inferred "Upload · send & receive" page
    (InfUploadTransfer: one staging list for all three directions) -- APPROVED.**
  - **DECISION 2026-10-22 (operator): APPROVED the inferred Admin pages (Overview, Users, Invites, Scan, Firmware),
    the Library table with folders, Help + "?" popover, Sign in & sign up, Search, Empty/loading/error states and
    Phone layouts (to iterate later).** The not-chosen Devices and Disk history boards were removed from the canvas.
    Both Library boards now show the shipped paging (pager + Per page, 48 default) and the table's "↑ Library" up row
    (folders on page 1). Still awaiting review: Settings (InfSettings) and Devices v2.
  - 2026-10-22 (operator): the original Modern Upload board was REMOVED from the canvas; the approved inferred
    "Upload · send & receive" is the Upload page, and the header nav and Library now link to it.
  - **DECISION 2026-10-22 (operator): Devices v2 APPROVED (ModernDevicesV2 + its Board settings modal board); Settings
    APPROVED (InfSettings).** The shared header now has the gear icon (a Settings link) at the far right, before Sign
    out, as the app has it; the Settings page shows it active. **The redesign canvas is fully reviewed:** every
    remaining board is the design to build.

### 3cd. Amiga-upload bench closed; fw 1.20.2 RELEASED (uploads 4.6x faster, 5 s reconnect); Receive renamed Transfer (master e0e525b) -- 2026-10-21

- **Bench (A500, fw 1.19.1 seq 111):** B0 ran (keep window 2 x 16 KB, ooseq 2,920 B; 1.19.1 because the registry
  refuses rollback). B1-B5, B7, B9 PASS; B6 and B8 SKIPPED by the operator ("I trust you on that"); B10 (the A4000D)
  CLOSED 2026-10-28: the operator reports the board works on the A4000D as well. Results in `.superpowers/sdd/2026-10-19-amiga-to-web-upload/progress.md`. Rates on 1.19.1: 2.3-8.5 KB/s.
- **Found and fixed (fw 1.20.2+g68b7b8e, TEST seq 114, on the bench board):**
  - The slow uploads were TLS connection loss about every 30 s: tls_write sized writes from altcp_tls's sndbuf,
    which subtracts mbedTLS's expansion ESTIMATE; near a full buffer a 1-byte write became a 37-byte record TCP
    could not take, altcp_tls parked it in out_left and reported success, and the NEXT write's flush returned
    ERR_MEM (-112, detail -1). 1.20.1's diagnostic line proved it (`write 1 parked: out_left=37 sndbuf=1`, heap
    15 KB of 24, seg/pool fine). Fix: `tls_write_len` (src/tls_room.h, host-tested) sizes from tcp_sndbuf with a
    128 B margin, never under 512 B, and checks the queue length. Result: the 880 KB ADF in 85 s (was 392-397 s),
    no refusals, sha matches.
  - 1.20.0's first theory (lwIP heap exhaustion) was WRONG: its heap-room wait never waited. Kept anyway, with
    MEM_SIZE 24 KB (`.bss` +8,192 = 429,856), because uploads measured 15.4 KB of lwIP heap in use -- the edge of
    the old 16 KB. Cost if wrong: 8 KB of SRAM heap (low-water was 32,768 before).
  - B5: after an Amiga reset mid-upload the board retried at the idle 30 s cadence and missed Receive's 60 s wait.
    A drop with an upload in flight now retries after 5 s; on the bench it reconnected 26 s after the cut and
    resumed at 425,984; sha matches.
  - The `tls: write N parked|refused` diagnostic line stays: it should never appear now.
- **Transfer (operator 2026-10-21):** `C:Receive` is `C:Transfer` 2.1 -- `Transfer [RECEIVE]`, `Transfer SEND
  <files>`, `Transfer GUI`; window title "WebFloppy - Receive & Send"; port `webadf.Transfer`; RECEIVE+SEND with
  files is RC 10. Settings files keep their names. Install deletes old C:Receive and SYS:Tools/Receive(.info).
  Driver disk 36bce70c... (stored in the disk store 2026-10-21, read back); 6e799db5 became PREVIOUS. The source
  dir stays tools/receive and the pin file receive.sha256. FS-UAE 3.1 passed; NOT run: KS 2.04/3.2 and the A500.
- **Product name:** "WebFloppy" arrives with the new design; until then only the Transfer window says WebFloppy.
- **Transfer on the A500 PASSED (2026-10-21, fw 1.20.2):** the rollout swapped DF1 to 36bce70c 13 min after the
  Amiga's driver went quiet (reset, network left down), as R16 intends; Install copied Transfer to SYS:Tools and C:
  and removed Receive from both; `version` = Transfer 2.1; `Transfer RECEIVE SEND <file>` refused, RC 10;
  `Transfer SEND wb31.lha` stored 431,375 B in 42 s (10.2 KB/s), sha cebb95a7 matches; `Transfer GUI` shows
  "WebFloppy - Receive & Send" and received a 200,000 B file from the web.
- **1.20.2 RELEASED 2026-10-21 (operator):** seq 114 promoted by its notes; GitHub release fw-1.20.2.
- **Owed:** B10; core1 watchdog; table view (operator decides what a folder is).
- **Backlog (operator 2026-10-21):** the disk upload/download area and send/receive may share one stage area, or
  reusable parts -- brainstorm later.

### 3cc. Upload from the Amiga to the web app: Receive 2, fw 1.19.0 TEST, the From the Amiga area (master 27d7508) -- 2026-10-20

- Spec `docs/superpowers/specs/2026-10-18-amiga-to-web-upload-design.md`; plan
  `docs/superpowers/plans/2026-10-19-amiga-to-web-upload.md` (20 tasks, subagent-driven; ledger kept until the bench).
  Merged in two steps: increments 0-2 at 9b3aca8 (+ CI fix 995f9ff), increment 3 at 27d7508.
- **Shipped:** Receive 2.0 (protocol 2: `WEBADF 2 <key>`/`READY 2`, PUT/TAKE/MORE <tag> <credit> <stored>/END/DONE/NO;
  AppWindow drops, Send..., Retry failed, Trust this board; `Receive SEND <files> [TRUST]`; pin ec66deb2..., 39 KB),
  on the driver disk 6e799db5... (PAULANET_DISK_PREVIOUS 1ca4f4cb..., OLDER adds fb363d45...; stored in the disk
  store). Firmware 1.19.0 TEST: 1.19.0+gb3312e8 seq 109 (notes "TEST build -- uploads from the Amiga ..."), on the
  bench board (confirmed, board key digits 2143, devices.up_key = 2143). Migration 0047 APPLIED to production
  (amiga_uploads, amiga_upload_chunks, devices.up_key). Server: /api/device/upload (open/chunk/close), upKey on
  status; person routes /api/uploads (list, file, library, send, delete, clear); the From the Amiga card on the
  Upload page, the device card's line, help topic from-amiga; cron expires uploads; GC and org deletion know them;
  the self-host smoke uploads a file.
- **Measured:** `.bss` 421,664 (budget 432,532; dc_post's two-part send freed 11,264). 4 MB close 30 ms (256 chunk
  rows). FS-UAE 4 MB up: 73 s (68000, KS 2.04 and A500) and 17-18 s (68020). B0 NOT run: the window (2 x 16 KB)
  and the out-of-order limit (2,920 B) are the plan's defaults.
- **Rulings P1-P17** are in the plan. During execution (cost if wrong in the ledger):
  PF1 re-pin Receive per task; PF2 the driver disk rebuilt at the increment-2 checkpoint; PF3 window-derived tests;
  PF4 Clear all uses an exact microsecond cursor -- finally coalesce(stored_at, created_at), and only rows finished
  when seen are cleared, per board when filtered; PF5 housekeeping db tests; PF6 one DateStamp helper; PF7
  LIBRARY_EXT = the browser upload's set (includes .dsk); PF8 a stall answers NO offline; PF9 "Update to 1.19.0"
  shown while 1.19.0 is TEST-only; PF10 the key is saved unconditionally; PF11 stronger tests; PF16 MORE carries
  stored; PF17 `SEND TRUST` is the switch; PF18 `GUI TRUST` works; T9/T10 ABORT is legal only before TAKE and the
  last short chunk is posted only after END; the upload turn waits for an owed PONG; a resumed upload gets a
  pre-read allowance of 120 s + offset/8 KB/s (an ASSUMED 68000 CRC rate -- B5 measures it); a chunk or close 404
  is `NO gone` ("deleted on the web app"); repeated closes answer as the first did.
- **Deviations / known gaps:** an ABORT for a PUT waiting behind a backing-off outcome post is answered NO offline
  (~60 s), not cancelled; a lost open answer leaves a receiving row counting against the 500 files / 256 MB limit for
  24 h; Receive trusts the first board it meets (TOFU; the 4 digits on the web are the check; help says so); a row
  receiving when seen that then FAILS is still cleared by Clear all (no failed_at); a freshly opened tab treats a
  long-stalled row as moving for 2 min; the empty state's "update ... and use Network mode" is firmware-based only.
- **Deferred minors:** blob GC residual window between its re-read and each remove; cron's two expiry calls not
  isolated; chunk/close ignore expiresAt; library_disk_id has no FK; open/close request.json() uncapped; idle poll
  every 10 s never stops; the send-to-amiga e2e's first test times out on a cold first run (twice; re-runs pass).
- **Pillock's org is in FIRMWARE_BENCH_ORGS**, so his board is offered 1.19.0 TEST too (he presses Update).
- **Bench owed (plan "Bench"):** B0 (A2B measurement, then apply Task 11 Step 1), B1 reinstall Receive from the new
  disk, B2 three files up + sha256 + rate, B3 add to library / delete / Clear all, B4 the Shell, B5 resume (time the
  pre-read), B6 web unreachable mid-file, B7 both directions, B8 an impostor, B9 ping + heap low-water >= 20,480,
  B10 the A4000D. Release of 1.19.0 is the operator's call after the bench.

### 3cb. fw 1.18.2 RELEASED (seq 106, fw-1.18.2, master c3af634): boot diagnostics for the tester's update hang -- 2026-10-19

- Tester (Pillock, PN532 at 0x24): NTAG215 + Next Disk work on 1.18.1 (fresh NTAGs said "locked" until one was erased in
  NFC Tools, then all worked -- unexplained). Update 1.18.0->1.18.1 hung ~3 min on "applying": OLED showed progress
  bar, restart, "connecting", "no disk" (then frozen); PaulaNET disabled, NFC connected; power cycle -> up to date.
  Third reboot-related hang on his board, never on ours.
- Likely mechanism (hypothesis): after the proven reboot/buy the boot ran without a watchdog; pico-sdk 2.3.0
  hardware_i2c/i2c.c:291 has an untimed wait in the read path; a PN532 holding the bus across a warm reset could wedge
  the boot I2C scan with the OLED keeping its last frame.
- 1.18.2: boot trail in POWMAN SCRATCH0/1 + flash update trail in sector -7 (update path only, <=1 erase + 7 programs per
  update) reported as lastBoot (devices.last_boot, migration 0046 APPLIED); I2C bus clear (waits up to 25 ms for a
  clock-stretching SCL) before the scan; held bus => I2C, OLED and NFC off for that boot (no reboot loop); 16 s watchdog
  armed at the end of fw_rom_boot_early AFTER the buy (buy unchanged); PN532 InRelease while a target is listed; reader
  status in tap failures (devices.nfc_last_fail, e.g. "locked:0x14@A2"), validated server-side.
- Bench: installed and confirmed, Si512 present, 230 s with no watchdog reset, heap unchanged. lastBoot reported
  reset "power-on" for a proven reboot -- the reset-reason decode may be imprecise (minor).
- Open: core1 is not watchdog-supervised (a core1 hang never resets -- the overnight hang may be one); a held bus
  after boot can still wedge (no controller reset on runtime timeouts); flash-trail writes on core1 not limited to
  idle-drive times (possible ~1 ms flux gap once per update, unmeasured).
- Tester result 2026-10-19 15:25-15:28 on 1.18.2: update did NOT hang (progress, wifi, one restart, up to date); a fresh
  (never erased) NTAG215 wrote OK first try (InRelease likely fixed the 'locked'); no nfc_last_fail; Disk at startup
  No disk empties DF0 on power cycles, Last disk restores. RELEASED to all 2026-10-19 (operator). Not yet run: an NTAG
  sticker on an Si512 reader (CL2 path); the side arrow on our bench panel.

### 3ca. fw 1.18.1 TEST (seq 105, master f008023): NTAG21x tags + Disk at startup -- 2026-10-19

- PN532 on real hardware (Pillock, 1.18.0): detected at 0x24, MIFARE Classic 1K write/read/re-tap/resting tag all OK;
  "a little unreliable sometimes" at the edge of range; one "Tag locked" seen once. His bulk-pack tags are NTAG215
  (ATQA 0x0044, SAK 0x00, 7-byte UID) -> refused on 1.18.0 -> NTAG support built.
- NTAG213/215/216 (6657e06): both backends; Si512 cascade level 2 (SEL 0x95); Type 2 READ 0x30 / WRITE 0xA2 (pages
  4-15 only, never 0-3 or config); 7-byte UID through the session; other kinds show "Tag: not supported". No NDEF.
  PN532 status for a refused Type 2 write is undocumented (assumed: 0x01 = moved, else locked).
- Disk at startup (f008023, migration 0045 APPLIED: boot_disk default 'last', boot_id, prev_boot_id): firmware sends
  ?boot=<id> (and &ota=1 after its own update reboot); server empties DF0 on the first request of a NEW boot when
  boot_disk='empty'; the first id ever seen is a baseline only; a late id from the previous boot is ignored; DF1
  untouched. Gate BOOT_DISK_FW = 1.18.1: NEVER publish a 1.18.1 without the boot id (the NTAG-only master was not).
- Bench board on 1.18.1+g39e670f: confirmed, Si512 present, boot id recorded. Not yet done at the bench: an NTAG
  sticker on the Si512 (first real CL2), the track arrow on glass, a No-disk power cycle.
- Tester steps posted to Pillock 2026-10-19 (NTAG215 write+mount, Classic regression, No-disk power cycle).
- Pillock's board once showed "last seen 10h ago" while it had an IP; a power cycle fixed it -- not investigated.
- Vincent's board (28:cd:c1:19:49:12): I2C scan sees only 0x3c -- his module does not answer on I2C at all (mode
  switches/wiring); not yet asked.

### 3bz. fw 1.18.0 TEST (seq 104, master 02bfe14): PN532 NFC readers + track side arrow; head element removed -- 2026-10-19

- PN532 (0x24) support: nfc_reader.c is now the shared session (hold windows, Next card, arm/write/verify, events);
  nfc_si512.c is the old chip code moved unchanged; nfc_pn532.c is new (UM0701-02, cited in comments). Chip choice:
  Si512 at 0x28 first; PN532 only if the BOOT I2C scan saw 0x24 (a PN532 plugged in later needs a restart); while on
  the PN532 the Si512 is re-asked every 5 s and wins. i2c1 goes to 400 kHz once a PN532 answers (worst step 1.46 ms).
  Host-tested against test/pn532_fake.c ONLY -- no real PN532 has run it. Tester: Pillock (his board reports 0x24);
  his org was added to production FIRMWARE_BENCH_ORGS 2026-10-18; test steps posted in Discord 2026-10-19.
- Track counter: "42/79" -> "42↑79" (side 1) / "42↓79" (side 0); slash when the side is unknown. Arrows are private
  marker bytes only the counter draws; titles still draw '?' for bytes outside 0x20-0x7E. main.c always passes 79 as
  the last cylinder (extended images still show 79 -- deferred).
- Head element (id 10) removed: editor never offers it; the server strips it from layouts sent to boards and from saves;
  firmware 1.18.0 skips a stored id-10 record. Stored layouts are NOT rewritten (no migration).
- Display preview stays upright at Rotation 180 with a note (71d04ed).
- Bench board on 1.18.0+gf6141bd: confirmed boot, Si512 present at 0x28, heap low-water unchanged at 20480.
  Not yet seen on glass: the arrows. Not yet done on the bench: an Si512 tap after the refactor.
- Deferred minors: Si512 probe accepts any ACK at 0x28 (no VersionReg check); card says 0x28 when both chips fitted;
  SAK 0x28/0x38 Classic-emulating cards may read "locked" on a PN532; device-list 400 message; LHA CRC-16.

### 3by. Backlog batch merged (master 21ac3d7) + fw 1.17.0 RELEASED (seq 103, fw-1.17.0) -- 2026-10-18

- Per-user settings (c178f93, migration 0043 user_prefs APPLIED): /settings, start page, remembered library/Browse sorts.
  getUserPrefs falls back to defaults on a failed read; sort saves are serialised (one PATCH in flight, newest pending wins).
- I2C scan report (4d0b86d, migration 0044 devices.i2c_addrs APPLIED): fw 1.17.0 status carries "i2c":[..]; the card names
  what answered. Bench board reports [0x28, 0x3c].
- OLED rotation 180 + head element "40.1" (6b7ab0a, fw 1.17.0). Operator 2026-10-18: "rotation is good" on the bench panel.
  Operator: "cylinder / side works as well". Preview-stays-upright follow-up requested (web only, in progress).
- -lh1- decoder (lh1.ts, ported from LHa for UNIX 1.14i dhuf/shuf; window prefilled with spaces). -lh2-/-lh3- still refused.
- Per-user firmware.skipPassword (21ac3d7): ON only via POST /api/me/prefs/firmware-skip-password (password + shared
  step-up throttle, src/lib/step-up-gate.ts); generic PATCH refuses true. Off/failed read => password required.
- fw 1.17.0+gccb453a RELEASED 2026-10-18 (seq 103, notes promoted, GitHub fw-1.17.0); Pillock and Vincent Price asked in
  Discord to update so their I2C scan shows.
- Deferred minors: no CRC-16 check for any LHA method (corrupt same-length member accepted); device-list treats any 400 on a
  password-less update as "setting turned off"; -lh5- treats a match before byte 0 as corrupt (reference fills spaces).
- Pillock retest of "Receive is running" during long sends: confirmed good 2026-10-18 (1.97 MB delivered, rx stayed 'c').
  An earlier send queued before his Amiga booted sat at "start receive" until he re-queued; cause not established.
- Lesson: the e2e wait loop can race another agent onto PORT 3100; a run against someone else's dev server fails tests for
  features it doesn't have. Rerun alone before calling it a regression.

### 3bx. fw 1.16.1 RELEASED (seq 102, fw-1.16.1, master 7250f5e) -- the NFC "rarely detected" regression was the 3 s re-tap rule, 2026-10-18

- **Root cause (bench capture, not hardware):** reader present at 0x28, no I2C dropouts; every Next-card tap was read,
  but `NFC_REARRIVAL_ABSENT_MS` 3000 (bac4918, 2026-09-26 -- the rev B days, hence "a bit after the new PCB") made each
  re-tap 1.4-1.7 s later "still the same tap" (`nfc: held tag 734A0F29 unseen 1709 ms (still the same tap)`): 8-9 taps,
  1 step. The operator steps sets by repeated Next taps (confirmed).
- **Fix (5a18fe4):** `hold_window()` in nfc_reader.c: a Next-disk card is a new tap after 1000 ms unseen; disk tags,
  unknown tags and any tag while a write is armed keep 3000 ms. `held_next` set in `st_report`. .bss unchanged.
  Bench: 6 taps -> Next 2/6..6/6..1/6, one step each. Polls ~0.37 s apart: lifts < ~0.47 s stay the same tap, > ~0.75 s
  count. Accepted risk: a Next card parked at the antenna edge with >0.75 s dropouts steps the set.
- **Deferred minor:** no test proves `held_next` is cleared (a `|=` mutant passes); add a Next->disk rewrite + 1500 ms
  re-tap test. An unreadable Next read gets 3 s.
- Announced in the WifiFloppy thread (@Pillock), with the wiring warning (J4 = GND, 3.3V, SCL, SDA; I2C mode; 3.3 V).

### 3bw. PaulaNET LZ4: fw 1.16.0 RELEASED (seq 101, fw-1.16.0), the LZ4 driver on the disk (master 2f96980) -- 2026-10-18

**Merged 2f96980, pushed, live.** Spec `docs/superpowers/specs/2026-10-18-paulanet-lz4-design.md`, plan
`docs/superpowers/plans/2026-10-18-paulanet-lz4.md`, ledger `.superpowers/sdd/2026-10-18-paulanet-lz4/progress.md`.
Subagent-driven, 11 tasks. Task 9 (the A4000D bench) was skipped by the operator.
- **Shipped:**
  - **Firmware 1.16.0 = seq 101** (`1.16.0+gd308ab7`, registry sha `e05e83b8…`, which matches the lz4-worktree
    build). It was promoted by setting the release notes; GitHub release `fw-1.16.0` (`--github-only`).
    - LZ4 in both directions: `pnet_lz4.c` (a C codec, linked within a batch) and `pnet_pack.c` (encoding chosen per
      frame, a 500 us encode budget per batch).
    - The 8 KB hash table and all 58,496 B of new state live in PSRAM; SRAM `.bss` is 431,584 (+16, the budget is
      FULLY spent).
    - Status byte 155 = 3. The board sends LZ4 only while the last batch from the Amiga carried `0x10`.
  - **The driver variant** `PaulaNET.device 1.1-webadf-lz4`: Rob's 0afd5fa, plus `tools/paulanet-driver/webadf-lz4.patch`,
    `src/webadf_lz4.c/.h` and `m68k/lz4` (MIT).
    - Built by `tools/paulanet-driver/build.sh` (vbcc in the pinned amiga-gcc image, NDK 3.2 R4 from Aminet).
    - Pin `cbe2d797…`, 19,716 B, reproducible. Stock self-check (`STOCK=1`): `7d14d9d1…`, 12,808 B.
    - Per CPU: 68000/010 LZ4 down, RLE up; 68020+ LZ4 both ways (upload table 1,024; 4,096 on 68040+).
  - **Driver disk `1ca4f4cb…`** (reproducible on Mac and Linux), in the production store and pinned.
    - `PAULANET_DISK_OLDER` = [`fb363d45…` (Receive), `05170a83…` (Phase 3)]. All are still served and GC-safe, and
      the rollout rule is unchanged: never swapped under a running driver.
    - Help tells users to re-run Install from DF1 to get the LZ4 driver. PERMISSION.md and THIRD-PARTY-NOTICES now
      say modified builds are permitted (operator, 2026-10-18).
- **A500 bench** (68000, Rob's Receive GUI, the same files each time):

  | file | stock driver, seq 100 | LZ4 driver, seq 100 | LZ4 driver, seq 101 | seq 101 vs stock |
  |---|---|---|---|---|
  | 880 KB ADF | 140.4 s | 144.7 s | 112.6 s | -20% |
  | LHA (already compressed) | 65.5 s | 59.5 s | 62.5 s | not slower |
  | text | 97.9 s | 86.0 s | 84.6 s | -14% |
  | HTML | 10.0 s | 9.5 s | 8.2 s | -18% |

  - Wire on seq 100 with the LZ4 driver: lz4 38 / mfm 2,916 frames, `budget` counter 812, `us max` 584 avg 584,
    prep max 4,052 us. **The per-batch 8 KB PSRAM table clear used up the 500 us budget.** Fixed in d308ab7 (zero
    the table once at boot) = seq 101.
  - Wire on seq 101: lz4 687 / mfm 766 frames, 428,778 B saved on the wire, `budget` 36. Pack `us max`
    peaked at 3,537 us (a budget overshoot), prep max ~3,965 us. Late 0, dup 0, records dropped 0, every file
    delivered (CRC ok). 68000 uploads stayed RLE (lz4 in 0), as designed.
  - Stock driver on seq 100: lz4 0 / mfm 1,473, "driver stock". The early bench on seq 99 matched seq 98 (ADF
    142 s vs 140 s, build max 39 us, prep max 161 us), so the stock path did not regress.
  - The gains are below the research model (text x1.14 against x1.4): on a 68000, TCP and Receive's disk writes
    become the limit once the link is faster.
  - The variant is left installed in DEVS:Networks on the A500.
- **Rulings** (from the ledger, with the cost if wrong):
  - Pre-flight: apply F1-F18 as written. Cost: a task re-does a detail.
  - Task 6: every frame starts at an EVEN window offset on both sides (a zero pad byte, never sent, after an
    odd-length frame), so the TCP stack never gets odd addresses on a 68000. The bounce-copy alternative was
    rejected. Cost: one cross-task fix round.
  - Task 6: M1 (the open fails when allocation fails, so it now falls back to the stock driver) and M2 (buffers below
    $10000 decode slowly; MEMF_REVERSE on V39+) folded into the alignment round. Cost: a little extra work.
  - Task 6 (implementer, carry c): with Rob's compression flag off there are no LZ4 uploads (LZ4 replaces only RLE).
  - Task 7: I1 (unbounded LZ4 build on the DF1 read path) gets a 500 us encode budget; the remaining frames go MFM.
    Cost: less compression on big batches; retune the constant.
  - Task 7: Task 8 Step 6 (move the table to SRAM) is obsolete, because SRAM is full and the budget is the fallback.
  - Task 8: no per-pack hash-table clear (the encoder ignores entries >= pos and byte-verifies the rest). Cost: a
    re-pack under the same counter could differ in bytes (same frames), which was already accepted.
  - Operator: modified builds of Rob's driver are permitted; "push it all live"; LZ4 uploads ship ("Both directions
    now") without an A4000D bench.
- **Deviations from the plan:**
  - The vamos proof replaces the UAE harness.
  - vbcc instead of gcc for the driver.
  - The zero-run guard: no raw upload block carries more than 5 zero bytes, so every gap is ≤ 55 cells (the board's
    limit is 64).
  - `PAULANET_DISK_OLDER` (a list) instead of a single previous disk.
  - Rob's driver tree is only imported (`third-party/paulanet/src`, unchanged), and `device.c` is unpatched.
  - Task 5 used the m68k/lz4 crosstools image.
  - Task 11 put the Rob drafts in the session scratchpad, not in `tools/paulanet-driver/pr/` (controller).
- **Deferred minors** (ledger "minor (deferred)" and the final review):
  - T1: `diff -r` cannot see ignored files; `src/.gitignore` holds only our un-ignore lines.
  - T2 M1-M6: a test wraps when the encoder returns 0; no test puts the window after dst; entries are not validated;
    the decoder is laxer than liblz4 at block end; an unused include; the bit-exact test compares C with itself.
    Also: ASan in CI on ubuntu is unverified on the runner kernel.
  - T3 M1-M5: the fuzz never nears the window end and never asserts an LZ4 frame; no test puts a plain MFM frame in a
    `0x10` batch; `pnet_lz4.h` still says it builds alone.
  - T4: m1 (main.c re-pack/shrink has no host test), m3 (`saved` only checked > 0), m5 (prepare bus-faults if `g_lz4`
    were not PSRAM-backed).
  - T5 M2: the byte-access trace covers the gcc build, not vbcc; the A500 ran the vbcc binary cleanly.
  - T6: M3 (CI fetches the NDK from Aminet on every run); M5 (a board losing LZ4 mid-session drops 68020+ uploads for
    up to 5 s, and TCP resends); M6 (Rob's odd-length RLE pad bug, below).
  - T10: M2 (the generic card no longer says an older disk lacks Receive); N2 (route tests exercise only `fb363d45`);
    N3 (Rob's binary is unused in third-party, kept as a reference). Network help is at 257/260 words.
  - Final review M3: the driver<->board agreement tests (`tools/paulanet-driver/test.sh`, `m68k/lz4/test.sh`) run only
    on the Mac, not in CI. M5: the LZ4 block is allocated before Rob's chip `packetBackup`, so on a tight 512 KB
    machine it can fail an open that would have succeeded.
- **Known limit (F5):** after a swap to Rob's stock driver while the board is running, his first read can get one LZ4
  batch. He acks it and drops its frames, and IP resends them.
- **Rob's odd-length RLE pad bug (in his stock uploads too):** `paulaNetAddPacket` writes the pad 8 bytes early and
  advances 2 bytes too far, so the board drops the rest of the batch after an odd RLE frame. Following the brief, it
  is not in PR 1's code; PR 1's description reports it and offers it as a second commit.
- **The two Rob PRs: drafts, NOT opened, NOT pushed.** They are in a fresh clone of RobSmithDev/PaulaNET
  (origin/main still 0afd5fa) at
  `/private/tmp/claude-501/-Users-sfs-Devel-webadf/675c185f-947c-4752-b904-7630c037fa06/scratchpad/robpr/` (the
  scratchpad: copy it out before it is cleaned). Commits carry no attribution trailers (F17, intended).
  - PR 1, branch `webadf/rle-to-mfm` (4ce67b2): always MFM toward the Amiga. Built with his CMake (pico2_w,
    pico-sdk 2.3.0 against his 2.2.0), with no new warnings; not run on hardware. Files: `0001-rle-to-mfm.patch`,
    `1-rle-to-mfm.md`.
  - PR 2, branch `webadf/lz4` (1615d14): LZ4 in NetDevice, plus `LZ4.md` and `LICENSE-lz4`. Built with his Makefile,
    19,704 B (his `version.h`). Files: `0002-lz4.patch`, `2-lz4.md`.
  - Both patches `git apply --check` cleanly on 0afd5fa. The operator decides whether to open them (spec §1).
- **Owed:**
  - **The A4000D bench (Task 9):** 68020+ LZ4 uploads ship proven only under vamos (68020 and 68040; vamos has no
    68030). Downloads, uploads and a sha256 round trip are owed, plus whether raw `0x4000` uploads misread; if they
    do, switch to `0xC000`, which the board already accepts.
  - The variant against fw 1.15.0 (byte 155 = 0) on hardware: Task 8 Step 7 was skipped because the board refused
    the downgrade (`would_roll_back`). Code review covers it.
  - M1's low-memory open, MEMF_REVERSE on real V39/V40, and an open on KS1.3/2.0.
  - CI's live Aminet NDK download: cache it, keyed on `ndk_sha` with `PAULANET_NDK_CACHE`, when it first flakes.
  - The Rob PRs (above).
  - Clean-up: the `.claude/worktrees/lz4-bench` and `lz4` worktrees (the `lz4` one holds the only local NDK cache,
    `tools/paulanet-driver/.cache`).

### 3bv. PaulaNET Phase 4 increment 3: the web sends; Receive on the driver disk; pairing names; IP fix on master for 1.16.0 -- 2026-10-18

**Merged b6e4960, pushed, live.** Plan `docs/superpowers/plans/2026-10-17-paulanet-phase4-increment3-web-send.md`
(spec `docs/superpowers/specs/2026-10-16-paulanet-phase4-send-to-amiga-design.md`), subagent-driven, 13 tasks.
- **Shipped:**
  - Pairing asks for a board name: migration 0041, `pairing_codes.name`.
  - `/api/transfers` routes: upload a file, list, cancel, retry, and `from-disk`.
  - A "Send to Amiga" column on the Upload page.
  - A Send button on each Browse row (a file, or a folder with everything in it) and "Send .adf to Amiga" on the title page.
  - A card line ("N delivered · Receive not running"), and help text.
  - The server keeps the Amiga's last IP (migration 0042, `devices.net_amiga_ip_last`) and sends it as `xfer.ip`.
  - Firmware 1.16.0 seeds its Amiga address from it after a reboot.
- **New driver disk:** `fb363d45…aa287`, with Receive; it builds reproducibly with `tools/paulanet-disk/build.sh`.
  Uploaded to the production store 2026-10-18.
  - **Rollout (R16):** DF1 keeps the old disk (`05170a83…`, still served and GC-safe) while the driver was heard
    within 10 min, so a disk never changes under a running driver.
  - **Self-host (F19):** the image bundles only the new disk. An existing install still has the old one in its
    store; a fresh install never needs it.
- **Final review (opus):** 1 Important plus 9 minors.
  - I1 fixed, plus m1 re-graded to Important and fixed (c5bf643):
    - **I1:** expired rows no longer count against the 32-file / 16 MB limits.
    - **m1:** a folder with a path longer than 255 bytes is refused whole, so nothing is queued half-way.
  - **Deferred minors:**
    - m2: a folder over the limits on its own is told "wait for some to arrive";
    - m3: a seeded address is reported as heard and refreshes `net_amiga_ip_last`;
    - m4: `?board=` from the card link is not shared with the disk pages;
    - m5: the picker and the buttons can disagree when storage throws;
    - m6: the Upload panel can stick at "Reading the queue…" on a 404;
    - m7: folders dropped on the Send zone get a misleading message;
    - m8: concurrent uploads can pass the limit check together;
    - m9: `listTransfers`' limit of 100 can hide a waiting row.
  - **Task 12 minors:** the own-IP check runs against `s_board_ip`, which is 0 early on; the parse accepts
    broadcast, loopback and multicast addresses; a refused hint takes the lwIP lock on every pass.
- **Rulings:**
  - Task 4: retry also recovers a lapsed `sending` row.
  - Task 6: the 7th react-hooks/purity lint error (`Date.now()` in a server page) stands; master already had 6.
    **`pnpm lint` is red on master: 7 errors, a repo-wide decision for the operator.**
  - Task 10: a 10-min quiet window instead of the brief's 120 s.
  - Final: m1 re-graded.
  - R1-R18 are in the plan.
- **Verification:**
  - vitest 2605/2605, tsc clean, build OK, test:db 24/24.
  - e2e on :3100: 3a 18/1 skipped, 3b 24 + 2 that passed alone, 3c 47 + 36, 3d 50 + 13, 3e (mobile) 18. The 3b
    flake is `disk-drag-drop.spec.ts:354`, which passed alone at 29.4 s of its 30 s timeout: raise that timeout.
  - docker-smoke PASS, including "PaulaNET disk OK" with the new digest.
  - Migrations 0041 and 0042 are on production (columns verified).
- **Production check, 2026-10-18 ~01:30, with the Amiga off:**
  - The Upload page shows "To Device 28:cd:c1:19:6a:38 · online" and "The Amiga does not answer".
  - The card reads "✓ Driver disk: in DF1" (driver quiet 141 min, so the new disk is served).
- **The bench board's name is the default "Device 28:cd:c1:19:6a:38"**, re-paired 2026-10-16 (self-host work).
  `.fw-target.mts` (untracked) now selects it by MAC address.
- **TEST build: `1.16.0+g45a940f` = seq 97, notes "TEST build -- …" (read back).**
  - Installed with the Amiga off and confirmed in about 80 s.
  - Serial log at +95 s and +140 s: `pnet: l2 amiga 172.16.10.237 … from amiga frames 0`. **The seed works:** the
    board has the Amiga's address with the Amiga off.
  - `heap 20480`: the known R11 floor (the DF1 buffer is in .bss). 1.12.x read 28,672. Watch it during the bench.
    Not promoted; 1.16.0 releases with the LZ4 driver work.

**Bench owed (A500; the operator is fine with long on-time, 2026-10-18).** Board on 1.16.0 TEST:
1. **Reinstall:** open DF1, double-click Install.
   - `SYS:Tools/Receive`, its icon and `C:Receive` exist, and Install says "Copied Receive to SYS:Tools and C:.".
   - Run Install a second time: same result, eth0 untouched.
2. **Start Receive** from its icon and choose `DH0:Downloads`. Within 75 s the Upload page says "✓ Receive is
   running on the Amiga".
3. **Send three ways:**
   - an LHA archive from the computer;
   - a folder from Browse;
   - a whole disk from the title page.

   Each reads "Delivered · saved as …"; check the sub-paths, and the protection bits and comment with `list`.
4. **Queue while Receive is closed:** the page says "Start Receive", the card says "1 file waiting · Receive not
   running", and the file arrives once Receive starts.
5. **Cancel a waiting file:** send two 880 KB ADFs and cancel the second while the first moves.
6. **Cancel mid-file at about 30 %:** the row reads Cancelled, no `.webadf-rx` is left, and the next file still
   arrives.
7. **A 200-byte path:** `pnpm send:queue`. This writes production, so ask first.
8. **The Shell form:** `Receive TO RAM:` and Ctrl-C.
9. **Ping the router during an ADF transfer:** note the times and the transfer's duration.
10. **A phone:** send a file from the Upload page.
11. **The IP gap:**
    - With Receive running and no `ping`, run `wf reboot` and don't touch the Amiga.
    - A send must arrive, with `pnet: Amiga address <ip> from the server` and `xfer: receiver connected` in the
      log.
    - Afterwards DF0 mount, Next and the card work as before.

**Bench results, 2026-10-18 morning (A500 via the PiKVM; operator: long on-time is fine).**
- **Bug found and fixed: about 28 s per file.**
  - A 20-file folder (`Monitors/`) took 9 min on seq 97. After each delivery, `as_has_work()` ignored a
    READY engine with a LIST to forward and a NEXT to offer, so core1 started a 25 s long poll before the
    next file.
  - Fixed with a test (`next_file_follows_without_a_long_poll`, RED→GREEN) in a54fda5, merged as c860f2f.
  - That fix is TEST `1.16.0+ga54fda5` = **seq 98**; notes start "TEST build" (read back). Installed via
    Ctrl+Alt+Del and confirmed in 60 s.
  - On seq 98, `Keymaps/` (26 files) arrived **about 2.8-3.3 s apart**.
  - Heap low-water stayed at 20,480 throughout, with no fault or revert.
- **The A500 here has no DH0:** its hard disk volume is `Workbench` (SYS:), so the folder used is
  `SYS:Downloads`.
- **Results, by step:**
  1. Install: PASS, run twice. Receive went into `SYS:Tools` (with its icon) and `C:`; eth0 was left as it was.
  2. Receive from its Workbench icon: PASS.
     - The window opens; the stack is fine.
     - The old saved folder showed "Folder not found" until Save, then "Saved. Listening on port 6800".
     - Within the next 3 s the page read "✓ Receive is running on the Amiga".
     - The folder is saved in ENVARC: and survived a reset.
  3. Sending three ways: PASS.
     - `SnoopDos.lha` (137,323 B) from the computer.
     - `Monitors/` (20 files) from Browse; the sub-path was kept.
     - `amiga-wb31_storage.adf` (901,120 B) from the title page, in about 130 s (≈6.8 KB/s, RLE).
  4. Queued while Receive was closed: PASS. The page said "Start Receive on the Amiga", the card "1 file
     waiting · Receive not running", and the file arrived once Receive started.
  5. Cancel a waiting file: PASS. The row reads Cancelled on the web and it left Receive's list.
  6. Cancel mid-file at 29 %: PASS.
     - Web: Cancelled. Receive: "failed: connection".
     - No `.webadf-rx` and no partial file were left.
     - The next ADF arrived in full (884,736 B sent; 140 s while pinging).
  7. 208-byte path: PASS (operator said yes). `pnpm send:queue` put it in seven nested folders, delivered in seconds;
     the Upload page shows the saved path whole; `list ... all` shows `p.txt` 29 B under Folder6.
  8. Shell form: PASS. `Receive TO RAM:` printed "Board connected", then `shell-form.txt  29 bytes  OK`;
     Ctrl-C printed "Stopped.".
  9. Ping to the router during an ADF transfer:
     - During: 874-1,617 ms (avg 1,005).
     - Idle: 164-252 ms (avg 206), 0 % loss.
  10. Phone: PASS (operator's phone, 09:03): a 3,492 B file was delivered 3 s after it was queued.
  11. The IP gap: PASS.
      - After `wf reboot` (Amiga untouched) the log read `pnet: Amiga address 172.16.10.237 from the server (not
        seen since boot)` at 15.9 s and `send: receiver connected` at 20.2 s.
      - A file was delivered at once.
      - Afterwards DF0 mount (Storage3.1), Next (to Extras3.1) and the card ("101 delivered · Receive running",
        "Driver: talking") all behaved as before.
- **Seen in passing:**
  - The board's OTA reboot during an Amiga boot gave the requester "PaulaNET has a read error on disk block
    996"; Retry cleared it.
  - Receive's window cuts long names ("queued-while-closed.tx"); the file on disk is whole.
  - Re-opening /devices by client navigation once showed a stale card (old fw, old disk); a reload was correct.
- **Owed with LZ4 (operator, 2026-10-18):** check that LZ4 does its job on both binaries and text. Send an
  ADF, an LHA and plain text files with the LZ4 driver and compare bytes on the wire and time against today's
  RLE baseline (an 880 KB ADF in about 130 s).

**Open:** the two Rob PRs (RLE fix; LZ4 with the per-CPU table), the LZ4 driver variant and 1.16.0, and lint.

### 3bu. fw 1.15.0 RELEASED (seq 96, fw-1.15.0, master 9fa2cff) -- send-stall root cause fixed, 2026-10-17

**Increment 2 (send to Receive) bench, and the stall.** After a delivery the board->Amiga link froze. A day of
board-side instrumentation (debug builds seq 87-94, branch since deleted, last commit 5a1b2d7) ruled out start
timing, INDEX, frame count and the board's ack path. A debug build of Rob's driver (per-outcome counters behind a
"PaulaNET.debug" semaphore + a PNStats tool; source in the session scratchpad robfw/PaulaNET-debug, built with the
pinned stefanreinauer/amiga-gcc image -- `vc` on this Mac is the Vercel CLI, not vbcc) showed every full-length read
of a stuck batch failing its CHECKSUM (640/640; sync found at 96-111 B, so timing was fine). Cause: frames toward the
Amiga were RLE sent RAW -- zero-bit runs up to ~30 cells (MFM: 3), which the Amiga misreads. **Fix (c49bccc):** frames
toward the Amiga are always MFM-encoded (size bit 15; Rob's driver decodes it); a batch holds at most 5 MTU frames.
Bench with Rob's unmodified driver: 8/8 + 4/4 back-to-back sends at 28-35 s, post-delivery included. Rob's own Pico
firmware sends raw RLE too: operator wants TWO PRs on RobSmithDev/PaulaNET (the RLE->MFM fix; LZ4 with a per-CPU
direction table), Rob decides (memory: paulanet-lz4-own-driver-decision).

**Also in 1.15.0** (all merged + pushed today): disk-set OLED names (server, e0be082: volume name, else file name;
backfill applied, 74 labels), the OLED disk line without "Disk" ("3/13 Locale", b7efa38; live-display boundary 1.15.0),
optional status icons per layout incl. a filling-floppy download icon (5bcfecb, Discord suggestion), the activity LED
as a drive light (0527884), and an in-place disk swap shows the drive EMPTY for 1 s so "Please insert volume"
requesters close by themselves (1678987; A500 verified: requester closed with no input, log "swap: DF0 shown empty
for 1000 ms" then "new disk inserted").

**Incident (mine):** firmware rows seq 86-95 were published with notes not starting "TEST build", so every org saw
them; another org's board ("WebADF 1", chris.appleton's library) installed debug 1.14.0+gaad30b5. Notes fixed in the
DB; that board is offered 1.15.0. Rule: bench notes MUST start "TEST build" (releaseVisibleToSql) -- verify after
publishing.

**Product gap found (open):** after a board reboot the board forgets the Amiga's IP until the Amiga transmits, so a
send to an idle Amiga waits. Bench workaround: `run >NIL: ping -i 10 <board ip>` on the Amiga. **Next:** increment 3
(web send UI + Receive disk) -- the operator tests Receive end to end only once the web app can send. Ledger:
.claude/worktrees/send/.superpowers/sdd/2026-10-16-paulanet-phase4-board-and-queue/progress.md.

### 3bt. PaulaNET Phase 4 increment 1: Receive (the Amiga side) -- branch feat/receive, 2026-10-16

**What.** (spec `docs/superpowers/specs/2026-10-16-paulanet-phase4-send-to-amiga-design.md`, plan
`docs/superpowers/plans/2026-10-16-paulanet-phase4-receive.md`, `tools/receive/README.md`.) Phase 4 = send files from
the web app to the Amiga: the board connects to the Amiga's TCP 6800 and streams files from a server queue (spec §1-2).
Increment 1 is the Amiga program **Receive**: a portable C core (CRC-32, name rules, protocol), a POSIX host build, the
Amiga Shell form (`TO/K,SAVE/S,GUI/S`) and a gadtools window (folder + Choose…/Save to `ENVARC:webadf/ReceiveDir`,
status, receiving queue). Kickstart 2.04+, 68000, intuition/gadtools/asl/dos/bsdsocket only. Binary 23,840 bytes,
sha256 in `tools/receive/receive.sha256`, built deterministically by `tools/receive/build.sh` (amiga-gcc 6.5.0b image
pinned by digest).

**Verified.** Core host tests 86 checks. POSIX build x fake board: 14 shared scenarios (collision, Latin-1, bad CRC,
`..`, empty, protection + comment, 4 MB, dropped connection, junk on the port, a second connection gets busy, LIST)
plus no-space and vanished-folder. **FS-UAE (bsdsocket emulation) on Kickstart 2.04 (A500+), 3.1 (A1200 ROM 40.68,
68020) and 3.2 (A500, 68000): 16/16 each** -- incl. case-insensitive collision (`HELLO.TXT` -> `HELLO_3.TXT`), the
`s` bit and comment (`.uaem`), ENVARC: SAVE; 4 MB in 73 s emulated A500, 18 s A1200. 2.04 full floppy -> `ERR space`.
Window screenshots on 2.04 and 3.1 (queue: receiving NN %, waiting, done). **Not exercised:** the window's
**Choose…** (asl) and **Save** -- no input into FS-UAE from here; on the bench list. No A500 3.1 ROM on this machine:
3.1 on a 68000 is the real A500's job.

**Rulings:** temp file `.webadf-rx` per folder (not `.rx<id>`: 30-char limit); error code `size` added; the PaulaNET
disk is NOT changed in increment 1 (its sha switch needs a rollout plan -- increment 3); the fake board's OK timeout
scales with size (an emulated A500 needs >60 s for 4 MB); both front ends read the open connection before accepting
(a fast reconnect otherwise got `busy`); FS-UAE targets 204/31/32 (no A500 3.1 ROM).

**Final review (opus) and fixes:** RAM: (the default folder) refused every file -- its handler reports itself full;
now free RAM is the limit (FS-UAE RED->GREEN). A silent peer (a rebooted board, a scanner) held the slot for ever;
dropped after 75 s. Temp-path overflow corrupted a comment; refusals now reach the window/Shell; 32-bit sizes only;
32 KB stack via StackSwap; the window stays open to say it cannot listen; Save applies even if ENVARC: is read-only.
FS-UAE 3.2 must boot the 3.2 Workbench (icon/workbench.library from ModulesA500_3.2 into Work:Libs) -- the operator
spotted the mismatch. Regression after fixes: 204/31/32 16/16, RAM: and full-floppy pass. Deferred minors in the
ledger summary below.
- Deferred minors: put() drops reply parts if its 1 KB buffer fills; an ejected floppy folder shows "Please insert
  volume"; OFS free space ~5% high; the asl requester pauses receiving; receive.yml path filter misses harness.h,
  package.json, vitest.config.mts.

**A500 bench (2026-10-16, real hardware, Kickstart 3.1, 68000, via the PiKVM; the Mac played the board over the
LAN to the Amiga's PaulaNET address 172.16.10.237).** Test disk ReceiveTest (Receive + a tool icon) uploaded to the
operator's library and mounted in DF0; DF1 Network (the card's "Other DF1 drive: detected" was a false positive --
operator confirmed no second drive; confirmed through the card's switch-on-anyway). Shell `Receive TO RAM:`: Hello.txt,
mods/axelf.mod (58 KB), Hello_2.txt (collision), Café.txt (é intact), Script (`-s--rwed`, comment "sent by webadf"),
Bad.bin refused `checksum mismatch`, no temp file left -- **RAM: fix proven on hardware**. **Workbench start** (double-
click the icon) opened the window on RAM:; **Choose…** opened the asl drawers-only requester (V40 honours it), picked
RAM:mods; **Save** -> "Saved. Listening on port 6800". Queue shown live (receiving 73 %, waiting, done); 200 KB +
40 KB + 3 B + an 880 KB ADF all `done`, 13-14 KB/s (Mac Wi-Fi -> board radio -> PaulaNET; increment 2's board sends
locally). Bench items "Choose/Save" and "3.1 on a 68000" are closed.

**Owed:** increment 2 (firmware 1.14.0: the board connects to the Amiga and streams from the server queue; the
transfers table, routes, GC), increment 3 (web: drop zone, Browse -> Send, Send .adf, card queue, help; Receive onto
the driver disk + Install, and the disk-sha rollout), then the A500 bench (spec §7).

**Parked (operator, 2026-10-16): server settings from a file in BOOTSEL mode**, a shorter path than `wf server set` for
less experienced self-hosters. A plain key=value text file can't work: the RP2350 boot ROM's drive only takes UF2s.
The idea is a settings UF2 in the ABSOLUTE family (as the install UF2 already is; partitions.json lets the bootloader write
unpartitioned flash) carrying key=value text (`server=`, `tls=`) into a reserved sector. The firmware applies it at
boot like `wf server set` and then erases it. A self-host's Devices page would offer it pre-filled, ideally merged with
the install UF2 into one file. Unknown: whether the ROM reboots after a data-only UF2. A spike on the bench board answers it.

### 3bs. Self-hosting 1.1.0 accepted: OMV install end to end, full e2e against a container -- 2026-10-16

**OMV acceptance (web-1.1.0, image `latest` = sha-9be42dc).** Fresh install from `docs/self-hosting.md` on the OMV box
(172.16.10.11, folder `/srv/dev-disk-by-uuid-8c71e731-.../webadf`, WEBADF_URL=https://172.16.10.11): clean first start,
PaulaNET disk stored; TOSEC fetch on Linux 7 DATs / 55,932 entries in 20 s; firmware import 13 releases (seq 50-85),
board card "fw 1.13.0 · up to date"; the board paired to it, P1Smoke mounted on DF0 and the PaulaNET disk on DF1
(Network) both appeared on the A500's Workbench. Then DF1 Off, `wf server clear`, board re-paired to production (online).
**The OMV install is KEPT running** for the deferred test: an OTA update offered by a self-host, at the next real
firmware release (operator's choice).

**Full e2e against the container stack (Mac, project webadf-e2efull, own DB on :55445 -- production never touched).**
500 tests: first pass 490/7/3 (pass/fail/skip) in 11 chunks; after one harness fix and reruns 495/2/3. **No product bug
in self-hosted mode.** Remaining 2: `tosec-scan:284` (the upload's title sweep finishes before the test sees the
"before" state -- outcome correct) and `mobile:706` (fails 5/6: the drag library swallows clicks within 50 ms of a drop
and the production build opens the dialog that fast; spec needs a ~100 ms wait before tapping Cancel). Flaky, pass
alone: `disk-sets:312`, `live-state:196`. Harness (branch `test/e2e-docker`, fe5f66e, unmerged, unpushed):
`scripts/docker-e2e.sh up|run|down`, SUPERADMIN_EMAILS gets admin@example.test, the test process shares the stack's blob
folder and auth secret, every other `.env.local` production variable exported empty; `e2e/admin-helpers.ts` paces
admin sign-ins (production-mode auth rate limit gave 429s).
**Follow-ups:** the two PaulaNET driver-disk specs still skip "not in a fresh store" though the image ships the disk
(both pass unskipped); title sweeps log a full stack per row whose disk file is missing (213 lines, fixtures) -- one
line each would do; every sign-up waits a fixed 4 s for a rate-limit message (~20 min per full run).

### 3br. Self-hosting P3: parity -- merged 9ea7c85 2026-10-16; first production runs verified

**What.** (spec `docs/superpowers/specs/2026-10-16-selfhost-p3-parity-design.md`, plan `docs/superpowers/plans/2026-10-16-selfhost-p3.md`.)
- **Firmware import** `GET /api/cron/firmware-import` (daily 02:15 UTC, both deployments): lists `fw-*` releases of
  `WEBADF_FIRMWARE_REPO` (default stefanskotte/webadf, anonymous GitHub API), keyed on the exact **version** (a republished
  semver is imported), verifies like a board (`src/lib/firmware-verify.ts`: sha256, signatureFormat 2, known key from
  `src/lib/firmware-keys.ts` pinned to `fw_pubkey.h` by a test, ed25519 over `firmwareManifest`, board-identical field
  rules, bench-build markers refused regardless of notes), keeps the manifest's own sequence (`importRelease`), waits until
  a super-admin exists. `firmware:publish` now writes `notes` and `security` into manifest.json (unsigned -- documented).
- **TOSEC fetch** `GET /api/cron/tosec-fetch` (monthly, 2nd 05:00 UTC): newest tosecdev.org release -> Complete pack
  (96 MB, streamed to /tmp) -> only the 7 `TOSEC/Commodore Amiga - * - [ADF]` DATs -> `importDat`, skipping a DAT already
  complete at that version (row count == distinct rom names), state in `tosec_fetch` (migration 0039), shown on
  /admin/scan. A failure records `TOSEC fetch failed: ...`; manual DAT upload remains.
- **PaulaNET disk bundled**: Docker stage `python:3.9-bookworm` + amitools 0.4.0 runs `tools/paulanet-disk/build.sh`
  (fails unless the sha matches the pin); ctl stores it on start (never fatal).
- **OpenRetro** stays an admin upload (its sync API is unpublished); docs say so. User agents name the install's origin.

**Verified.** Mac stack: 13 releases imported (sequences = manifests), TOSEC counts = production's per set, PaulaNET
served with the pinned sha. **Production (operator-approved): migration 0039 applied; first runs pressed in Vercel:
firmware-import `{"imported":[],"skipped":[]}`; tosec-fetch "imported 2025-03-13 (0 new DATs, 7 already present)";
blob match state unchanged (179 checked / 55 TOSEC before and after).** CI built and smoked the image (edge).

**Rulings:** pre-flight none; I4-style root checkWritable n/a; `python:3.9` build-only stage accepted (pin by digest
later); bundled-disk store failure is logged, not fatal; per-OS FS-UAE paths not documented (not recorded anywhere);
TOSEC stays monthly; migration before deploy. **Deferred minors:** zip CRC/bounds (fail closed), completePackLink first
match, first 100 releases only, orphan blob on a sequence conflict, a manual publish racing an import, DAT parsed twice,
abort test asserts a signal only, has() stat-only. CRON_SECRET is not in `.env.local` (sensitive on Vercel): run crons
from Vercel -> Settings -> Cron Jobs -> Run.

### 3bq. Self-hosting P2: the container -- merged bdc84e7 2026-10-16; image on GHCR (multi-arch); OMV acceptance passed

**What.** (spec `docs/superpowers/specs/2026-10-15-selfhost-p2-container-design.md`, plan
`docs/superpowers/plans/2026-10-15-selfhost-p2.md`, subagent-driven, 9 tasks; user docs `docs/self-hosting.md`.)
`compose.yaml` + `.env.example` at the repo root: `setup` (one-shot, root: checks, secrets, Caddyfile, folder modes),
`db` (postgres:18), `app` (`docker/ctl.ts start`: checks -> wait for db -> locked migrations with a pg_dump backup
first when something is pending -> first-admin invite line -> Next standalone server), `scheduler` (same image,
crons read from `vercel.ts`), `caddy` (`--watch`; internal TLS for the WEBADF_URL host with default_sni/fallback_sni
and a catch-all :443 site, or Let's Encrypt for WEBADF_DOMAIN; only 443 published). Required `.env`: `WEBADF_URL`
(or `WEBADF_DOMAIN`) + `WEBADF_ADMIN_EMAIL`; no secrets in `.env` (generated into `data/secrets/`). One data folder
(`postgres blobs caddy secrets backups`). `BLOB_GC_DELETE` defaults to 1 in the container (parity).
Pure logic in `src/selfhost/*` with unit + db tests; `scripts/docker-smoke.sh` (first start, recreate, IP URL,
other host, pg_dump, refusals) and `scripts/docker-e2e.sh` (specs against a stack).
**CI** `.github/workflows/image.yml`: native amd64 + arm64, amd64 smoke gates the push, `edge` + `sha-<7>` per master
push (edge only if still master's head), `web-X.Y.Z` tag retags that commit's image as `X.Y.Z` + `latest`.
App changes that reach Vercel: `/api/health`, sign-up prefills `?invite=` (server searchParams), origin warn-once
(inert without WEBADF_URL), auth route wrapper.

**Verified.** Mac (arm64): smoke, docker-e2e 22 pass, operator browser check. CI amd64 smoke on real Linux (first run
failed in the smoke script itself: host write into root-owned data/caddy; fixed b968b26). **OMV acceptance
2026-10-16** (172.16.10.11, data on a /srv share): first start FAILED -- the share's default ACL (`other::rw-`, no x)
made data/postgres and 18/ untraversable for postgres (uid 999), restart loop "mkdir: cannot create directory
'/var/lib/postgresql'"; fixed in setup (7448ce9: `preparePgDir`/`ensureTraversable`) and proven by `pull && up -d`
restoring broken modes. Then: first admin via the logged link, upload, About = Self-hosted, **bench board** paired to
https://172.16.10.11 (`wf server set`, `tls noverify`, `wf reboot`, portal) and mounted P1Smoke (IN THE DRIVE), Postgres
restart, wrong-owner blobs refusal + recovery by `up -d`. Board returned to webadf.vercel.app (`wf server clear` +
portal + pairing). OMV test stack removed. OMV has no curl: docs show wget.

**Rulings** (operator saw them): scheduler imports vercel.ts crons (no shared module); in-image `next build` uses a
never-connected dummy DATABASE_URL; checkWritable only as uid 1000; BLOB_GC_DELETE=1 default; dumps 0600; health
route unauthenticated `select 1` accepted; BASE_URL disables Playwright's webServer; no deferred minor blocks merge.
**Deferred minors** (selection): secrets crash window; cron dom AND dow; pgEnv drops sslmode/IPv6 brackets; no lock
timeout/log; bootstrap invite 365 d and a stranger's first sign-up spends it (documented recovery via
SUPERADMIN_EMAILS); superseded CI runs get no sha- manifest (tag -> "build master first"); sign-up 3/10 s rate limit
in production mode (docs); the board now has one more stale device row in production (3bn follow-up).
**P3 next:** firmware releases import, PaulaNET driver disk (503 on self-hosts), TOSEC/Demozoo/OpenRetro data.

### 3bp. Self-hosting P1: runs without Vercel or Neon -- merged 8ff594b 2026-10-15; production now on node-postgres

**What.** (spec `docs/superpowers/specs/2026-10-15-selfhost-p1-runs-without-vercel-design.md`, plan
`docs/superpowers/plans/2026-10-15-selfhost-p1.md`, subagent-driven, 7 tasks.)
- **One DB driver everywhere:** `pg` Pool (max 5, idle 10 s, `attachDatabasePool` on Vercel, an `'error'` listener so a
  dropped idle client never crashes the instance) + `drizzle-orm/node-postgres`. `db.batch()` is gone: all 10 sites use
  `atomic(tx => [...])` (`src/db/atomic.ts`). Client components must never import a module that reaches `@/db`
  (`src/lib/client-bundle-boundary.test.ts`; the e2e caught three, fixed 64cfb60). `next build` is the real gate.
- **Versioned migrations:** `pnpm db:migrate` (replaces `db:push`, which is REMOVED -- it dropped trigram indexes),
  `db:baseline` (dry run unless `--apply`), `db:schema-diff`. drizzle/0000-0038 replay from zero to production's schema
  exactly (diff 0 lines). **Production's journal was written 2026-10-15 with operator approval: 39 rows, last
  created_at 1792058351926; `db:migrate` against production then said "up to date".** New schema changes:
  `pnpm db:generate` then `pnpm db:migrate`.
- **Pluggable blob storage** (`src/lib/storage/`): Vercel Blob when `BLOB_READ_WRITE_TOKEN` is non-empty, else local disk
  under `STORAGE_DIR` (default `./data/blobs`); on Vercel without a token it throws (never silently local).
  `firmware:publish` refuses local storage without `--allow-local-storage`. Local uploads go through
  `/api/blob-upload/<key>?exp&max&sig` (HMAC, key HKDF'd from `BETTER_AUTH_SECRET`; 403/413/400 like Vercel Blob).
- **Local dev/test DB:** `pnpm db:dev start|reset|stop` (container webadf-pg :55432); `pnpm test:db` needs
  `TEST_DATABASE_URL`. **Fully local e2e:** `bash scripts/e2e-local.sh [specs]` (own container webadf-pg-e2e :55433,
  temp storage, refuses a busy :3100).
- **Env:** production/preview/development `DATABASE_URL` now `sslmode=verify-full` (operator-approved; pg warned that
  `require` changes meaning).

**Verified:** unit 2316/2316; e2e on Neon+Vercel Blob 497 pass/1 skip; fully local 495 pass/3 skip (2 PaulaNET
driver-disk downloads, P3); local run proven not to touch production; preview smoke (sign-in, library, dropzone upload,
files page, mount on the bench board -> IN THE DRIVE) with 0 runtime errors. The test disk **P1Smoke** is in the
operator's library (mounted on the bench board) -- delete when convenient.

**Rulings / deferred (full list in the P1 report to the operator):** pool max 5 has no `connectionTimeoutMillis`
(contention queues; watch device-status/firmware latency); scripts that `getDb()` without `closeDb()` linger ~10 s;
local backend sidecar/fsync ordering minors; upload URLs use `BETTER_AUTH_URL`'s origin (P2 must check it);
missing `BETTER_AUTH_SECRET` -> 500 on the upload route; e2e teardown blob-GC abort seen once, cause unknown (now logged).
**P3 items found:** the PaulaNET driver disk has no self-host path (503 on `/api/paulanet-disk`).

**Next:** P2 (Dockerfile, compose with Postgres + app + Caddy, start-up checks, migrate on start, scheduler, first-admin
bootstrap, GHCR multi-arch, test on OMV 172.16.10.11).

### 3bo. About page (the header's (i)) -- merged aad7cef, live 2026-10-15; the card's Custom server line removed

**What.** `/about` for every signed-in user, scoped to their org: web-app commit + build time (fixed at build in
`next.config.ts` `env`: `VERCEL_GIT_COMMIT_SHA` -> `GIT_SHA` build arg -> `git rev-parse` -> unknown), hosting
(**`SELFHOSTED=false` = our deployment; anything else = Self-hosted** -- set in Vercel Production + Preview 2026-10-15),
platform kinds (never hosts/tokens), newest installable firmware + boards behind (same registry as /devices), library
titles/disks/versions/bytes (distinct images across disks.sha256 + disk_versions.blob_sha256 + image_sha256). Each
section settles on its own ("unavailable"). Spec `docs/superpowers/specs/2026-10-15-about-page-design.md`, plan
`docs/superpowers/plans/2026-10-15-about-page.md`. Operator ruling: the device card no longer says "Custom server"
(on a self-hosted server every board would); boards still log noverify. Verified live: commit aad7cef, Hosted.

**Review (opus, whole branch):** 3 Important fixed (history full images were not counted -- RED 901120 vs 2703360;
one-count-per-image pinned by e2e; wifi-floppy README). **Deferred minors:** live-state fingerprint still includes
serverCustom/serverTls; no `disk_versions.org_id` index; firmware line lacks a published date; commit links upstream on
forks (help text says "on our own site"); hosting test's unset case reads the shell's SELFHOSTED; (i) is 32 px; Node/Next
versions visible to any signed-in user (spec-approved).

**Next (operator 2026-10-15):** docker-compose self-hosting -- persistent Postgres + blob, `pull && up` upgrades with
automatic migrations, start-up prerequisite checks with fixable messages; test box openmediavault 172.16.10.11. Needs a
local blob backend first (storage is Vercel Blob only). 8 MB flash (PARKED -- operator: it was just a question): fits (image 636 KB) but needs its own build:
partitions.json (A+B 8224K > 8192K), PICO_FLASH_SIZE_BYTES-relative settings sectors, `FLASH_BYTES` in
src/lib/firmware-github-release.ts and the install-UF2 guards; existing 16 MB boards must stay on their layout.

### 3bn. fw 1.13.0: board server override for self-hosters -- RELEASED as fw 1.13.0 (seq 85, 1.13.0+g290990b, fw-1.13.0) 2026-10-15; A500 bench 9/9 passed; OLED marker dropped

**Bench (2026-10-15, seq 84 then 85; Mac server `next dev --experimental-https` on :3200, self-signed cert from the
override worktree).** 1 `wf server show` -> default, verify. 2 with DF1 holding the driver disk: "eject the disk first --
nothing changed". 3 `set https://172.16.10.91:3200` forgot pairing + Wi-Fi and rebooted into setup; `tls noverify` + YES,
`wf reboot`; console answered in the portal. 4 paired against the Mac server (new device row). 5 log INSECURE at boot and
on connect; card "Custom server · certificate not checked"; OLED showed INSECURE -> **operator ruling: drop the OLED
marker** (whoever sets noverify knows it is their local server; the display is for disk state) -> spec D5 revised,
commit 290990b, TEST seq 85; OLED now reads READY. 6 xsysinfo-0.12.0 fetched from the Mac server (verified, 455 KB/s)
and booted on the A500 (PiKVM). 9 seq 85 OTA came THROUGH the custom server, signature-checked, confirmed; the override
survived the update. 7 `tls verify` + reboot: boot line drops INSECURE, every handshake to the self-signed server
refused. 8 `wf server clear` -> default, setup portal; re-paired to production, the new card shows no server line.
An earlier fetch that stopped at 311 KB of 2 MB was the Mac server being killed by another chat, not the firmware.

**Follow-ups found on the bench (not done):** (a) a refused certificate logs only `tls: closed during handshake (code
-104, detail -15)` -- name the cause (mbedtls verify flags) so a self-hoster can tell. (b) /devices: the FIRST click on
"Pair a device" after a page load creates no code (seen twice; the second click works). (c) The board now has three
device rows in the operator's org (WifiFloppy1 and two "Device 28:cd:c1:19:6a:38"), left for the operator. (d) The
main tree's `wifi-floppy/firmware/build` had `FIRMWARE_SEMVER=1.11.1` cached from an old -D build, so a build there
came out 1.11.1; reconfigure with `-UFIRMWARE_SEMVER` (done once, before seq 85).


**Update (2026-10-15).** Whole-branch review (opus): ready after fixes; fix wave da45738 + 8835235 (forget and PROVE the pairing gone before storing the server; stop the console after a reboot request; install UF2 guards and the web release check cover 6 top sectors; `set` to the default host = `clear`); re-review: all addressed. Pre-merge full vitest caught the `boards` help topic at 399 words -> new `own-server` topic (9c38fe3). Merged as **d51b011**; TEST `1.13.0+g8835235` = **seq 84** (`--no-github`), not yet installed. **Parked (Minor):** a token core1 saves during registration between core0's erase-check and the reboot could reach the new host once (tens of ms; closure: a flag checked inside token/config save, or a server tag beside the token -- also fixes M4 "set during an unbought OTA trial reverts"). Also open: INSECURE only in READY/LOADED; console has no echo; an IPv4 host is sent as SNI; case-sensitive "unchanged". **Operator 2026-10-15:** self-hosting keeps every feature (spec D8); follow-ups spec §9 (`pnpm firmware:import-github`, our signed releases into a self-hosted registry) and §10 (parity audit).

**Status (2026-10-15).** Branch `feat/server-override` (worktree `.claude/worktrees/override`), six tasks, each reviewed;
the whole-branch review and the bench are still owed. Not merged, not released. Spec
`docs/superpowers/specs/2026-10-15-board-server-override-design.md` (D4 and D7 corrected to what shipped).
**Migration 0038 (`devices.server_custom`, `server_tls`) was applied to the live DB 2026-10-15**; it is additive.

**What it does.** USB serial console (any terminal on the board's USB port): `wf server show`, `wf server set
https://host[:port]` (http:// refused), `wf server tls noverify` (asks "type YES to confirm"), `wf server tls verify`,
`wf server clear`, `wf reboot`. Not in WF_FW_DEBUG builds. Stored in its own flash sector. Every change refuses while a
disk is in DF0 or DF1. `set` to a different server and `clear` run `config_store_erase` (pairing AND Wi-Fi) and reboot at
once into the setup portal; `set` naming the default (WEBADF_HOST:443, case-insensitive) IS `clear`; `tls` applies at the next boot. `noverify` = no certificate check and no host-name check;
OLED status shows INSECURE (not on a custom layout without the status element), logged at boot and every TLS connect;
the card shows "Custom server" / "Custom server · certificate not checked" (fw 1.13.0+; default server shows nothing).
Firmware updates still verify our signing key. Words: help `own-server` topic, `wifi-floppy/README.md` "Pointing the board
at your own server".

**Commits:** f4c5fa0 override_store; c985c90 serial_cmd; 463a435 client port/Host + status report; bdaffd4 boot reads the
override, console on core0, noverify TLS, INSECURE; 43acf01 log wording; ec7e109 device card; a33e5d2 live-state
fingerprint; then the docs commit.

**Bench owed (one session, board on USB plus the Amiga for the last step):**
1. Release the build as TEST, install it (Amiga off). `wf server show` -> default, verify.
2. With a disk mounted, `wf server set https://...` -> refused, "eject the disk first -- nothing changed".
3. Eject. On the Mac run `pnpm dev --experimental-https` (self-signed). `wf server set https://<mac>:3000` (erases and
   reboots into the setup portal), then `wf server tls noverify`, type YES, `wf reboot` (`tls` needs a server set
   first: "set a server first"). Check the console works while the board sits in the portal.
4. The board comes up in the setup network; enter Wi-Fi and a pairing code from the Mac server. It pairs.
5. OLED shows INSECURE; the Mac server's card says "Custom server · certificate not checked"; the log shows the
   INSECURE line at boot and on connect.
6. Mount a disk from the Mac server; the Amiga reads it.
7. `wf server tls verify`, `wf reboot`: the self-signed server is now refused (TLS fails), card would say "Custom server".
8. `wf server clear`: reboots into setup; re-pair against production; card shows no server line.
9. Update check against the custom server still accepts only a signed build (optional).

### 3bm. fw 1.12.1: Network's driver disk as DF1's pick (Next stays instant in Network mode) + PaulaNET local path (Phase 4 step 1) -- RELEASED as fw 1.12.1 (seq 83, fw-1.12.1); A500 bench 5/5 passed 2026-10-15

**Status (2026-10-15).** Operator asked (2026-10-15): hide TEST builds from other orgs (done, see the 3bk note,
FIRMWARE_BENCH_ORGS), fix "DF0's Next preload is lost in Network mode" and the "inserted the next disk" log wording,
do the Phase 4 spike, and spec the self-hosting override.

**1.12.1, Network via the pick (merged 03e9c86, server deployed).** A board that sends `&netPick=1` (with df1Ack) gets
the PaulaNET driver disk as its DF1 pick (`df1.sha256` = PAULANET_DISK_SHA256, whenever netNow or netKeepsDriverDisk),
and `next` is DF0's next disk of the set in every mode. The one-shot driver-disk wake also moves `df1_version`
(`markNetNextSent(.., {bumpDf1: true})`) before `df1` is read; saveSecondDrive moves `df1_version` on any save while
the row says `net`, so leaving Network wakes the board to drop it. 1.11/1.12.0 boards (no netPick) are unchanged.
Firmware: the pick step and `dc_df1_want` serve SLOT_NET in Network too; the preload target is always DF0's idle
slot; every mode change keeps `next` and its preload; leaving On or Network drops the pick; `df1Sha256` reports the
pick in Network; log "inserted the disk mounted into DF1" / "inserted the PaulaNET driver disk"; mode log name
"on". Card: DF0's preload line shows in Network mode from fw 1.12.1 (`NET_PICK_FW`). Tests: vitest 2236, host
20,340+, e2e second-drive + devices-page 35/35, next-disk + device-image + mount-to-device + help 27/27, a new e2e
for a netPick board through Network and Off. Review (opus): no Critical/Important; minors fixed (comments);
**minor 5 owed on the bench:** a DF0 preload in Network mode now shares Wi-Fi and PSRAM with PaulaNET traffic --
measure PaulaNET throughput/ping during a preload. **Rollout:** server first (done); a server rollback below
03e9c86 would leave 1.12.1 boards in Network without a driver disk.

**Phase 4 step 1, the local path (merged with feat/pnet-local; review: no Critical/Important).** Desk study
(2026-10-15, scratchpad phase4-spike-desk.md, summarised): the board and the Amiga share one MAC, so a frame between
them went out over the radio and never came back -- no local reachability either way. Fix: `pnet_sort_a2b_local`
/ `pnet_sort_b2a_local` (pure, host-tested) pick out ARP-for / IPv4-to the other side's address; the send worker hands
an Amiga frame for the board to lwIP's input instead of the radio, and a linkoutput hook puts a board frame for the
Amiga into its RX ring. Log: `pnet: l2 local a2b N b2a N drop N`. Review fixes: Amiga->board frames come from the
lwIP heap (PBUF_RAM), never the TLS pool, and only up to 256 bytes (ARP, ping, TCP SYN/ACK; raise
`PNET_LOCAL_A2B_MAX` for bulk Amiga->board data later); a full RX ring is counted once (rx drops). Open minors: the
Amiga's ARP probe for the board's IP gets no local answer (target 0.0.0.0); the board's broadcasts never reach the
Amiga; the sorter's Amiga IP survives Network Off/On.

**TEST build:** `1.12.1+g8158103` = registry **seq 82** (`--no-github`), installed with the Amiga off and confirmed
("update to 1.12.1+g8158103 confirmed (sequence 82)"); heap low-water 28,672 (as 1.12.0). After the bench: promote seq
82 (edit its notes) and `pnpm firmware:publish --github-only` from `.claude/worktrees/pnetlocal` (its build is seq 82).

**Bench owed (A500, one session, after a TEST 1.12.1 from feat/pnet-local is installed with the Amiga off):**
1. Network, DF0 empty (TDH0 boot): DF1 = PaulaNET driver disk, read-only; AddNetInterface eth0 comes up.
2. A two-disk set into DF0 in Network mode: the card shows "Disk 2 ready (instant swap)"; Next is instant; DF1 keeps
   the driver disk; the network stays up.
3. During a DF0 preload in Network mode: `ping` the router and note times against 3bk's (review minor 5).
4. On the Amiga: `ping <board ip>` -> replies; the board logs `pnet: l2 local a2b` and `b2a` rising.
5. Network -> On -> Network live: DF1 changes accordingly at the next reset (3bk's rule), no stuck driver disk.

**Bench (2026-10-15, A500 via the PiKVM, TDH0 boot, DF0 empty).** On seq 82: (1) Network: DF1 `PaulaNET` Read Only,
the driver disk arrived as DF1's pick ("disk 05170a83c279 mounted into DF1 (pick 3)", loaded into slot 2 in ~2 s,
"inserted the PaulaNET driver disk"); `eth0` up 172.16.10.235. (2) P3 Check disk 1 into DF0 in Network mode: fetched
into slot 0 (3.6 s), disk 2 preloaded into slot 1; the card read "Disk 2 ready (instant swap)" beside the network
checklist; Next -> "swap: ... from preloaded slot 1" at once, DF1 untouched, `eth0` still answering. (3) `ping -c 25
172.16.10.1` across the DF0 fetch and preload: 25/25, 150.6/224.6/354.8 ms (3bk: 204-545, ~250) -- review minor 5
closed. (5) Network -> On: live, DF1 got the set's next disk; after a reset DF0 P3Check2, DF1 P3Check1; On ->
Network: driver disk back as pick 5 in 2 s; after a reset DF1 PaulaNET, `eth0` up. **(4) FAILED on seq 82:**
`ping 172.16.10.234` (the board) timed out 4/4 although `a2b`/`b2a` rose together -- the Amiga's ARP entry for the
board stayed `(incomplete)`: AmiTCP (BSD) ignores ARP whose sender is its own MAC, and the two share one. **Fix**
(4ac1366, `pnet_local_mac` / `pnet_local_to_amiga` / `pnet_local_to_board`, host-tested): on the local path the board
shows the Amiga the shared MAC with the locally-administered bit flipped (Ethernet source + ARP sender), and maps
it back on the way in. **Seq 83** (`1.12.1+g14bd767`, installed with the Amiga off): `ping -c 4 172.16.10.234` 4/4,
160.0/253.8/427.0 ms, ttl 255; `arp 172.16.10.234` -> `2a:cd:c1:19:6a:38` (shared 28:...); router 3/3; log
`pnet: l2 local a2b 5 b2a 5 drop 0`. Note: the log says "disk <sha> mounted into DF1 (pick N)" for the driver disk
too (wording only).

**Release.** Seq 83 promoted (notes edited), `pnpm firmware:publish --github-only` from `.claude/worktrees/pnetmac`
(build sha 68e47209..., matches) -> `fw-1.12.1` Latest, target 14bd767. Seq 82 stays a TEST row. Phase 4's next step:
a receiver on the Amiga side (the spec's §9 "drop files"), now that the board can reach the Amiga.

**Self-hosting override:** spec `docs/superpowers/specs/2026-10-15-board-server-override-design.md` (USB serial
commands, operator's choice 2026-10-15) -- written, **awaiting the operator's review** (two questions in its §8).

### 3bl. DF1 takes any standard DD disk -- RELEASED as fw 1.12.0 (seq 81, fw-1.12.0); A500 bench 6/6 passed 2026-10-15

**Status (2026-10-15 00:15).** Branch complete (commits af29a07..86f5087, every task reviewed, final whole-branch review
fixed, 2224 vitest, e2e 79/79 for the touched specs), merged to master as **a2181e0** and deployed (production Ready
00:03). TEST build `1.12.0+g1437d84` published registry-only as **seq 81** and installed with the Amiga off: confirmed
("update to 1.12.0+g1437d84 confirmed (sequence 81)"), heap low-water 28,672 with TLS held (1.11.1: 32,768). DF1 set
to On (setting 19 stored); the card reads "On", "DF1: next disk of the set -- empty". **Owed:** the A500 bench below,
then promote seq 81 to the 1.12.0 release (`--github-only` from `.claude/worktrees/df1any`, whose build is seq 81).

**Bench (2026-10-15, A500 via the PiKVM, a Shell from Execute Command `newshell`, booted TDH0 with DF0 empty).** All six
pass. (1) xsysinfo-0.12.0 mounted into DF1: board `df1: loading 25fe23ae7d52 -> slot 2`, fetched and verified in ~2 s,
inserted; `info` -> DF0 `No disk present`, DF1 `xSysInfo-0.12.0` Read Only; card "DF1: xsysinfo-0.12.0 disk 1 --
read-only" + Eject DF1. (6) `copy s:startup-sequence df1:wtest` -> requester "Volume xSysInfo-0.12.0 is write
protected", then "Can't open df1:wtest for output - disk is write-protected". (2) P3 Check disk 1 into DF0 -> slot 0,
disk 2 preloaded into slot 1, no DF1 eject or df1 line in the log; `info` DF0 P3Check1, DF1 still xSysInfo. (3) Next
(web) -> `swap: ... from preloaded slot 1` instantly, disk 1 preloaded into slot 0; DF0 P3Check2, DF1 still xSysInfo.
(4) Eject DF1 -> `pick 2 cleared -- DF1 follows the set`; DF1 became P3Check1 (the next disk); card "DF1: next disk
of the set -- disk 1". (5) Turrican_ECS (hfe, 2,222,592 bytes): DF1 button `disabled`, "DF1 takes standard DD disks
only". DF0 reading Read Only is the disk's default `write_protected = true`, not DF1's doing.
**Notes:** the board logs "df1: inserted the next disk" also for a pick (wording only). Two clicks made right after
a page navigation did nothing (before hydration); a repeat click worked -- not this feature.

**Release.** As for 1.11.x, the version did not move at the merge, so seq 81 was promoted: its notes changed from
"TEST build..." to the release notes, then `pnpm firmware:publish --github-only` from `.claude/worktrees/df1any`
(build sha 52db8f4b..., matches seq 81) created `fw-1.12.0` (Latest, target 1437d84, same signed files). The bench
card shows `fw 1.12.0+g1437d84 · up to date`, no TEST. Rollback: a 1.12.1 from master.

**What.** With DF1 On (the setting formerly "Next disk of the set"; stored `df1` unchanged), every Mount offers
DF0 or DF1. A disk mounted into DF1 lives in DF1's own PSRAM slot (`SLOT_NET`), read-only, whatever DF0 holds or
does -- also with DF0 empty (a hard-drive boot). Eject DF1 on the card drops it and DF1 follows the set again.
Spec `docs/superpowers/specs/2026-10-14-df1-any-disk-design.md`; plan `docs/superpowers/plans/2026-10-14-df1-any-disk.md`.

**Server.** Migration 0037 (`devices.df1_disk_id` text FK -> disks ON DELETE SET NULL, `df1_version`), applied to
the live DB 2026-10-14, before e2e. `mountToDf1` / `ejectDf1` / `ejectDf1Holders` / `readDf1ForPoll`
(`src/lib/df1-store.ts`), the rules and words in `src/lib/df1-pick.ts`. Poll: `?df1Ack=` (inequality wake), body key
`df1:{v,sha256|null}` on every body to a board that sends it. `/api/device/image/net/<sha>` also serves the board's
own standard DD ADF as a DD WFAD (entitlement checked first, then the DD-ADF row).

**Firmware 1.12.0.** `dc_take_df1` (acked on receipt), `dc_df1_pick_step` (net route -> SLOT_NET, DF1 ejected
first, the preload gate, the net route's block), `dc_df1_want` (On + pick -> SLOT_NET once verified, empty until
then; On without -> the set's rule), `df1Sha256` names the pick. `DC_POLL_BODY_BYTES` 1536 -> 1664 (the five new
statics cost +640 B of poll buffer, not the +384 B the plan said). Sizes, release configuration: .text 345680,
.data 10496, .bss 423560, .psram_noload 7766016.

**Plan rulings 1-11** (one line each): text FK; SET NULL only a backstop (ejectDf1Holders moves the cursor); ack on
receipt, not after the load; an unverified pick leaves DF1 empty; poll buffer 1664; DF0/DF1 control only with DF1
On, plus "Waiting for the board"; DF1 in the drive menu, not on the chip; the pick uses the preload gate and goes
first; the pick shares the net route's block; the library card's ring stays DF0's; mountChoice takes the disk.

**Execution rulings and deviations.**
- A pick whose fetch fails (e.g. the disk is no longer entitled) reads "loading" on the card; a failed fetch never
  clears the pick. Eject DF1, a move into DF0, a setting change away from On, and deleting the disk do. Spec §8.5 ("the card says why DF1 is empty") is NOT delivered in 1.12.0.
- A Next (web or NFC) that lands DF0 on the picked disk is a move and clears the pick (spec §3.1 rule 4, §3.2 row 4).
- Editing the picked disk's bytes does not bump `df1_version`; the board gets the new digest on its next poll body
  (the `df1` key is on every body). DF1 is read-only, so a stale copy until then is harmless.
- The holder line reads "Mounting to <board> (DF1)..." until the board reports the pick's digest; an offline
  board's pick reads "Requested on ... (DF1) -- not confirmed" (fix round after Task 6), and a confirmed DF1 outranks
  another board's unconfirmed DF0.
- The net route checks `entitlements` first, then the DD-ADF row: a second query per pick fetch.
- `isStandardDd` uses `adfDensity` from disk-format.ts; the pick fetch's failure verdicts are shared with
  `dc_preload_step` through `dc_bg_fetch_failed` (preload's warning text changed slightly).

**Known gaps, not fixed here.**
- A deferred background fetch (pick or preload) waits for the next long poll (~25 s): `dc_step` clears
  `df1_deferred` before main.c's 1 s pacing reads it. Pre-existing for preload.
- Rare race: a pick set between `deleteDisk`'s `ejectDf1Holders` and the delete is cleared by the FK SET NULL without
  a cursor bump; a disk deleted between the select and the UPDATE gives an FK error (500).
- After Eject DF1 and before the board reports, the card and menu can read "DF1: next disk of the set -- disk N"
  while the Amiga still sees the old disk (one poll if online, longer if offline).
- Known limit: a board without PSRAM for SLOT_NET would show "loading" forever for a DF1 pick. Every deployed board
  (Pimoroni Pico Plus 2 W, 8 MB PSRAM) has it, so the server does not refuse; revisit if such a board exists.
- Pre-existing on master, not from this branch: three `react-hooks/purity` lint errors (games, disk files and
  library pages) and one `react-hooks/set-state-in-effect` error (`pair-button.tsx`).
- Minor, deferred: the collapsed multi-board trigger follows DF0 only; the DF0 eject label is unqualified beside
  "Eject DF1"; `ejectDf1` bumps `df1_version` even with no pick; the e2e does not assert the "DF1 is off" /
  "Waiting for the board" refusal texts; an INVALID pick logs "WFMF or WFAD" (should say DD WFAD); the pick and the
  driver disk share `_net_blocked` (safe, `dc_set_df1` clears it on every mode change).

**Bench (TEST build of the reviewed branch, registry only, notes "TEST build: DF1 any disk"; Amiga OFF before the
install; then driven through the PiKVM where it can be).** Serial log running first (`pgrep -fl serstream.py`);
`grep -c 'records dropped'` must be 0 before any absence is believed.

| Step | What | Result |
|---|---|---|
| 0 | card shows `fw 1.12.0+g<hash>` and DF1 On "Set on the board"; Amiga powered, DF0 empty, booted TDH0 | owed |
| 1 | mount a data disk into DF1 -> it appears in DF1; `info` says Read Only; card "DF1: <Title> disk N — read-only" | owed |
| 2 | mount a set disk into DF0 -> DF1 does not blink (no `df1: ejected` in the log); DF0's next disk preloads ("Disk 2 ready") | owed |
| 3 | a Next tap (or Next on the card) is instant and DF1 keeps its disk | owed |
| 4 | Eject DF1 -> DF1 follows the set (card "DF1: next disk of the set — disk N"; the Amiga sees the change) | owed |
| 5 | an HFE disk's DF1 choice is disabled with "DF1 takes standard DD disks only" | owed |
| 6 | a write to DF1 (`echo >df1:x`) fails as write-protected | owed |
| 7 | log: records dropped 0; heap low-water >= 20,480 B; no fault, reboot or revert | owed |

**Off switch / rollback.** Choose Off on the card (the pick goes with it) and restart the Amiga. A board on 1.11.x
is never sent a pick. Rollback is a 1.12.1 from master (the registry refuses a lower sequence).

### 3bk. DF1 after a live switch: the first warm reset misses DF1 -- root cause MTR0D*; fixed in 1.11.1 (2026-10-14; benched and released)

**Bug B (3bj smoke check), reproduced 2026-10-13 via the PiKVM, twice, with Next as the control:** DF1 Off (parked,
ID NONE) -> Next or Network live -> ONE Ctrl-Amiga-Amiga: no DF1 (`info` has no DF1 line; the log shows no DF1 head
movement at that boot). A second reset finds it. Not Network-specific. Step 3's "one reset worked" was a power cycle
4.5 h later (the 16851 s burst), so a live Off -> on switch plus one warm reset had never been benched before.

**Root cause.** The A500's internal 34-pin connector (CN11, where the board sits) carries **`MTR0D*`** on pin 16 --
DF0's motor, latched on the motherboard by SEL0 (Hardware Reference Manual 3rd ed. p.320; `docs/schematic/A500_R6.pdf`)
-- not the raw `DSKMOTOR*`/`MTRXD*` of the external port. The board taps SEL1 from CN11 pin 12, but no DF1 motor bit
reaches it. Kickstart 3.1 reads every unit's ID at every reset (disk.resource, ROM `$FC0414`/`$FC0442`: unit 0
first, then a motor-on select, a motor-off select, 32 sampled selects); `drive_id` (floppy.pio) restarts an answer only
on a motor-on select, which DF1 never shows. So after an ID change, the first read ran on the old word's shifter
(the model gives 0x0000000F/0x00000003 -- neither DRT_AMIGA nor DRT_EMPTY, so no unit). Evidence: the serial log has
no DF1 motor-latch event at any warm reset or DF1 read since the 16851 s power-on, while DF0's pair shows at every reset.

**Fix (branch `fix/df1-id-restart`, bae6de0 + 67a8645, pushed, NOT merged):** `bus_out_drive_id_set` execs
`jmp on_released` on DF1 (d != 0, under gate_lock) after writing Y, so the next select loads the new word; DF0 keeps
its bench-proven rule. Model `drive_id_model_restart` + test `df1_a_new_id_needs_a_restart_without_a_visible_motor`
(fails without the restart, mutation-checked). Host 57 files / 20,226 checks green; gcc13 -Werror green; release
config builds with 0 warnings. Opus review: **ready to ship for the default build** (DF1 answers only DD/NONE).

**TEST build installed 2026-10-14 00:40 (Amiga off):** `1.11.1+g0a157eb` (branch head, FIRMWARE_SEMVER 1.11.1), registry seq 80 only, confirmed on the board (heap low-water 81,920). **Bench owed (morning, can be driven via the PiKVM once the Amiga is on):** Off, reset, Next, ONE reset: DF1 present;
Network likewise; Off + one reset: DF1 gone. Then merge and release 1.11.1.

**Bug A (`DF1: Unreadable disk` after Network -> Off) did not reproduce:** Off while online gave `No disk present`.
The original came straight after the cancelled write-error requester (3bj extra), most likely the Amiga's DF1 handler
state, not the board. Not pursued.

**Review findings, parked (consequences of "the board cannot see DF1's motor"):**
- Medium, `WF_DF1_HD` builds only: DF1 cannot answer HD reliably -- a restart's phase and every DF1 select with
  DF0's latch off consume ID bits. HD on DF1 behind CN11 needs another phase anchor. Default build unaffected.
- Medium-low: the DF1-setting flash save (`main.c` ~4699, ~45 ms IRQs off) treats both motors off as idle;
  `dskchg_motor_on_d(1)` follows DF0's latch, so it can land mid DF1 read (a retried read, no corruption).
- Medium-low: PaulaNET's OTA hold refresh on a same-cylinder re-read (`main.c` ~3414) requires
  `dskchg_motor_on_d(1)`; partly covered by the step/serve refreshes.
- Low: DF1's RDY never shows a real spin-up (it shows ID bits); harmless for the OS, maybe not for a DF1 trackloader.

**Side notes.** The diagnostic `WF_BUS_SNIFF` build (registry TEST seq 79, `1.11.1+g2671ef7`) ran the heap to 0
with Network's buffers and was reverted by the 5-minute trial deadline -- safe, but the sniffer does not fit beside
L2. Its instruction was withdrawn (cursor 20). OTA is never automatic, so seq 79 reaches no other board. The
operator's PDFs (`docs/Amiga_Hardware_Reference_Manual_3rd_edition.pdf`, `docs/Amiga_Disk_Drives_Inside_and_Out_1989_Abacus.pdf`)
are left untracked, like the ROMs.

**Bench PASSED 2026-10-14 (TEST seq 80, `1.11.1+g0a157eb`), driven by Claude through the PiKVM.** Amiga powered on
with DF1 = Next (DF0 empty, booted TDH0). Each step: the setting chosen on the card, the log's `df1: setting N
stored`, ONE PiKVM Ctrl+Alt+Del, then `info` via Workbench's Execute Command (Right-Amiga+E, no pointer needed):
baseline Next -> DF1 `No disk present`; (1) Off -> no DF1 line; (2) Next -> DF1 present (the case that needed two
resets on 1.11.0); (3) Off -> gone; (4) Network -> DF1 = PaulaNET, 879K, Read Only, icon on Workbench; (5) Off ->
gone. No fault, reboot or revert in the board log.

**Release.** Merged as 5ea2779. The version hashes `wifi-floppy/firmware/`'s last commit, still 0a157eb after the
merge, so (as for 1.11.0) seq 80 was promoted: its notes changed from "TEST build..." to the release notes, then
`pnpm firmware:publish --github-only` created `fw-1.11.1` (Latest, target 0a157eb, same signed files). **Trap:** the
main checkout's `wifi-floppy/firmware/build/` held the sniffer build (seq 79, sha b55105a4...), so `--github-only`
there resolved seq 79 and correctly refused it as TEST; it was run from `.claude/worktrees/df1id`, whose build is
seq 80 (sha f824ebc5..., matches the registry). The bench card shows `fw 1.11.1+g0a157eb · up to date`, no TEST.
Rollback: a 1.11.2 from master.

**Smoke check on the release (2026-10-14, PiKVM, Shell via Execute Command `newshell`).** Network + one reset ->
`AddNetInterface eth0` up 172.16.10.235 (DHCP); `ping -c 3 172.16.10.1` 3/3 (212-535 ms); `ping -c 3 aminet.net`
resolved 49.13.59.190, 3/3 (208-282 ms). **Live Off while online:** `info` says `DF1: No disk present` (the 3bj
`Unreadable disk` did not recur, second time not reproduced -- closed as not reproducible); ping 0/2, timeouts only,
the Amiga stays responsive. **Live Network again, no reset:** the running driver recovers by itself, ping 3/3.

**Observed: another user installed the TEST build.** Device `28:cd:c1:19:49:12` in another user's org (created
2026-10-13, DF1 = Network) reported `1.11.1+g0a157eb` on 2026-10-14 07:51 (instruction 2, chosen from its own card) --
before the bench. TEST builds ARE offered to every org's card (the open question from 3bj). Harmless now that seq 80
is the release; it stays an open item: hide TEST rows from other orgs' update offers (seq 79 is still listed). **DONE 2026-10-15 (6e14e9b):** `releaseVisibleToSql` (the one gate for the card's list, the live-state sequence, the poll's update join and the download route) shows a TEST build (notes `TEST build%`) only to the orgs in the env var `FIRMWARE_BENCH_ORGS` (comma-separated org ids; set in Vercel production and the main checkout's .env.local to WifiFloppy1's org). Unset = no org sees one. The publisher can't name the bench: every release is published as `admin@example.test` (SUPERADMIN_EMAILS), a member of no bench org. Measured on the live DB: the other org sees 57 releases and 0 TEST builds, the bench org 81 and 24. e2e: the five firmware specs, 29/29. **A new bench org must be added to FIRMWARE_BENCH_ORGS, or it cannot see or install TEST builds.**

### 3bj. PaulaNET Phase 3 (Network as a DF1 setting) -- TEST 1.11.0+g2671ef7 seq 78 PASSED on the A500 (2026-10-13); release 1.11.0+g2671ef7 seq 78 installed and smoke-checked (2026-10-13)

**Verdict.** Every Task 14 bench step passed on the A500 (KS 3.1, Workbench booted from the IDE drive) with the TEST
build of the merge M = ed1490b. A regular user can choose *Network (PaulaNET)* for DF1, restart, run Install from
the driver disk and go online with `AddNetInterface eth0`; the card shows each step.

**Setup.** The same A500 and rev B board as 3bi; AmiTCP_NG; disks: Workbench 3.1 set, the two `P3 Check` disks
(cylinders 76-77 hold `upper.bin`), the PaulaNET driver disk (sha256 `05170a83c279157f…c008c9e`, Blob `adf/<sha>`,
built by `tools/paulanet-disk/`, Rob's files in `third-party/paulanet/`). The plan's `ca487c73…` was replaced by
this digest during Task 3 (ruling below). Step 16 was run by Claude through the operator's PiKVM.

| Step | What | Result |
|---|---|---|
| 2 | §7.1 Off: DF0 boots and writes, no DF1 | PASS (DF1 left after the first reset: the Amiga had booted in Next and Off was set live -- parked by design) |
| 3 | §7.1 Next: DF1 = P3Check2, cylinders 76/77 read as disk data | PASS (DF1 tracks 408-411 served; 0 `pnet:` lines) |
| 4 | clean Workbench, offline SELFTEST | PASS (eth0/driver already removed by the operator) |
| 5 | Network, IDE boot with DF0 empty | PASS (DF1 PaulaNET; preload `05170a83c279` -> slot 2; no DF0 fetch) |
| 6 | Install from Workbench | PASS (eth0 exactly 3 lines; driver 13,872 B; ReadMe opens in MultiView) |
| 7 | Install twice | PASS (eth0 left as it is) |
| 8 | online + checklist | PASS (DHCP 172.16.10.235, gateway/DNS 172.16.10.1; card shows address and status) |
| 9 | online SELFTEST | measured (below) |
| 10 | ping router / 8.8.8.8, nslookup | PASS (10/10 163.5/213.7/279.5 ms; 10/10 208.2/229.8/268.5 ms; amiga.org 50.87.149.192) |
| 12 | 200 KB FTP | PASS, 53.4 KB/s (Phase 2: 47.5) |
| 13 | 200 KB during a DF0 copy | PASS, 44.2 KB/s (Phase 2: 24.4); 8 DF0 writes ALL bad 0 + applied; no lost batches |
| 14 | Ctrl-A-A, back online | PASS (same lease, 3/3 pings) |
| 14b | DF0 mount/swap/eject while online | PASS (60/60 pings; DF1 PaulaNET throughout; no `df1: ejected`) |
| 15 | serial log | PASS: 0 records dropped; heap 32,768 B throughout (>= 20,480; 81,920 before TLS); no gap > 10 s; l2 in 587/157 drop 10, from amiga 573 new 0 bad 0 over; `go` delayed 102 late 0; `l2 status` early 0; update held 0 |
| 16 | back to Off | PASS after the reset: no DF1; `pnet: off … forgotten` once; net columns cleared |
| extra | write to PaulaNET: | refused (Error 28, write-protected), requester for the bitmap block, link survives (3/3 pings). The volume shows Read/Write while the driver runs (its WPROT trick); operator: by design |

**Busy-poll cost (first measurement; Phase 2's was lost).** NetLoop SELFTEST offline vs online-idle: align 15.1 ->
94.6 ms (6.3x), parse 32.5 -> 81.8 ms (2.5x), equivalence 21,663 -> 60,597 ms (2.8x, the long run). The driver's
priority-1 poll leaves about **36 %** of a 68000 to ordinary tasks while online. The mouse question is still open.

**Board address.** 172.16.10.234 before and after the TEST install (ruling 4's change did not happen here).

**Sizes (TEST build = the release configuration).** .text 344,640, .data 10,496, .bss 422,508, .psram_noload
7,766,016, .bin 629,640. Against 1.10.2: .bss +2,536 and .bin +18,136 (Task 5); the driver-disk slot takes 901,120 B
of PSRAM, 608 KB left.

**Rulings.** The plan's rulings 1-26 and corrections 1-3 are in `docs/superpowers/plans/2026-10-12-paulanet-phase3-network-setting.md`.
During execution (the SDD ledger):
- B1-B4: a DF0 eject never ejects SLOT_NET; a preload record drops only for its own slot; the live switch passes the real mode; the test fake takes > 8 KB.
- I1-I11: SLOT_NET tests init; `next` = the driver disk only after the board reports Network applied; a separate route `/api/device/image/net/<sha>`; THIRD-PARTY-NOTICES wording; HelpTip after the topic exists; gcc13 over all 7 C tests; the blob GC keeps the disk sha; the gate test fails before Task 5.
- The driver-disk digest became `05170a83…` (Install fixes m1/m5 rebuilt it).
- Migration 0035 `net_next_sent_version` accepted (a wake needs a cursor); the status route re-arms it at most once per 5 min when DF1 lacks the disk; `dc_set_df1` clears the preload on a mode change.
- The final whole-branch review ran before the merge; I2 (heap with DF1 Off) became a bench check.

**Open / parked.**
- Network -> Off before the Amiga's reset showed `DF1: Unreadable disk` where Next -> Off showed `No disk present`; the log shows no DF1 access; cause unknown; cleared by the reset.
- From a Shell, Install prints "Press Return to close this window." with no window.
- The help topic could say the PaulaNET disk cannot be written to.
- Not yet answered: icon overlap on the driver disk's window; how the mouse feels online.
- Plan open questions: Rob's own message for PERMISSION.md; DF0's Next preload is lost in Network mode; TEST builds are offered by the registry.

**Release (Task 15/16).** The release build of R = 5bf5afd is byte-identical to the benched TEST build: the version
hashes `wifi-floppy/firmware/`'s last commit, which did not change after M (only `wifi-floppy/README.md` did), so it is
again `1.11.0+g2671ef7`, sha256 `13b6e2b1…`, and the registry refused it as `duplicate_version`. **Ruling:** promote
the benched entry instead of shipping a second binary: seq 78's notes changed from "TEST build…" to the release notes
(notes are not signed; `isTestBuild` reads only the notes), then `pnpm firmware:publish --github-only` created
`fw-1.11.0` (Latest) with the same signed files and the address sentence. No install was needed: the bench board
already ran seq 78; the card shows `fw 1.11.0+g2671ef7 · up to date` with no TEST. The plan's "1.11.0+g<R>" assumed
R moves the version; it does not.

**Smoke check (driven by Claude through the PiKVM).** Network chosen on the card -> `setting 6 applied -- on
(Network)`, driver disk preloaded and inserted. **Finding:** the FIRST Ctrl-A-A after Network -> Off -> Network
(live, no board reboot) did not find DF1 -- no PaulaNET volume, `AddNetInterface` errno 6, the log shows no DF1 read
at that boot; a SECOND reset found it. Off -> Next with one reset worked in Step 3, so the suspect is the parked state
entered from Network (also behind the `Unreadable disk` note above). Then: `eth0` up 172.16.10.235 (DHCP), `ping -c 1
172.16.10.1` 1/1 393.7 ms; the card: ✓ Driver disk in DF1, ✓ Driver talking, ✓ Amiga address 172.16.10.235, Traffic
2/2. Minor: right after going online the card showed the address but "Driver: not heard from yet" until the next
60 s status. Board address after the release: 172.16.10.234 (unchanged).

**Off switch / rollback.** Choose Off on the card and restart the Amiga. Rollback is a 1.11.1 from master (the
registry refuses a lower sequence); a board put back on 1.10.2 boots a stored Network setting as Off.

### 3bi. PaulaNET Phase 2 (Rob's PaulaNET.device) -- TEST build 1.10.2+g1b2e27a, seq 77: PASSED on the A500 (2026-10-12)

**Verdict: all seven Phase 2 acceptance items passed.** AmiTCP_NG v4.1.8 came online through Rob Smith's unmodified
`PaulaNET.device` and the board: the A500 got its own lease from the router, pinged the router and 8.8.8.8, resolved
a name, and fetched a 200 KB file at 47.5 KB/s (24.4 KB/s during a DF0 copy). **One deviation from the spec: the
§3.4 gate "nosync 0" was unattainable and was changed by the operator (below); about 4-5% of the driver's reads are
retried.** Bench: A500 (PAL), KS 3.1, Workbench 3.1 + AmiTCP_NG v4.1.8 on IDE; Rob's driver from commit `0afd5fa`
(`DEVS:Networks/paulanet.device`, 13,872 B; `DEVS:NetInterfaces/eth0` = `device=PaulaNET.device`, `unit=0`,
`configure=dhcp`); NetLoop 1.4 (SELFTEST PASS, with eth0 down and up); DF0 Workbench3.1, DF1 Storage3.1. Board MAC
28:cd:c1:19:6a:38, board IP 172.16.10.234, Amiga lease 172.16.10.231, router and DNS 172.16.10.1. Branch
`feat/paulanet-phase2`, not merged at the time of writing. Firmware sequences used: spike A 72, B 73, C 74, D 75, E 76,
Phase 2 TEST 77 (all registry only).

**The spike (Task 1), which went beyond the plan.** The spec's timing arithmetic (read DMA 2.4-4.2 ms after SIDE, so
a start at 2,360 us with a 120-byte lead-in puts the sync in bytes 8-120) was tested in five builds. All used NetLoop's
`SCAN=124`, the driver's scan length.

| spike | build | timing | result |
|---|---|---|---|
| A | seq 72 | Phase 1's: lead 200, no delay | N=64 x1000: 998/1000 ok, 2 failed; header reads nosync 284 of 1676 (16.9%), payload 394 of 1392 (28.3%); sync start spread over all bins 0-124. N=8000 x300: 300/300 ok; header 21.2%, payload 21.1% nosync |
| B | seq 73 | lead 120, start 2,360 us after SIDE | N=64 x1000: 1000/1000 ok, 0 mismatches; header 49 of 1081 (4.5%), payload 32 of 1032 (3.1%) nosync. A 200-round run first: header 0, payload 7 of 211 |
| C | seq 74 | lead 120, start 3,200 us | 11/1000 ok; header 8714 of 8967 reads nosync (97%). **Disproved my hypothesis** that the read waits for our INDEX edge (INDEXSYNC): moving the edge later did not move the read |
| D | seq 75 | measurement: lead 320, start 1,000 us, NetLoop 1.3.1 32-byte histogram | 1000/1000 ok. The Amiga's read DMA starts 1.0-5.4 ms after SIDE, bulk 1.6-3.1 ms, peak about 2.6 ms |
| E | seq 76 | lead 120, start 1,650 us (centred on D's data) | 1000/1000 ok, 0 mismatches; header 5.4%, payload 5.0% nosync. Worse than B |

Board side in B: the start was on time (Step 30 windows: side-idx max 2,410/2,722/2,406/2,391 us, min 2,378/2,269/2,240/1,154 us; `late` 9 and `skipped` 5 over Steps 30-31); the
misses are the Amiga's spread. **Open question 1 is answered: the read DMA is timed from the SIDE edge, not from
INDEX, and its spread (1.0-5.4 ms) is wider than the driver's 124-byte, 1.98 ms window.** No single delay can give
nosync 0, and the model fitted on D did not predict E (it said about 1.5%, E measured about 5%): the tails change from
run to run.

**Gate changed by the operator (2026-10-12), a DEVIATION from spec §3.4.** The spec's gate was "NetLoop's 124-byte
scan never misses in 1,000 rounds". It became "1000/1000 rounds ok, 0 mismatches, misses <= ~2%", with the rule: if E
does not beat B, keep B. **B met the first two conditions but not the 2% figure (4.5% / 3.1%), and E did not beat it,
so the 2% bar was not met.** The constants kept are B's: **lead-in 120 B, start 2,360 us after a SIDE edge** (commit
`7b4790b`). The cost: about 4-5% of the driver's reads miss the sync and are retried by the driver (about 3 ms each).
The driver's sync-miss rate in the product path was NOT measured (the driver prints nothing); the 4-5% figure comes from the NetLoop `SCAN=124` runs. (The Step 8 log's `late` 189 per 48,749 delayed starts is the board's own lateness, starts made after their due time, not the driver's misses.) The 47.5 KB/s
below is with that cost included.

**Acceptance (spec §5):**

| # | what | result |
|---|---|---|
| 1 | AmiTCP_NG online, lease distinct from the board's | PASS: `AddNetInterface eth0` -> up, 172.16.10.231 (DHCP), gateway and DNS 172.16.10.1; board 172.16.10.234; unit 0, MTU 1504, MSS 1464, link Up, 0 errors, 0 drops |
| 2 | ping router and 8.8.8.8 | PASS: router 10/10, 0% loss, 203.6 / 279.3 / 545.3 ms (min/avg/max); 8.8.8.8 10/10, 0% loss, 215.3 / 253.9 / 313.8 ms |
| 3 | `nslookup amiga.org` | PASS: 50.87.149.192, via 172.16.10.1 |
| 4 | 200 KB transfer | PASS: ftp GET of 204,800 B from pyftpdlib 1.5.10 on the Mac (port 2121, firewall off): server log 4.208 s = **47.5 KB/s** |
| 5 | same, during a DF0 copy | PASS: `copy c:dir df0:pnettest` (x3 and a delete) ran; 8.205 s = **24.4 KB/s**; 25 DF0 track writes, all `ALL bad 0`, all 25 applied; no `lost ... batches to DF0` line |
| 6 | Ctrl-A-A, then online again | PASS: `AddNetInterface eth0` -> up 172.16.10.231 (DHCP); ping router 3/3, 163.0 / 200.6 / 272.5 ms |
| 7 | board: heap >= 20,480 B, no lock-up, drops counted | PASS: heap low-water and `l2 amiga` lowest 32,768 B (floor 20,480); no gap over 10 s in the log; `records dropped` 0; every drop counted (below) |

**`NetLoop STATUS` (Task 6 Step 5, `MAC=28:cd:c1:19:6a:38 ROUNDS=200`), cylinder 76 as the driver reads it:** MAC ok,
link 2, RSSI -47 dBm, version 1.10, flags 3, budget 8,192 B; 200/200 read, nosync 0, bad 0; sync starts at bytes
8-122 (scan 124); "cylinder 77 right after": 200/200 exchanges acknowledged (open question 2: measured, no problem);
RESULT PASS.

**Log counts (Step 8, from the seq 77 install to the end of the run):** `records dropped` 0; `pnet rx new` grew to 709;
`l2 from amiga` new 40 -> 709 (frames 549), over 0, bad 0; `l2 in` drop 3 (RX ring full); tx-no len/mac/type/clash 0,
err 0; `pnet: bad/refused` 0; cylinder 76: `l2 status` 730 status streams (one per arrival on cylinder 76), early 0, link up, RSSI -45; `distinct` on 512 lines,
clash 0, never SAME; `fw: update held` 0. Timing in the product path: delayed 48,749, late 189, short 11, skipped 177;
side-idx max per window 2,401..10,267 us, min 118..2,421 us (the cause of the high ones was not established).

**SRAM (Task 4 Step 13, `build-pnet2`):** .bss 420,008 -> 421,020 (+1,012 B); .data 10,456 -> 10,496 (+40 B, the
`dma_irq` RAM function grew from 0x170 to 0x198). Release image unchanged (`pnet_off_identical.sh master`: three
identical).

**Not measured:** **the busy-poll CPU share (spec §6, plan ruling 17) was not captured.** SELFTEST's timing lines scrolled
off in Task 5 (eth0 down) and Task 7 (eth0 up), so there is no online-against-offline figure; the operator did not
report Workbench or mouse feel. Phase 3 lacks this number; it can be measured later with the same SELFTEST.

**Rulings 1-18 (plan 2026-10-11), one line each:**
1. Phase 2 stays TEST-only (`WF_PNET_LOOP` / `WF_PNET_L2`); the release image does not change.
2. The timing spike runs on loopback-only builds, measured by NetLoop's `N=` echo.
3. Spike A and B are two commits; the timing is two plain CMake variables, not cache entries.
4. The delayed start runs from a core0 hardware alarm armed by the loop; `stream_stop(1)` cancels it.
5. The delay applies to a cylinder-77 side-1 start within the delay of the latest SIDE edge; later starts are at once.
6. Delay 2,360 us with a 120-byte lead-in (the planned arithmetic; the bench kept these values, but not for that reason).
7. Cylinder 76 side 1 streams eight identical status records, one per 124 bytes (992 B), from a buffer of its own.
8. Cylinder 76 side 0 is silent, so the prepared cylinder-77 batch is never overwritten.
9. Cylinder 76 stays write-protected, so his config tool's write fails visibly.
10. No status record is streamed until core1 has published the MAC; an earlier open fails and is counted (`early`).
11. Link 2 while the station is joined, else 0; RSSI is core1's heartbeat sample, 0 before the first.
12. The Amiga's frames are decoded straight into the TX ring's slots; the 32 KB scratch is gone.
13. A malformed frame in a batch with a good header still takes the batch; it and later frames are dropped and counted.
14. Batches to the Amiga stay at most 20 frames; only parsing the Amiga's batches goes to 255.
15. NetLoop 1.3 adds `SCAN=`, NetLoop 1.4 adds `STATUS` (his driver prints nothing on the Amiga).
16. The transfer test is a 204,800-byte ftp fetch from pyftpdlib; KB/s comes from the server log.
17. The driver's busy-poll cost is measured, never gated (not captured, above).
18. No web or server change, so no e2e.

**Corrections to the spec 1-7, one line each:**
1. §3.2: the scratch can overflow under RLE (a 1,514-byte zero frame packs to about 32 B), so frames decode into the ring.
2. §3.2: with no scratch, nothing is refused for size; frames past the ring's free space are dropped and counted `over`.
3. §3.1: a write to 76 cannot be captured (`pnet_df1_wprot` refuses it before WGATE); 76 stays write-protected.
4. §3.3: "every build" means every build that serves batches (L2); `pnet_off_identical.sh master` passes unchanged.
5. §3.4: cylinder 76 needs no timing; its reads often follow a step, which has no measured timing.
6. §3.1: offsets 138 and 140 are named both ways in his source; the spec's (Amiga) names are right, and 138 is the Amiga's batch budget.
7. §2 row 4: the 124-byte bound comes from the payload read (`compressedSize + 24 + 128`), not from `findDataOffset`.

**Rulings and deviations during execution** (SDD ledger `.superpowers/sdd/2026-10-11-paulanet-phase2-rob-driver/progress.md`):
- Pre-flight: Task 1 Step 1 was stale (worktree and branch existed), so only the env setup was done; `pnet_go_cancel()`
  goes first in the DISK branch of `pnet_serve_df1`; plan corrections 1-5 and ruling 8 override the spec text; spike B's
  alarm start became product code (the spec said none kept); "never run NetLoop while eth0 is up" reads "no mode that
  opens DF1" (SELFTEST exits before trackdisk opens); the ftp syntax was settled by reading AmiTCP_NG's `ftp.c`.
- Task 1 review (code): Approved, 5 minors. Fixed M1 (cancel before clearing `g_pnet_echo_live`), M2 (`pnet_go_due`
  only for the output track) and M4 (separate `short` from `late`) in the spike B commit.
- Task 1 spike B review: Approved, 3 minors (a skipped alarm start left side 1 silent, `delayed` counted skipped starts,
  `short`/`late` counted commit restarts); all fixed (079db75) before publishing. DEVIATION: counters saturate at 999 /
  9,999 to fit the 88-byte log buffer; the 5 s window keeps them far below that.
- Spike C: operator ruling to try 3,200 us after gate (a) failed; it disproved the INDEXSYNC hypothesis. Spike D:
  operator ruling for a measurement (NetLoop 1.3.1, so the plan's "1.4" name stays free). Spike E and the gate change:
  above.
- Task 2 review: Approved; one Important (the non-L2 loopback echo is not capped) waived because the echo returns what
  the Amiga wrote and no driver-facing build uses it; two minors fixed (`PNET_DRIVER_MAX_READ`, test finds the sync in
  the built buffer).
- Task 3 review: Changes requested; Important (the worst-case `l2 from amiga` line was 88 chars and truncated in
  `char[88]`) fixed by saturating all `pnet_l2_log` lines (80f3f1c); minor comment fixed; minor 2-byte payload counted
  malformed, accepted; minor (spec §3.2 scratch text stale) is amended in the spec.
- Task 4 review: Approved; minor (second RSSI radio call per heartbeat) fixed (1b2e27a); the record built per arrival and
  the config tool's failing write are recorded in the spec amendments; the many-start-point test covers one MAC only,
  parked for Phase 3 (a false sync on an unusual MAC would be rejected by the checksum).
- Task 4: NetLoop `nl_get16` exported rather than duplicated; log lines saturated to fit 87 characters.
- Task 6: ADF staged as `~/Downloads/paulanet-0afd5fa.adf`; STATUS run before the file copies (order does not matter).
  The first two copies failed because the ADF had not mounted yet.
- Task 7: ftp syntax probe replaced by reading `ftp.c`; the busy-poll figure dropped (above); the ftp server (pids
  65420, 65426) was stopped afterwards.
- A500 was off for every install, as required.

**Open questions, with what the bench answered:**
1. Why the read DMA starts when it does: **answered by D**: 1.0-5.4 ms after SIDE, peak about 2.6 ms; not from INDEX
   (spike C). Not read from the Kickstart ROM; the measurement was enough.
2. Cylinder-77 reads right after a step from 76: **measured, 200/200 acknowledged** in `NetLoop STATUS`; their sync
   timing was not recorded separately.
3. AmiTCP_NG's own DHCP and ARP through the sorter: **answered**: it got a lease, pinged and resolved; no broadcast-flag
   or link-local problem appeared.
4. Rob's written grant under `docs/`: **still owed**; Phase 3's driver disk needs it first.
5. The Mac's firewall for the ftp server: **it was turned off** for the run.
6. RSSI staleness: RSSI read -47 then -45 dBm in the status record; the driver only logs it; no issue seen.

**Off switch and rollback.** Off at runtime: on the Amiga, reboot without running `AddNetInterface eth0`; on the board,
set DF1 to Off on the card (every Phase 2 path needs DF1 on with a disk). Rollback: the registry refuses a lower
sequence, so leaving this TEST build needs a release at a higher one: master (with this branch merged or not) built
with both options OFF, as 1.10.3. The release image is unchanged by Phase 2. The operator decides when.

### 3bh. PaulaNET Phase 1 (layer-2 sharing) -- TEST build 1.10.1+gcdf9711, seq 70: PASSED on the A500 (2026-10-11)

**Verdict: every Phase 1 acceptance item passed.** The A500 got its own lease from the operator's router through the
board, and ARP to the router worked 1,000 times in a row, while the board stayed online and DF0 saved. Bench: A500
(PAL), KS 3.1, Workbench 3.1 + AmiTCP_NG on IDE; NetLoop 1.2 from SYS:C (SELFTEST PASS: equivalence ok); DF0
Workbench3.1, DF1 Storage3.1 (the operator's 3.1 set; the plan's "Locale" was another set's disk 2). Board MAC
28:cd:c1:19:6a:38. **Merged to master 2026-10-11 (44aad9a); release fw 1.10.2 (seq 71, GitHub fw-1.10.2) carries the
pio2 fix and nothing of WF_PNET_*.** **Phase 2 decided (operator, 2026-10-11): use Rob's PaulaNET.device as is, no
copy of our own** (no technical debt keeping a 1:1 port) -- the board must then serve his status cylinder 76 and
match his to-board header format (open question 7). Deferred minor: a BOOTREQUEST's IPv4 source is not learned
(the ACK teaches the address anyway).

| step | what | result |
|---|---|---|
| 2 | DF1 holds a disk | PASS (Storage3.1, read-only as DF1 v1 is) |
| 3 | `NetLoop DHCP MAC=…` (acceptance 2) | **FAIL on seq 69, PASS on seq 70** (below): OFFER from 172.16.10.1, Amiga 172.16.10.231, board stays 172.16.10.229, `distinct`, clash 0 |
| 4 | `NetLoop ARP` (acceptance 1) | PASS: router 172.16.10.1 is at 74:ac:b9:1c:81:d7; 1/1, 50.4 ms |
| 5 | `ARP ROUNDS=1000`, card online (acceptance 3a) | PASS: 1000/1000, median 50.9 / p95 86.8 ms; 870 replies found on the send exchange (information) |
| 6 | the same during `copy c:dir df0:pnettest` (3b) | PASS: copy without requester; 1000/1000, 50.9 / 88.3 ms, 1 batch resent; 8 DF0 track writes (69/70/80) all `ALL bad 0`, applied, uploaded; no batch lost to DF0 |
| 7 | eject DF0, remount, `ARP` (3c) | PASS (eject cleared DF0+DF1, remount 12 s later, DF1's next disk 4 s after) |
| 8 | Ctrl-A-A, then two `ARP ROUNDS=1` | PASS: drained 4 then 1 stale frames, each its own reply (186.2 and 86.2 ms, none on the send exchange). Needs `NetLoop DHCP` first: the lease lives in ENV:, which a reboot clears (the plan missed this) |

**The step-3 failure and its fix (931ba9c, cdf9711; reviewed, 4 minors fixed).** On seq 69 the DISCOVER reached the
radio but every following empty poll was refused as `mode` (14 B; bad 24/25, then 83/84), so the OFFER never got
back. Paula's cell is 7 colour clocks -- **1973.6 ns PAL, 1955.6 NTSC, not 2000** -- and an empty batch's raw
header (checksum, data_size, compressed_size all 0) is a 59-cell gap; the board read it as 58 and every later bit
moved. Phase 0 never sent a gap that long. `pnet_rx.c` now fits cell and pulse low time by least squares over the
sync and the first short intervals and counts any gap of 24+ nominal cells with the fit; shorter intervals keep
Phase 0's rounding. Host: an empty batch at PAL/NTSC failed 300/300 before, 0 after; a measured sync is clean to
+-80 ns jitter, an **implied sync only to +-15 ns** (the fit then has only the magic's 2- and 4-cell intervals; the
bench quantum is ~13 ns, every seq-70 capture was pre-armed, and a refused poll is rewritten). TEST-only code: the
release image does not compile `pnet_rx.c`.

**Serial log, seq 70 (75,344 lines, 0 `records dropped`):**
- **acceptance 4, heap:** 32,768 B at idle (baseline) and the lowest in every `pnet: l2 amiga` line: 32,768 B
  (floor 20,480);
- l2: in a 4 / b 2012, drop 0, sent 2008, err 0; tx-no len 0 mac 0 type 0 clash 0, full 0; ack 2009;
- captures: rx 2340, all new, **bad 0, refused 0**; pre-arm used 2340 of 6963 arms, df0 6, **stray 0**; restarts
  4662 (side), side-idx max 5.5 ms; `ready max` median 1.8 ms, max 3.5 ms (the max during the DF0 write);
- **pio2 / DMA DREQ-credit risk (Task 1):** no NOSYNC, no stray, no refusal, every DF0 `write:` line `ALL bad 0`. The
  `lead` statistic was empty (0/0/0) because every capture was pre-armed and pre-armed captures are excluded, so the
  lead-0 signature could not be read either way;
- `fw: update held` never appeared (no update was offered while the network was in use).

**Rulings 1-15 (plan 2026-10-11), one line each:**
1. Phase 1 is TEST-only (`WF_PNET_L2` requires `WF_PNET_LOOP`); product integration is Phase 3.
2. The pio2 CTRL race fix is in all builds: flux_in enabled once, captures gated by their DMA channel.
3. The board changes little: only unicast to the Amiga's IP and DHCP replies to its xids go Amiga-only.
4. The Amiga's identity is learned on core1 from its own frames (ARP, IPv4 source, ACK yiaddr).
5. DHCP replies are sorted by xid, not chaddr.
6. The board's client-id is 61,9,0,'w','f',MAC (L2 builds only); the router kept the board's address.
7. Clashes are refused and counted; option B (MAC rewrite) not built.
8. Fixed-slot SPSC rings in PSRAM (RX 64x1536, TX 32x1536), `__dmb` handoff.
9. Frames reach the radio from a 2 ms async_context worker on core1 (8 per tick).
10. Frames leave the RX ring only when the Amiga acknowledges their batch.
11. NetLoop takes the board's MAC from `MAC=`.
12. OTA installs only after 10 s of cylinder-77 quiet and an empty TX ring (host-tested, not benched).
13. Heap low-water sampled every core0 pass.
14. NetLoop increments its counter on every write, polls included.
15. No web or server change, so no e2e.

**Rulings made during execution** (SDD ledger `.superpowers/sdd/2026-10-11-paulanet-phase1-l2-sharing/progress.md`):
no side-0 pre-build during an Amiga write; the OTA quiet timer counts side-1 re-reads only while DF1 is selected with
its motor on; NetLoop drains the board's outstanding batch after a resync (fixed a deterministic stale ARP PASS);
early replies are information only; over-long `MAC=`/`IP=`/`ROUTER=` are refused; the bench fix belongs in the
board's decoder, not NetLoop (Rob's driver sends the same empty header). Deviations: a second final-review fix wave
(72bac40) against the skill's one-wave rule; a controller ruling on lwIP RELEASE that was wrong and reverted; a
Task 3 reviewer used a name-pattern `pkill` (said to have hit only its own process), reported to the operator.

**Corrections to the spec 1-7, one line each:**
1. The send cannot run from core1's loop (blocked in the long poll); it runs in the network context.
2. "Broadcasts go to both" yields to the filter list.
3. The netif input hook is confirmed (`cyw43_lwip.c:272-289`); core1 re-checks it every pass.
4. `LWIP_HOOK_DHCP_APPEND_OPTIONS` is confirmed for every DHCP message, RELEASE included (`dhcp.c:1366`).
5. The OTA gate reads DF0's motor only; ruling 12 adds the network rule.
6. Frames are parsed into the PSRAM echo store first, then copied into fixed slots.
7. pio2 has no lock and no free sibling block (ruling 2).

**Open questions, with what the bench answered:**
1. Router: **answered** -- separate leases (Amiga .231, board .229), OFFER and ACK sorted Amiga-only by xid.
2. PSRAM visibility with `__dmb` only: no corrupt frame in 2,340 batches; not proven, not contradicted.
3. When the pio2 fix ships: proven on the bench today (DF0 write-back under traffic, stray 0); ships with the next
   release -- the operator decides when.
4. Rob's written grant under docs/: still owed (Phase 2 redistributes his driver).
5. AmiTCP_NG's own DHCP behaviour: untested (NetLoop hand-makes frames) -- Phase 2.
6. Status cylinder 76: Phase 2.
7. New: does Rob's driver send the to-board DataHeader raw (as ours does) or MFM (the research doc §1.2 says "The
   MFM header")? The board's fit handles either gap, but Phase 2 must check the format against his driver.

**Known limits:** a board reboot while NetLoop runs can, with probability ~1/256, meet a counter that matches (the
resync reads the board's counters, so this needs the board to restart, not the Amiga). The implied-sync tolerance
above. Off at runtime: set DF1 to Off on the card. Rollback: a release at a higher sequence (the merged branch built
with both options OFF).

### 3bg. PaulaNET Phase 0 (DF1 cylinder-77 loopback) PASSED on the A500 (2026-10-10/11)

**Verdict: the Phase 1 bar is met.** >= 15 KB/s one way at N=8000 (measured 18.3, 19.3 with READS=1) and a median
round trip <= 250 ms at N=64 (measured 51.2, 25.4 with READS=1). Bench: A500, KS 3.1, 1 MB chip + 8 MB fast,
Workbench 3.1 + AmiTCP_NG on IDE; NetLoop 1.1 (68000 asm codec) from SYS:C; board TEST fw 1.10.0+g49974e0 (seq 67).

| run (seq 67) | rounds | one-way | rtt median / p95 / max ms | retries |
|---|---|---|---|---|
| N=64 | 1000/1000 | 1.2 KB/s | 51.2 / 60.0 / 95.7 | 0 rewrites, 35 nosync, 3 short |
| N=1500 | 1000/1000 | 11.6 KB/s | 117.8 / 183.3 / 366.9 | 1 rewrite, 149 nosync, 5 short |
| N=8000 | 1000/1000 | 18.3 KB/s | 422.6 / 435.0 / 626.4 | 0 rewrites, 25 nosync, 7 short |
| N=8000 READS=1 | 1000/1000 | 19.3 KB/s | 397.9 / 419.6 / 692.5 | 0 rewrites, 24 nosync, 17 short |
| N=64 READS=1 | 1000/1000 | 2.3 KB/s | 25.4 / 38.4 / 68.9 | 0 rewrites, 44 nosync, 9 short |
| N=64 ROUNDS=200 during `copy df0:#? ram:x/ ALL` | 200/200 | -- | 96.3 / 560.9 / 1191.1 | 1 rewrite |
| N=64 ROUNDS=100 after Ctrl-A-A | 100/100 | -- | 51.0 / 55.2 / 90.8 | 0 |

Zero mismatches in every run. Board side throughout: `bad 0`, `stray 0`, no refusals, no implied syncs, restart
~35 us. **DF0 save with DF1 parked on cylinder 77:** `copy c:dir df0:pnettest` -- 8 DF0 track writes (69/70/80),
every one `ALL bad 0`, applied and uploaded; no "lost to DF0 writes" warning (the pre-arm's `df0` counter is not
printed in a window with no pnet traffic, so that count itself was not seen).

**What it took (branch feat/paulanet-prearm on top of feat/paulanet-phase0, neither merged):**
- pre-armed raw capture (f6f36cd) and a 200 us echo INDEX pulse (04d15c3): writes caught from their first edge;
- NetLoop's codec in 68000 asm (b96c1b4..9196dcd): encode 735 -> 57.5 ms at N=8000;
- **the echo built at the commit, not at the SIDE edge (0c89f65):** at N=8000 the build took ~3.7 ms after the
  side change and the Amiga's reads found the sync 195-305 bytes in, past the ~184-byte margin -> 641/1000;
- **a 200-byte echo lead-in (49974e0, board only; the Amiga's read sizes keep PaulaNET's 120):** with the fast
  restart the sync was found 0-40 bytes in or missed (2,943 nosync, 876/1000).
- **Measured, not explained:** both runs put the Amiga's read DMA at ~2.4-4.2 ms after the SIDE edge whatever the
  board's INDEX did -- contradicting the earlier ROM reading that INDEXSYNC waits for a new edge. The 200-byte lead
  covers it; about a quarter of reads now find the sync >= 128 bytes in (few short reads). If Phase 1 needs margin
  back: start the stream at a fixed delay after the SIDE edge (ISR/alarm) and trim the lead.

**Minor, owed:** `side-idx max us` saturates (9999999) when the restart precedes the SIDE ISR's stamp (negative
latency) -- clamp it; deferred minors in the SDD ledger (pre-arm stray hold-off M1, plan text, comments).

**Off switch / rollback:** the loopback exists only in WF_PNET_LOOP=ON TEST builds (publish refuses the marker
without "TEST build" notes; OFF image proven identical to master by tools/pnet_off_identical.sh). To leave the
bench state, target the board back at the 1.10.0 release; DF1 then serves cylinder 77 as disk data again.
The bench board still runs TEST seq 67 as of this writing. **Merged to master 2026-10-11 (7a2aaab)** (operator: merge,
roll back). Rollback REFUSED by the board (`would_roll_back`: 59 < 67), so leaving TEST needs a new release at a
higher sequence (a GitHub release too) -- awaiting the operator's go. Phase 1 plan being drafted (operator chose
"Plan Phase 1"): docs/superpowers/plans/2026-10-11-paulanet-phase1-l2-sharing.md.

### 3bf. fw 1.10.0: NFC icon layout element; setup portal re-raise hang FIXED; Joining page (2026-10-09)

- **NFC icon as a layout element (merged 903d993):** element id 9 (show/hide, 1x/2x, x/y), hidden by default, so
  existing layouts are unchanged (the firmware never drew an NFC icon before). States: contactless mark (reader
  present), struck through (absent), cut out of a lit square (tag write waiting). Editor offers it only to boards
  reporting >= 1.10.0; the layout PATCH refuses it (409) for older ones. From 1.10.0 the decoder SKIPS element ids
  above EL_LAST instead of refusing the layout (future elements will not blank a 1.10.x board). 128x64 boards: the
  boot/setup/connecting screens now draw like 128x32, at the top (the 2x title cut "Setup needed"/"wifi-floppy").
  The error screen is never shown on a board. Not yet seen on glass.
- **Setup portal re-join bug -- the cause (bench 2026-10-09 on 1.9.3, then host repro on real lwIP):** the portal
  closes its HTTP connections itself, so they sit in TIME_WAIT on port 80 for 120 s; without SO_REUSE, re-binding 80
  failed (ERR_USE) and `fatal_setup_failure()` spun silently. Any re-raise within 120 s of a submit (wrong password,
  used pairing code) hung core1: the chip still did WPA2, so the phone joined with "no internet" and no captive
  page, until a reboot. **Fix (merged):** `SO_REUSE 1` in lwipopts.h, SOF_REUSEADDR on the HTTP listener only;
  portal_stop() aborts connections it owns; a setup failure logs step + lwIP error and reboots via core0
  (`fw_rom_request_reboot`). **Caveat:** a fresh USB install that has not paired is unconfirmed, so that fallback
  reboot lands in BOOTSEL (same as the old hang + power-cycle). Review (opus): global SO_REUSE changes nothing for
  sockets without the flag (TLS client, DHCP client unaffected), +212 B code.
- **Submit now answers a "Joining <SSID>..." page** (operator request) and waits up to 2 s for the phone's ACK before
  the AP goes down. iOS may still close its captive sheet when the AP disappears.
- **Bench re-pair 2026-10-09:** WifiFloppy1 was deleted and re-paired; its device id was then 1615a94a-f312-4768-a138-
  9e55d2f32aee (re-paired again for the 1.10.0 bench, see below). A phone took 60 s from ASSOCIATED to AUTHORIZED once -- watch it.
- **Bench PASSED 2026-10-09 (1.10.0+ga0fda4c, seq 59):** submit with a used code -> `submit page delivered (5 ms)`
  -> rejected -> portal re-raised 1.4 s after the submit and came UP (the exact 1.9.3 hang case) -> phone re-joined
  14 s later, AUTHORIZED in 2 s, DHCP ACK; a fresh code then paired (`register: OK`) with the Joining page shown.
  Device id is now 9da6634a-1cde-46f1-a86b-a3fab2b0156a (name restored). The 1.9.3 fix also held: 1.10.0 installed
  with the Amiga off. **Still owed:** the NFC icon on glass (tick it in the editor; expect the struck-through mark).

### 3be. OTA stall at "queued" -- FOUND and FIXED, fw 1.9.3+g73836df (seq 58, GitHub fw-1.9.3) (2026-10-09)

- **Cause (bench-proven with the 3bd diagnostics build):** switching the Amiga off drops the floppy-bus pull-ups,
  every input reads low, and sel_mtr (which latches MTR only on a SEL0 fall) caught `motor: DF0 ON` from the
  power-down. Nothing cleared it, so the OTA idle gate never passed: an offered update downloaded in ~2 s, logged
  "queued" (it was STAGED, waiting for idle) and waited until the Amiga was powered again (bench: Amiga on ->
  `motor: DF0 off` at the first select -> `fw: applying` 9 s later). The "OTA download fails after long uptime"
  backlog entry was this same stall -- CLOSED.
- **Fix:** src/bus_power.c (host-tested, 65 checks): all seven inputs low for 2 s = bus unpowered -> clear both
  motor flags and re-arm each sel_mtr; while unpowered, no write capture starts and the latch is re-cleared on
  every 100 ms sample (review I1, 1.9.3); `bus: powered` when any input goes high. `fwdiag:` now every 10 min plus
  on change during an update. Merged 9af6dc4 (1.9.2) + 73836df (1.9.3).
- **Bench:** 1.9.2 logged `bus: unpowered` 2 s after power-off; TEST 1.9.2+g538a5bd (seq 57) and then 1.9.3 were
  each offered with the Amiga OFF and applied by themselves (staged idle=YES, applied ~26 s later = next poll).
  **Owed:** Amiga on -> `bus: powered` + normal motor lines (does not by itself prove the re-arm; review M1).
- **Review notes (opus, verdict bench it):** a running Amiga cannot hold all seven low for 2 s (reset releases
  lines high; X-Copy dual-drive writes still flip SIDE/STEP). **M2 (pre-existing):** sel_mtr's 8-deep FIFO drops
  pushes in the power-up burst; heals on the next motor change. **M3:** the DF1 store, previously blocked for as long
  as a power-down latched "on", now stores after 20 s quiet with the Amiga off -- intended, not benched.
  Rev A (no pull-ups) may float rather than read all low; untested.
- **Portal re-join** diagnostics (`portal: sta ...`) ship in 1.9.2+ -- bench script in
  .claude/worktrees/fw-diag/DIAG-REPORT.md section 4, bug 2; not run yet.

### 3bd. Cover override, upload from URL, device delete + .lzh; firmware diagnostics TEST build (2026-10-09)

- **W1 device delete + .lzh -- merged 1fc980b** (see the backlog entries below, now shipped).
- **W2 a title's own cover -- merged 44e1f23.** PUT/DELETE/GET `/api/games/[id]/cover`, org-scoped (foreign or
  missing title: the same 404), 2 MB streamed cap, type from magic bytes, served with nosniff + sandbox CSP and only
  when this org's title names that digest. Stored at `cover/<sha256>` (the digest of the STRIPPED bytes). Column
  `games.cover_override_sha256` (migration 0033, applied to the live DB 2026-10-09 before the merge). Metadata is
  stripped at upload (src/lib/cover-strip.ts): JPEG APP1/APP13 dropped, Orientation written back, everything after
  EOI cut; PNG text/eXIf chunks; WebP EXIF/XMP. Weekly blob GC has a cover pass: 7-day grace, re-checks references
  just before deleting, refuses when no title names a cover but some would go; a failed re-check deletes no cover.
  Dry run 2026-10-09 after deploy: 1 stored cover, 0 to delete, 26 unreferenced disk objects (normal).
  - Reviews: opus review merge (M1-M7), fix wave, re-review merge (N1 fixed by me; N2 parked).
  - Parked: **N2** PNG/WebP lose an Orientation tag on strip (cameras rarely make these); **M4** GET serves the
    stored content type rather than re-sniffing; **M5** no per-org cover quota; a malformed image is stored with
    its metadata (walkers return input unchanged rather than guess) -- operator may prefer refusing.
- **W3 upload from a URL -- merged e7b058c.** `POST /api/ingest/url` (src/lib/url-fetch.ts, url-ingest.ts,
  ingest-complete.ts `registerUploads()` shared with /complete). http/https, ports 80/443, DNS resolved in-process,
  every address must be public (any private record refuses the host), socket pinned to the vetted list (IPv6/IPv4
  fallback via autoSelectFamily), every redirect re-vetted (max 3), 20 MiB, 25 s overall, coarse error codes,
  `agent:false` (env proxies ignored). zip/gz unpacked with caps (20 images counted from the central directory
  before inflating; 4 MiB per member; gzip output 2.5 MiB). Browser zip path now capped too, and a refused
  member's inflate work counts toward the total (one bomb named 65,535 times no longer freezes a tab).
  - Two opus security reviews + fix re-review: no bypass constructed. e2e happy path fetched
    https://raw.githubusercontent.com/cnvogelg/amitools/main/test/disks/empty-dd-ofs.adf (E2E_URL_UPLOAD_FIXTURE).
  - Parked: rate limit is per instance (move to a DB counter); https->http redirects allowed (still vetted);
    `address_not_allowed` vs `unreachable` is a small DNS oracle (accepted).
- **LHA decoder allocates the header-claimed size** (up to 4 GB) -- LHA from a URL is refused until readLha gets a
  size guard like readZip's. Backlog.
- **e2e `disk-drag-drop.spec.ts:345` ("a move by drag leaves the entry's block number unchanged") fails on master**
  (seen 2026-10-09 on 44e1f23 and e7b058c; no move request is ever sent). Not caused by W2/W3. FIXED (test bug): the
  grip sat in dnd-kit's bottom auto-scroll zone (y~583 of 720), so the window scrolled the target away mid-drag and
  the drop had `over = null`. `dragOnto()` now parks the target mid-viewport first; spec 6/6. A real user's drag
  is fine (the pointer follows). `collections.spec.ts` has its own `dragOnto` with the same pattern -- it passes
  today, but fix it the same way if it starts failing after a layout change.
- **F1 firmware diagnostics -- TEST build 1.9.1+g722ff3d, seq 54 (branch fix/fw-diag 722ff3d, not merged).** Logs
  `fwdiag:` (fwu phase, retry_at, idle inputs, pad levels) every 60 s, `motor: DF0 ...` on every motor change, and
  `portal: sta ...` association/auth/DHCP changes. Code reading: a "queued" stall is most likely a STAGED update
  waiting for idle; the motor latch (floppy.pio:148 records MTR only on a SEL edge; main.c:778) can stick ON when
  the Amiga powers off with MTR falling before SEL, so the idle check (main.c:2372) never passes until a reboot.
  The "download fails after long uptime" entry is probably the same stall (1.7.8/1.8.0 logged staged as "queued").
  Bench script: .claude/worktrees/fw-diag/DIAG-REPORT.md section 4. Not yet installed on the board.

### 3bc. DF1 second drive -- SHIPPED 2026-10-09 (fw 1.9.0+gde4e92b, seq 51, master 0b853ca)

**Phase 3 bench passed on the A500 rev 8a.1 (2026-10-09):**
1. 1.9.0 shows the control enabled, set to Off, "Set on the board".
2. Switched on from the web with Workbench running: "Set on the board"; `info` shows DF0 only until a restart.
3. After Ctrl-A-A, DF1 Storage3.1 is listed.
4. **C1 fix proven:** with USB unplugged, an Amiga power-cycle (the board boots from the Amiga's power) gives DF0
   and DF1 at the first cold boot; boot log `df1: next disk of the set at boot (stored)`.
5. Switched off while running: DF1 is listed but empty (no phantom disk); after Ctrl-A-A, DF0 only.

**Owed:**
- step 6, the df1Seen refusal with the real external drive, plus Phase 1 step 5 (real external DF1 regression);
- Phase 2 step 8 (real 2-disk games), when the operator finds DF1-capable games.

The plan ledger (every ruling R1-R17 and every deferred minor) is in
`docs/superpowers/plans/2026-10-08-df1-second-drive-ledger.md`, and the final review is beside it.
- **Final review (before merge) found C1:** the setting was persisted only with DF0 empty, so it was lost at every
  power-off. **I1:** after a re-pair the card said Off while the board ran DF1. **I2:** a 1.8.x rollback hid that
  DF1 was on. All three were fixed and re-reviewed before release. The bench missed C1 because the board was
  powered over USB.

(Earlier in-flight notes follow.)
 (plan `docs/superpowers/plans/2026-10-08-df1-second-drive.md`, branch `feat/df1-second-drive`)

Run subagent-driven from the worktree `.claude/worktrees/df1`. The ledger is in the worktree at
`.superpowers/sdd/2026-10-08-df1-second-drive/progress.md`; trust it and `git log` after a context reset.
- **Phase 0 SHIPPED 2026-10-08:** master 4961c74, fw 1.7.6+gfeb9538 (seq 45), confirmed on WifiFloppy1, migration
  0031 applied to the live DB. The board reports `sel1Wired` / `df1Seen`, and the card shows "DF1 line:
  connected / no signal yet" and "Other DF1 drive: detected / none seen". The first reading after the OTA reboot
  was false/false, which is expected: the Amiga had not restarted since the board booted.
- **Controller rulings (ledger):** versions shift (Phase 0 = 1.7.6, Phase 1 = 1.7.7, then 1.8.0, 1.9.0). This
  section is the plan's "3bb". Task 22 (help) runs before Task 21 (card setting). Phase 2 bench step 8 (games) is
  deferred until the operator finds DF1-capable games.
- **Deferred minor for the final review:** with the board kept powered over USB, three Amiga power-event bursts
  could each add one DF1 step and latch `df1Seen`. On Amiga power alone the count resets at power-on.
- **Phase 0 bench (operator, one step per turn):** 1. power-cycle the A500 without the external drive and expect
  "DF1 line: connected" and "none seen". 2. Serial before power-on: record the `pio claims:` line, and the lowest
  heap low-water after a mount plus one minute. 3. Optional: the external drive makes the card read "detected".
- **Phase 0 bench step 1 PASSED (2026-10-08, after a correction).** The card first stayed "no signal yet", and I
  wrongly concluded the A500's internal connector lacks SEL1 and put DF1 on hold for a flying lead. The operator's
  A500 rev 6 schematic (`docs/schematic/A500_R6.pdf` p.8; rev 8 is the same) shows **CN11 pin 12 = `_SEL1`** (pin
  14 `_SEL2` is not connected), so no lead is needed and the hold is lifted. The real fault was a Task 2 defect:
  a change in the SEL1 readings never made a status report owed, so the server kept the value from before the
  Amiga's power-on. The serial log had also dropped 2,736 records over the boot. A forced status report (display
  re-save, v16) delivered `sel1Wired: true`, `df1Seen: false`. The fix (Task 2, fix round 1) ships as **1.7.7**,
  and Phase 1 becomes 1.7.8.
  - **Lessons:** a stored reading can be stale, so check WHEN it was last reported before believing it. And a
    serial log with "records dropped" cannot prove an absence.
- **Phase 0 bench step 2, from the same boot (1.7.6):** `pio claims: pio0=7 pio1=3 pio2=1`. Heap low-water is
  36864 B (last printed 15 s after boot; re-read once on a quieter log before D2 is final). D2 is provisionally
  DD-only (36864 - 14336 = 22528 >= 20480).
- **Phase 1 SHIPPED 2026-10-09:** fw 1.7.8+g1dfbab3 (seq 47, published as a TEST build), behaviour unchanged.
  PIO programs take their select as a parameter; the status gate releases only on the deselect edge; flux_out
  side-sets only on the pulse; each drive's ID lives in its SM's Y (ruling R12: exec'd writes, with HD built in
  the unused ISR); flux_in and the sniffer moved to pio2; drive state is per drive.
  - **Bench passed:** `pio claims: pio0=3 pio1=3 pio2=7` with "radio on pio2"; Workbench boots on DF0 with
    `info` showing DF0 only; the HD ID reads 1759 KB; an `Echo` to DF0 reached the history.
  - **Owed:** step 5, a real external DF1 (the operator will do it later). The first install stalled because
    downloads failed transiently and the board backed off; a re-offer after a board power-cycle went through.
    The cause is unexplained.
  - **Decisions D1/D2/D4 (Task 5):** flux_in and the sniffer go on pio2 (17/32, sniff build 30/32); DF1's buffer
    is DD-only (heap floor 36864 - 14336 = 22528 >= 20480); the sniffer uses pio2 IRQ1.
- **Phase 2 SHIPPED 2026-10-09:** release 1.8.0+gba6de81 (seq 49; DF1 off unless set) and TEST build
  1.8.0+gc80afb8 (seq 48, DF1 on by default, bench only). **Bench passed on the A500 with the Workbench 3.1 set:**
  1. DF1 Storage3.1 listed at a cold boot.
  2. `dir df1:` lists.
  3. Copies from DF0 and DF1 at once ran with no errors.
  4. A write to DF1 is refused as write-protected, and no history version appears.
  5. Next disk: DF0 swaps instantly, DF1 empties and gets Extras after 4.1 s.
  6. DF1 survives Ctrl-A-A.
  7. The release build shows DF0 only.

  Step 8 (real 2-disk games) is owed until the operator finds DF1-capable games. **Heap low-water is now 20,480 B
  on both builds** (the DF1 buffer is .bss), exactly the R11 floor. The operator chose to look at shrinking the
  TLS buffers and to log why OTA downloads fail (see the OTA backlog entry).
- **Already known for Task 5:** the 1.7.4/1.7.5 boot log read `pio claims: pio0=7 pio1=3 pio2=1`. These look like
  SM bit masks, with the radio not counted. Task 5 must interpret them from the code before applying D1.

### 3bb. NFC: the RF field runs only during polls -- fw 1.7.5 (2026-10-08)

**SHIPPED:** master 9d919c0, 1.7.5+g9d919c0 (seq 44), self-installed and confirmed on WifiFloppy1.
- **Why:** the replacement Si512 module died as well. The 2026-10-08 boot scan shows only the OLED at 0x3c and
  `nfc: reader absent at 0x28`, the same as the first module on 2026-10-03. The board design is not to blame: on
  rev B, J3 and J4 each carry GND, 3V3 (Pico pin 36), SCL and SDA, with no 5 V and no on-board pull-ups, and the
  OLED shares both. What only the NFC module does is transmit, and the firmware kept the field on about 96% of
  the time (it went off only for a 10 ms cooldown around each poll).
- **Change (`nfc_reader.c`):** the field is off at rest. Each poll switches it on, waits 5 ms for the tag to power
  up (ISO 14443), sends WUPA, and turns it off again on every path back to idle (`enter_idle`). ST_COOLDOWN is
  gone, because the off time between polls already resets the tag. Duty with no tag is about 12%, bounded below
  15% in `the_field_is_off_between_polls`. The fake chip now models tag power-up
  (`SI512_FAKE_TAG_POWERUP_MS`), so a reader that talks before the tag has power finds nothing.
- **Not yet proven on hardware: no working module is fitted.** With the next module, check that taps are detected
  as before (including a fob lying on the reader and an armed write) and that the module stays cool to the touch
  after 15 minutes.
- **Other suspects, for the operator:** hot-plugging leads, and static from tapping tags. Bench rule: power off
  before (un)plugging any module. Diagnose the dead module with VCC-GND resistance with power off: near 0 ohm
  means shorted (overvoltage or ESD); a normal reading means the chip failed, which fits heat.
- **Rev C:** use keyed connectors (JST-SH / Qwiic) for the OLED and NFC, so a lead cannot go on reversed or
  half-seated (added to the rev C notes).
- **Also verified on serial today:** the 0.91" SSD1306 answers `status 0x43 -> SSD1306`, which closes 3az's last
  unverified item.
- **DF1 plan versions shift by one:** the plan numbers phase 0 as 1.7.5. That version is taken, so phase 0 is
  1.7.6, and the later phases move accordingly.

### 3ba. Backlog batch: drives-menu link, Mount on disk pages, help minors, weekly blob GC (2026-10-08)

**SHIPPED to master** (bf9d3fc, a1bc2a3, 1666911, 269ca1a). Rulings on the rest of the backlog are recorded
in place in §4 ("RULING 2026-10-08").
- **Drives menu:** the board's name, with an arrow, is a menu link to `/devices#device-<id>`. The card carries
  that id (and `scroll-mt-24`).
- **Disk page** (`/disks/[id]/files`): a bar with the holder line ("Not in a drive" / "Mounting to X..." /
  "In X") and the same `MountAction` as the game page's disk row (Pair a device / Mount / Eject / picker). It
  mounts the CURRENT bytes, also while an older version is shown.
- **Help minors:** the HFE "?" appears only on the first HFE row of a page. The nav pill estimate was re-measured
  at 1280 px: 312 / 386 with Admin (it was 248 / 322 before the Help item). The display topic now says 1.7.1+,
  covers SH1106, and says to unplug before swapping a panel. The "two stale comments" could not be identified; no
  source names them.
- **Weekly blob GC:** `/api/cron/blob-gc`, Sundays 04:00 UTC (`vercel.ts`). `planBlobGc` (pure, tested) plus
  `runBlobGc`. It reclaims unreferenced `blobs` rows and row-less objects under `adf/`.
  - References: disks, entitlements, disk_versions blob/image, devices mounted/desired/preload, write-session
    base, `derived_from_sha256`.
  - 7-day grace period.
  - Brakes: at least 90% of rows must be found in the store listing, and at most 25% of rows (floor 20) per run.
  - **It deletes only with `BLOB_GC_DELETE=1` set; until then every run is a dry run.**
  - **Dry run against production, 2026-10-08:** 1,385 objects, 120 rows (all referenced), 1,265 row-less objects
    (36 of them history deltas, kept). It would delete **1,068 objects, about 1 GB**, nearly all 880 KB ADFs.
    They pile up at 40-170 a day on e2e days since 2026-09-18, so **the e2e suite leaks edited-disk objects**
    that its teardown never finds. About 55 are from 08-30 to 09-14 and may be the operator's pre-wipe uploads;
    nothing can reach them now.
  - **ENABLED 2026-10-08 (operator approved):** `BLOB_GC_DELETE=1` is set in Vercel production, and production was
    redeployed. A one-off run the same evening deleted 1,068 objects with 0 failures; the store went from 1,387 to
    319 objects. A dry run afterwards found nothing to delete and passed the row-match brake. From now on it runs on
    the Sunday cron, which will keep reclaiming the e2e leak.
- **Verification:** vitest (blob-gc 21, help, drive-chips) green; tsc clean. Only the affected e2e specs were
  run, at the operator's direction (no full suite): game-detail, drive-chips and devices-page 43/43;
  disk-files-edit and disk-history 9/9.
- **DF1 rulings (operator, 2026-10-08):** go ahead. v1 is read-only and holds only the next disk of the set. When a
  real DF1 is seen, refuse, with an override behind a second confirmation. The sniffer may move, but report any
  tradeoff. Bench on a plain A500 with Workbench disk sets. Idea 4 is deferred until multi-drive games are found
  (most are NDOS). Add help items for each caveat. Models are A500/600/1200/2000/2500/3000(T)/4000(T). The
  "A5000" in older notes was a mislabel for the bench **A500 rev 8a.1** (operator, 2026-10-08), corrected
  throughout. Plan: `docs/superpowers/plans/2026-10-08-df1-second-drive.md`.
- **DF1 research (multi-disk ideas 3+4):** `docs/superpowers/research/2026-10-08-df1-second-drive.md`. Rev B can
  serve DF1 in firmware only, behind a per-board setting that is off by default. The questions for the operator
  are listed at its end.

### 3az. The 1.3" 128x64 panel is an SH1106 -- fw 1.7.4 (2026-10-08)

**THE OLED WORK IS CLOSED (operator, 2026-10-08: "close off the OLED display business for now, functionality as I
want it").** This covers 3ax and 3az. The 3ax re-pair step (5) and the "board reports its panel type" backlog item
are DROPPED, not owed. Don't raise them again unless the operator reopens display work.

**SHIPPED:** master 7ca13f0, 1.7.4+g7ca13f0 (seq 43), self-installed on WifiFloppy1. **Glass check PASSED 2026-10-08** on the 1.3" SH1106: "READY", wifi icon and 2x "No disk" are clean, with no edge column (so the 2-column offset is right). The default layout fills only the top 32 rows, by design (3ax).
  **0.96" 128x64 SSD1306 also PASSED 2026-10-08** on 1.7.4, swapped in with power off and working with no
  changes: "LOADED xsysinfo.. Disk 1 0/79" and icons are clean. This proves the new SSD1306 page-addressing path
  on 128x64 and closes 3ax bench step 2. The 0.91" 128x32 SSD1306 also PASSED on 1.7.4 the same
  day: the panel was set back to 128x32 with a custom layout (v14, acked, no error). **All three panels pass; 3az is
  closed on hardware.**

- **Symptom:** the operator fitted a 1.3" 128x64 module. Set to 128x32 in the DB, it drew only the upper half.
  Switched to 128x64 (v13, default layout), it showed random RAM noise over the whole glass, with one dark strip.
- **Cause:** an SH1106, not an SSD1306. It has no horizontal addressing (0x20) and no 0x21/0x22 windows. It also
  reads those commands' operands as its own commands (0x7F = start line 63). So every blit landed in one page.
- **Fix (`src/ssd1306.c`):** blits use PAGE addressing (0xB0|page plus column nibbles), which both controllers
  implement. SSD1306 init now selects it (0x20 0x02). The SH1106 gets its own init (0xAD 0x8B DC-DC, no 0x8D or 0x20)
  and a 2-column RAM offset. The controller is detected once in `ssd1306_init` from the status byte's low nibble
  (0x08/0x00 = SH1106, 0x03-0x07 = SSD1306; Meshtastic's test). An unrecognised value falls back to SSD1306, and the
  raw byte is logged (`oled: 0x3c status 0x.. -> ...`).
- **Unverified:** the detection byte has not been seen on serial for either panel (the SH1106 was evidently
  detected, since it draws correctly). The 128x32 SSD1306 has not
  been re-checked on 1.7.4: the blit path changed for it too (page mode instead of horizontal mode).
- **Layout:** the 128x32 custom layout (v11) was rejected on 128x64 ("panel mismatch", v12), so v13 is the 128x64
  default. The old blob, for going back to the small panel:
  `010008000201000000000000080178000000000003016e000000000001010e00000000000401000880020000060162180000000007016818000000000501001880000000`.
- **Devices card (ea65056, same day):** at the operator's request the card is no longer square (the 2026-09-24
  ruling is reversed). It is as tall as its content and grows and shrinks with the Change Display drawer. The grid
  uses `items-start`, so a neighbour does not stretch. Only `e2e/devices-page.spec.ts` was run (19/19); the operator
  said a full suite was not needed for this.
- **Backlog:** the server still does not learn the controller or the panel geometry from the board.

### 3ay. Device card as a drive bezel: the board's own OLED, Change Display drawer, Cancel (2026-10-08)

**SHIPPED:** master f8be49c (merge of `device-card-bezel`, feature commit 07aa84a); Vercel production build green.
No migration, no firmware change.

- **What it is:** each device card shows a drive front. The bezel's screen is the board's OLED drawn by
  `display.wasm` with the board's saved layout and the disk it last reported (`src/lib/live-display.ts`, text
  format copied from the firmware); ON and DISK LEDs and the Eject button sit beside it. Pressing the screen, or
  "Change Display" below it, opens the Display editor as a drawer framed in the bezel's charcoal; the bezel dims
  and blurs and cannot be pressed behind it. The drawer has a red **Cancel** (discards edits, sends nothing);
  Reset still restores the built-in default. `eject-button.tsx` was folded into `drive-bezel.tsx`.
- **The disk line under the bezel** is hidden once the board confirms the disk and comes back (dashed box) while a
  mount or eject is in flight or unconfirmed, because the screen still shows the old disk then. It stays in the
  accessibility tree (`sr-only`). Trap fixed on the way: `w-full` overrides `sr-only`'s 1px width, so the
  layout classes apply only while visible -- otherwise the mobile Devices grid scrolls sideways by 2px.
- **RULING 2026-10-08 (operator):** a bezel CANCEL and track/progress on the card screen are REMOVED from the
  backlog. Do not build them.
- **Deliberately unlike the mockup:** the bezel button always says EJECT (a CANCEL for a pending mount needs the
  gallery button's revert-to-previous-disk logic); no track number or download progress on the card's screen
  (the board does not report them, so none are invented); folded cards keep their square shape (an existing
  test requires it), leaving a gap above the bottom row.
- **Verification:** vitest 1690 green; device-page specs 61/61 incl. 3 new (screen names the disk; screen opens
  the drawer and the bezel is inert behind it; Cancel sends nothing). Full e2e (now **451** tests, ~1.7 h): run 1
  lost 94 to a dropped network connection (96 `fetch failed`; its teardown aborted, run 2's teardown swept the
  leftovers: 794 users, 800 invite codes); run 2 445/451, the 6 failures (admin-scan coverage, create-adf rename,
  delete-to-library, devices pairing code, live-state write-protect, mobile nav sign-up) all passed when rerun
  alone, and 4 of them had passed in run 1. **Operator ruling 2026-10-08: merge on that evidence** rather than a
  third full run.

### 3ax. OLED panel type and per-board layouts -- firmware 1.7.1 (2026-10-05)

**SHIPPED:** master 7815ff6 (feature), f36b99b (1.7.1). 1.7.1+gf36b99b (seq 40) self-installed and confirmed on
WifiFloppy1; the board reports `displayLayouts`. Spec `docs/superpowers/specs/2026-10-04-oled-layouts-design.md`,
plan `docs/superpowers/plans/2026-10-04-oled-layouts.md`. Migration 0030 applied to the live DB before deploy.
Full e2e 442/442 on the branch head (PORT 3103: port 3100 was held by an unknown 2-day-old next-server,
PID 11081, left untouched pending the operator).

- **What it is:** each board's panel (128x32 / 128x64) and running-screen layout (free placement, show/hide, 1x/2x)
  are edited under Devices -> Display. The preview is the board's own renderer (`display.c` + `display_layout.c`)
  compiled to WebAssembly (`public/display.wasm`, `pnpm display:wasm`; `test/run.sh` fails on a stale module).
  The server validates with the same C validator. The 128x32 default is byte-identical to 1.6.5 (16 golden
  framebuffers in `test/fixtures/display_golden/`).
- **Protocol:** poll `&displayAck=` (the highest version HANDLED, applied or rejected) / `displayVersion` in the
  body whenever the ack was sent; wakes when they DIFFER (a board with a stale higher ack after a cross-boot
  re-pair is reset). Binary `GET /api/device/display` = `[u32 BE version][u8 panel][u8 has_layout][blob]`.
  Status: `displayLayouts`, `displayVersion` (= ack), `displayError`.
- **Flash:** new `display_store` sector at top - 4 sectors (map: token -1, config -2, fw_state -3, display -4).
  The plan put it at -3, which is fw_state's OTA sector -- caught before Task 5. Written on core0 only with no
  disk mounted; core1 is now a flash-lockout victim too (`flash_safe_execute_core_init` on core1).
- **1.7.0 (seq 38) faulted at boot and is never to be installed:** core0's stack is the SDK default 2 KB under
  `PICO_USE_STACK_GUARDS`; the panel-aware `ssd1306_selftest` frame took the boot path to ~2480 bytes. It
  hard-faulted ~15 ms in, before USB enumerated, and TBYB reverted it twice. 1.7.1 gives core0 4 KB
  (`PICO_STACK_SIZE=0x1000`). 1.6.5's deepest boot path was ~1840 bytes, so this was close before.
  Test build 1.7.0+g95a6726 (seq 39) is published, notes "TEST build". Heap low-water 36864 (was 40960).
- **Rulings (the operator was told at plan handoff):** built-in screens (boot/portal/connecting/error) use the
  panel's default layout -- on 128x64 they sit at the top, not centred as the spec said; the device endpoint is
  binary, not JSON; a rejected layout still advances the ack. Others: the editor outlines only overlaps the
  renderer does not resolve; a save clears `display_error`; the editor shows "rejected" only once the board has
  handled the current version; a panel switch re-inits without the synchronous clear (`ssd1306_reinit`).
- **1.7.2 (seq 41, master 0f2d6bf):** 1.7.1 faulted ~1 s after boot when NO panel answered (g_disp was only
  display_init'ed when a panel did; core0 then rendered through a NULL layout). Fixed and confirmed on the board.
- **Bench 2026-10-05:** step 1 PASSED (128x32 identical on 1.7.1). Step 2 BLOCKED: the operator's 0.92" 128x64
  module answers nothing on I2C, and with it fitted the board does not boot or enumerate USB at all (likely a
  shorted module pulling 3V3 down). The operator is getting a replacement; 128x64 is unproven on hardware.
  Step 3 PASSED on 1.7.2 (custom layout applied within a poll; `display: version 2 stored` once the drive was
  empty; after a replug `display: stored version 3, 128x32, custom layout` at boot -- the boot/connecting screens
  stay default by design). Step 4 PASSED (layout v4/v5 stored while Kickstart clicked the empty drive, then
  Workbench booted cleanly). Editor preview now white-on-black like the glass (90c17c7).
  Step 5 (cross-boot re-pair) SKIPPED by the operator on WifiFloppy1 -- do it at the next real pairing (rev C or
  a fresh board). Step 2 (128x64) waits on a replacement module.
- **Bench owed (operator):**
  1. 128x32 looks unchanged on 1.7.1.
  2. Fit the 0.92" 128x64, choose 128x64 in the editor: the whole panel draws (not half), no stale half.
  3. A custom layout appears within one poll and survives a USB replug (drive empty at least once so it is
     stored: serial shows "display: version N stored").
  4. With the Amiga on and the drive empty, save a layout, then insert a disk and boot (the ~45 ms flash write
     runs with core0 IRQs off; check no step pulses are lost).
  5. Re-pair across a reboot onto a row with no layout: the glass returns to the default, the editor says Applied.
- **1.7.3 (seq 42, master 9b3bdea), confirmed on the board:** the device build now fails on any stack frame of
  ours over 768 bytes (`-Werror=frame-larger-than`, portal_net.c 1280; SDK/vendor exempt). Proven by putting the
  self-test buffer back on the stack (1176 > 768 fails). The self-test buffer is static. Largest frame: main, 616.
- **Backlog:** the server never learns which panel the board physically has (a re-paired 128x64 board shows as
  128x32 until the first save); the
  side-list test ids lack the device id; deferred minors are in the plan's ledger rulings above.

### 3aw. A save no longer waits for the long poll; rev B's "WDATA glitch" was a measurement artifact -- 1.6.4/1.6.5 (2026-10-04)

**SHIPPED:** 1.6.4+g5abe179 (seq 36) and 1.6.5+g3f4df0a (seq 37), both self-installed and confirmed on
WifiFloppy1. Each change had an independent review plus a scoped re-review of its fixes.

- **(a) A save made during a held long poll waited for the poll to return** (20 s on 1.6.3, 14 s on 1.6.1). Only an
  NFC tap could cut a poll short.
  - Fix: `src/poll_wake.h`, `poll_should_yield(tap, g_write_last_ms, mark)`, host-tested in `test_poll_wake.c`.
  - The mark is taken FIRST in each pass of core1's loop, before any `up_has_work()` (review: taken later, a write
    landing in between waited out the poll).
  - It is a cursor, so a seen write never cuts a later poll short and cannot hot-loop.
  - The preload shares the interrupt and runs only in a pass that just polled, so it always has a fresh mark.
  - Bench, 1.6.4: every capture was uploaded 0.2-0.6 s after it was written (version 18).
- **(b) The `short 1` in session-first captures (2,880 ns 10-02, 2,533 ns 10-04) was never the line.** 1.6.4 logged
  `write: lead N ns, shortest M ns at word K of T`, and the only sub-3000 ns value was **word 0**
  (`lead 2613 ns, shortest 2613 ns at word 0`). Every real interval in six captures was >= 3,333 ns.
  - Word 0 is arm-to-first-edge time: arming only restarts flux_in.
  - 1.6.5 keeps word 0 out of cells, ns_min/ns_max and `short`. It is still logged as `lead` and still fed to the
    decoder, before the first sync.
  - **Rev B's WDATA line is clean.** The large HD copy is still the stress test to run.
- **Known, logging only:** the decoder's `rng` (out_of_range) count includes word 0 whenever the lead is >= 9000 ns.
  That is why most `write: trk` lines read `rng 1` on a clean line. Left as is, because fixing it means touching the
  decoder for a log number.

### 3av. Unified firmware P1 -- board table and net_radio seam, firmware 1.6.3 (2026-10-04)

**PARKED 2026-10-05 (operator): P2-P4 wait until the Challenger boards are in hand. The ESPHost vs esp-hosted-mcu
decision is still open.**

**SHIPPED: 1.6.3+g4faf91a, sequence 35, installed and confirmed on WifiFloppy1 (rev B).** Spec
`docs/superpowers/specs/2026-10-04-unified-firmware-design.md`, plan `docs/superpowers/plans/2026-10-04-unified-firmware-p1.md`.
Run subagent-driven: 3 tasks, each reviewed, plus a final opus review ("ready to merge") and one fix wave.

- **Board table:** `src/board.{h,c}` holds `board_t` with `BOARD_PIM726`. `g_board` is a compile-time `const board_t *const`.
  - `floppy_io.h`'s `PIN_*` names are kept, but now read `*g_board`.
  - `board_check()` is host-tested (`test_board.c`): SEL0..DIR consecutive, SEL0 = GP2 until P2, no pin used twice,
    nothing on a radio pin, status pins inside the status_gate window.
  - It runs at boot and logs `board: pim726`. On failure it halts and drains the log; a TBYB trial image is reverted by
    the boot ROM watchdog.
  - The I2C instance goes through `board_i2c()` (`board_hw.h`).
- **WiFi seam:** `src/net_radio.h`, with `src/net_radio_cyw43.c` as the ONLY file that may name the chip.
  - Every lwIP lock call goes through it (17 lock and 27 unlock calls, 1:1), as do init, STA, connect, AP, the STA
    netif, MAC and RSSI.
  - `test/run.sh` enforces this with a case-insensitive guard on `cyw43` (comments stripped) over `src/` and
    `lwipopts.h`. It is proven by mutation.
- **Intended log changes:** the new `board: pim726` line, and `radio init failed, radio is dead` (was `cyw43_arch_init failed...`).
- **Proven:**
  - The old `cyw43_hal_get_mac(0)` and the new `net_radio_mac()` return the same bytes (pico-sdk 2.3.0
    `cyw43_ctrl.c:539`), so the portal SSID on the OLED always matched the AP's. The portal bench check was skipped.
  - Reading pins through the table costs one hoisted load in `gpio_isr` (measured in the Release ELF).
  - Bench 2026-10-04: boot and read OK, two DD saves OK (Workbench 3.1 Install v16, v17), the OTA trial confirmed,
    TLS still ~333 ms.
- **Deferred to P2 (from the reviews):**
  - `g_board` becomes a pointer set first in `main()`, and host tests need a way to select a second table.
  - The board table and PIN reads currently come from flash inside RAM functions. They are covered by the flash
    lockout; decide in P2 whether to make them RAM-resident.
  - PSRAM chip-select disjointness in `board_check`, and range checks on RDATA and the input pins.
  - Board-specific log strings: `radio up (RM2)`, and i2c_probe's `i2c1:` / "header pins 24/25".
  - The AP IP from `net_radio` rather than the CYW43 CMake macro.
  - The guard's comment stripping: multi-line `/* */` blocks cause false failures (reword the comment); a `//` inside a
    string can hide the rest of the line.
- **Found on the bench (both pre-existing, not P1):**
  - (a) A save that lands while the board waits in the server's long poll is held until the poll returns (up to
    ~25 s), because only an NFC event interrupts the poll. Seen: 20 s on 1.6.3, 14 s on 1.6.1.
  - (b) The FIRST write capture of a session twice showed one interval under 3,000 ns (2,880 ns on 2026-10-02 HD,
    2,533 ns on 2026-10-04 DD), with the data intact both times.

  Both are being fixed next.

### 3au. TLS handshake 3.8x faster: mbedTLS P-256 speed-ups -- firmware 1.6.2 (2026-10-03)

**SHIPPED and on WifiFloppy1 (rev B), sequence 34, `1.6.2+gcff84a9`.** Only `mbedtls_config.h` changed:
`MBEDTLS_HAVE_ASM` (bn_mul.h's UMAAL path on the Cortex-M33), `MBEDTLS_ECP_NIST_OPTIM`, `MBEDTLS_ECP_WINDOW_SIZE 5`.
Fixed-point optimisation was already on by default. No clock change and no floppy timing touched.
Measured from the board's own `tls: up ... handshake N` log:

| | handshake |
|---|---|
| 1.6.1 | 1,279 ms, 1,208 ms |
| 1.6.2 | 328 ms, 331 ms |

This settles the overclock question (150 -> 200 MHz would have saved at most ~25 % of the CPU part, at the cost
of re-proving the PIO timing): not needed. It also takes away the ESP32-C6 Challenger's TLS argument in the rev C
section. The host suite passed 4,749 checks.

**First self-installed update** (operator 2026-10-02: "I'm okay with you installing the firmware updates as you
see fit, there are no users on the system"):
- installed through `requestFirmwareUpdate` (the Update button's server path), using `.fw-target.mts`, which
  ejects first because a board applies firmware only with an empty drive;
- the mounted disk (HD Bench) was put back with `setDesired` afterwards;
- the Amiga had been off for about 50 minutes, judged from the serial log.

Merged without a second full e2e: the branch touched only `wifi-floppy/firmware/` (CMakeLists version and the
mbedTLS config), and the web tree is byte-identical to `e84528c`, which passed 437/437.

### 3at. Mount and eject from a library card; a ring shows what is in a drive (2026-10-02)

**SHIPPED (`e84528c`), full e2e 437/437.** Operator asks: cover art untouched, and icons like the NFC, delete and
browse controls.
- `card-mount-button.tsx`: HardDriveDownload to mount, Eject when held. A set asks which disk, and several boards
  ask which board (the NFC button's picker).
- The ring is its own element 2 px outside the card, so the link keeps its focus ring. Dashed means asked for or
  fetching, solid means confirmed.
- `drive-holds.ts` follows `mount-choice.ts` exactly: id first, digest fallback, and "Requested on X -- not
  confirmed" when the board is offline.
- **Review finding, fixed in both callers:** Cancel during a swap used to EMPTY the drive, ejecting the disk the
  board still held. It now asks for that disk again (`revertDiskId`). `e2e/library-mount.spec.ts` covers mount,
  ring states, eject, the set picker and this cancel.

### 3as. Disk-set polish, and one "Find on Demozoo or TOSEC" search -- 2026-09-29

**STATUS: merged to master together with 3ar (integration branch `integrate/polish-identify`), full e2e green.**

**Disk-set polish (`feat/set-polish`, operator's three reports):**
- "Move out of set" stays on the set's page; the toast offers Open (the moved-out disk's new title).
- A moved-out disk's new title is named after its uploaded file name without a disk-image extension
  (`.adf/.adz/.dms/.hfe/.ipf` only -- "Game v1.2" keeps its ".2"), else the TOSEC name, else "Disk"; never the Amiga
  volume name (operator's call).
- A card dropped on a rail collection hides until the add resolves, and fades back if it fails.

**Identify search (`feat/identify-search`, operator chose option A):** the title page's "Find on Demozoo" box searches
Demozoo and TOSEC together (`GET /api/identify/search`, `src/lib/tosec-search.ts`); game titles get a TOSEC-only box.
A TOSEC result is one release (disks grouped by the name up to the `(Disk N[ of M])` clause, `[flags]` dropped, per
year and publisher); "Use these details" PATCHes title, year and publisher -- `null` for what TOSEC does not know, so the
identity is replaced as a whole -- and is recorded as a human edit. Review (whole-branch, then the fixes re-reviewed):
fixed sub-labels such as `(Install)` splitting a release into rows, an e2e that could not see that, stale year/publisher
surviving an apply, a misleading "nothing found" for a 1-character query, a11y (live status line, per-row labels),
overlapping applies. **Accepted (Minor):** grouping by the name before the disk clause also merges differently sized
distributions of one release (e.g. a 2-disk Quarterback archive and the 4-disk original of Alien Breed II AGA) -- the
row shows the larger disk count; what is applied is identical. Add "of M" to the key if it ever matters.

### 3ar. A disk is released only when the Amiga has finished with it -- firmware 1.6.1 (2026-09-29)

**STATUS: firmware 1.6.1+g207a202 published (seq 33), installed on WifiFloppy1, BENCH-PROVEN 2026-09-29: "everything
now works for waiting until save is done, then moving to next disk" (operator, retest step 1). Eject with the Amiga
switched off went through in 1.4 s (step 4, M5: WGATE does not hold a powered-off Amiga).**

**Second finding, same evening -- restore under a running Amiga (NOT fixed yet, design owed):** after the operator
restored Locale (seq 4, 18:54: eject, restore, remount), the Amiga wrote root 880 + bitmap 881 at 18:56 (seq 5) from
its memory -- the root still listing `Copy_of_Languages` (slot 66 -> 591), so block 591 failed its checksum. The restored
disk has the same volume name and date, so AmigaDOS took it for the volume it remembered. Recovered 2026-09-29 by
restoring seq 1 again (seq 6) with the Amiga switched OFF; image verified (xdftool list, every header checksum). Proposed
fix, to bring to the operator before building: a restore gives the volume a new date in the root block, so the Amiga
treats it as a different disk (drops what it remembers; asks for the old one if it still has unsaved changes). Cost: the
restored image is no longer byte-identical to the version it came from.

**One tick is enough -- read from the ROM 2026-10-01.** `docs/kickstart3.1.rom` (the operator's A500 ROM, SHA-1
`e21545723fe8374e91342617604f1b3d703094f1`, Kickstart 3.1 40.068; ROM filesystem `fs 40.1 (15.2.93)` at ROM offset
`0x2825e`), disassembled with capstone. On a disk insertion (`$faae46`-`$faaf38`) the filesystem walks the DOS list
(DOSBase -> `dl_Root` -> `rn_Info` -> `di_DevInfo`, helper `$fab058`). For each `DLT_VOLUME` node it first compares
the node's `dl_VolumeDate` with the root block's creation date (end of block -`$1c`, i.e. offset 484) as three longs
with `cmpm.l`: days, minutes and ticks, all of which must be equal. Only then does it compare the name, case-insensitively (`$faa64a`). On a
match it reuses the node, together with its locks and buffered state. On no match it builds a new volume node. A
one-tick change to the ticks long (offset 492) is therefore a different volume to this Kickstart. The "Created" fact on the disk
page shows the day only, so a one-tick change does not show there. **Same in 3.1.4 and 3.2:** `kickstart3.1.4.rom` (SHA-1 `6355a9ed…`, `fs 46.13`, match loop at `$faa2fc`) and `kickstart3.2.rom` (SHA-1 `5b298287…`, `fs 47.4`, at `$faa1f0`) have the identical loop: a date compare of three longs with `cmpm.l`, then the name. The ROMs live in `docs/` and are gitignored (purchased, copyrighted).

**What happened (bench 3ap step 4, 18:45):** a Next-disk tap during a save on Locale (disk 5 of the Workbench 3.1 set,
RW) swapped to disk 6 after the save uploaded -- as designed -- and Locale then reported a checksum error on block 597.
Measured from the server's versions (`disk_versions` seq 0-3, images read from the blob store and compared per block):
seq 2 (36 sectors) wrote the new directory `Copy_of_Languages` (block 591) whose hash slot 72 points at 597, and wrote
track 54's sectors 594-596, 598, 599, 601, 604 -- but 597, 600, 602, 603 (also track 54) are old data in every version.
So the Amiga wrote track 54 twice: once with the file data (captured), once more with the file header, and that second
write never reached the server. Disk 6 got no writes; no write session was left open. The operator rewound Locale
(seq 4, `rewind`, 18:54), so the disk is clean again.

**Cause:** the swap hold (`up_holds`) waits only for tracks the board has already CAPTURED. AmigaDOS writes a file's
data first and its header/directory blocks a moment later from buffers it still holds; the uploader closes after 3 s of
no writes, the hold lifts, and the swap can land in that gap. It is ejecting a real floppy with the drive light on.
(Whether the header write came after the swap or was captured and dropped on the mount change -- a parked/new session's
tracks are discarded on a mount change, see 3ap -- the server cannot tell; the serial log was not running. Both are
fixed by the same rule.)

**Fix:** `src/swap_gate.[ch]` (pure, `test/test_swap_gate.c`): a disk is released (swap, Next tap, eject -- anything
`dc_held` guards) only when the Amiga is idle: motor off (the drive light; AmigaDOS switches it off after flushing),
WGATE clear, and no write activity (applied or merely attempted, the later of `g_write_last_ms`/`g_wgate_last_ms`) for
`SWAP_IDLE_MS` = 3 s. Starvation: no activity for `SWAP_FORCE_MS` = 20 s releases regardless -- a powered-off
Amiga leaves WGATE asserted forever, and a trackloader game keeps the motor on all session but never writes; a copy
that keeps writing is never forced. "Activity" is the write path AND the motor switching on
(`swap_gate_last_activity`, core0 publishes `g_motor_on_ms`): review I1 found that measured from writes alone, a save
started 20 s+ after the previous one was unprotected during its read-before-write phase. `main.c`'s `swap_holds` = `up_holds || !swap_gate_idle(...)` is now
dc_set_hold's fn and what the OLED's "Saving, then disk N" follows. The preload gate keeps plain `up_holds` (a preload
never touches the disk in use). `device_client` gained `held` (this step's poll was refused by the hold; an interrupted poll keeps the previous
value): main.c sleeps 1 s after such a poll, since `since` did not advance and the next poll is answered at once; the "hold:" log line is
now printed only when a hold begins. The panel's "Saving" query uses `swap_hold_check(up, false)`, which never logs.
Review (independent, opus): no Critical; I1 fixed as above; M2-M4 fixed. **Accepted:** WGATE is not per-drive, so a
real DF1 being written also holds the swap (fails safe); the panel says "Saving, then disk N" whenever the light is
on, even with nothing to upload (wording only); and a save that follows 20 s+ of continuous motor-on READING with no
write can still be force-released before its first write (STEP pulses would be a better activity signal than the
motor edge -- not done; revisit if the bench ever shows it).

**Bench retest (operator), after 1.6.1 installs:**
1. On a writable disk of a set, start copying a directory of several files (e.g. `copy Locale:Languages to Locale:x all`)
   and tap the Next-disk card while it runs. The OLED shows "Saving, then disk N" and the swap happens only after the
   drive light goes out and ~3 s pass.
2. Tap back to the disk; `dir` the copy and run a full read of it (e.g. `copy x to nil: all`). No checksum error. Also check the new version in the disk's History.
3. Trackloader game with the motor on constantly (Turrican): a Next tap/web mount still swaps, within ~20 s at most.
4. (Review M5) Amiga powered OFF with a disk mounted: an eject or mount from the web still happens within ~20 s. If
   it never does, WGATE is floating/chattering with the Amiga off and keeps stamping activity.

**SHIPPED 2026-10-02 (merge `0887702`, operator: "its a go on the design"):** a restore re-dates the volume, so the
"power-cycle before a restore" rule is gone. Gates: vitest 1571; full e2e 433 passed + 1 network blip
(device-image cross-tenant, "fetch failed" connecting to Neon during signUpFresh; the file passed 5/5 alone). Two
independent reviews: the first found I-1 (copied verdicts wiped by a DAT reset) and I-2 (date repeat), both fixed; the
second, a review of the fixes, found only Minors, also fixed. Still unproven on hardware: a restore while the Amiga is running, which
the ROM reading says is now safe -- worth one bench run (restore a disk the Amiga has mounted and written, remount,
wait 2 min, check the next version for a stray root/bitmap write).
- `src/lib/disk-history/volume-date.ts`: the restored image's creation date (root+484) = one tick past the latest of
  the target's, the head's and the latest earlier restore's (each restore issues a later date than the one before,
  so that one holds the highest date ever issued). The root checksum is fixed. A disk with no readable AmigaDOS root
  (NDOS, trackloaders such as Gods) is restored byte for byte; DOS\0..DOS\7 are re-dated. Verified on all 49 DOS
  disks in `adf-archive/`: xdftool opens each one, listings are identical, and exactly 2 bytes differ (ticks + checksum).
- Restoring the head, or a version the head is a re-dated copy of, is still a no-op.
- **Identity:** the copy's blob gets `derived_from_sha256` (migration **0029, applied 2026-10-01**) and the source's
  verdicts. The TOSEC and OpenRetro sweep phases match a copy by its SOURCE's hashes, so a DAT import or OpenRetro
  sync decides it the same way, and the cover, type pill, D-W-3 warning and catalog updates stay. `scanStatus` leaves
  copies out of every verdict count. e2e `tosec-scan.spec.ts` "a restored original keeps its TOSEC match…" (it fails
  if phase 2 matches on the copy's own hashes; checked by mutation).
- What changes for the user: a restored disk is no longer byte-identical to its version (different sha on
  download); the day-only "Created" fact does not change.

### 3aq. Disk sets -- 2026-09-29 (spec/plan 2026-09-28-disk-sets)

**STATUS: MERGED (`aa3520d`) and deployed; migration 0028 (`games.disk_order_source`) applied.** Subagent-driven, 10 tasks each
reviewed; final whole-branch review found no Critical; one fix wave plus two narrow follow-ups. Full e2e: every spec green
(timeouts on 2026-09-29 were a slow Neon link, ~105 ms per query; they passed on re-run and breadcrumb failed on master too).
vitest 1452.

What it is: a disk set is a title (games row) with several disks, ordered by disk_no, so Next disk and the Next-disk card
step through it. "Collections" stays the higher-level grouping; "Disk set" is on the title page.
- Upload: after a drop, un-numbered lone disks sharing a version tag (e.g. 3_1_4 / 3.1.4) or a folder are suggested as one
  set ("These N disks look like one set", name, tick, reorder, Make disk set / Not a set). Install first, then Workbench,
  then drop order. Fonts/Locale-style disks without the tag are listed unticked.
- Title page: Disk set section (2+ disks) with Add disks… (search by title, filename, TOSEC name), Reorder (drag or ▲▼),
  row ⋯ menu Move up / Move down / Move out of set; a lone disk has "Add to a disk set…"; Undo in the toast (refuses if
  things changed since; does not restore covers/Demozoo/collections of the old title).
- Protection: games.disk_order_source='human' -> TOSEC never renumbers/retitles/merges the set; an upload that would land in
  a human-arranged set goes into a separate sibling title instead; deleting a middle disk of a set closes the gap.
- Boards: moves/reorders update devices' desired/mounted game+number (guarded, never the disk id), nothing ejects.

Known behaviour (not a bug): after a reorder or add, a board's preloaded "next" and its OLED "Disk N" stay stale until its
next swap, because the poll only re-sends when desired_version moves (bumping it could strand an Amiga write). Taps are
still correct (next is computed from the new order on the server).

Deferred (triaged "can wait" by the final review): re-upload of a disk already in a set can flash an empty title for a few
DB round trips (fix: skip inserting games whose disk ids all exist), and the attempted-vs-inserted ingest cleanup race;
move-out freezes metadata ('human') and loses inline rename; move out has no undo; Demozoo/OpenRetro can still retitle a set
built without a rename.

**Follow-up merged 2026-09-29 (feat/set-dnd):** in All titles / Uncategorized, drag a title card onto another card to make or
extend a disk set (dialog: set name prefilled with the target's title, order with Swap, Add/Cancel; inside a collection
card-on-card still reorders). `POST /api/games/[id]/disks` also takes `{sourceGameIds}` (org-scoped). Rename pencil on the
Disk set header (existing title edit; marks the name human). An unchanged name no longer marks a title human-edited.
**Follow-up 5 merged 2026-09-29 (feat/set-reorder), operator bug "drag to reorder does not detect the re-ordering":**
inside a collection, a drop on a card REORDERS unless the card is armed; a card arms only after the pointer RESTS still in
its centre for 300 ms (drift > 8 px restarts the clock, so passing over a card never arms it); a drop in a gap reorders
to the nearest card; a drop in the empty cells after the last card (multi-row) appends to the end; outside the grid = no-op.
**Follow-up 4 merged 2026-09-29 (feat/set-hide, operator request):** when a card-on-card drop opens the disk-set dialog,
the dragged card is hidden (slot kept, no fly-back); after Add it stays hidden until the refresh removes it; Cancel/Escape
fades it back (SET_DROP_RETURN_MS 200). A failed Add keeps it hidden while the dialog stays open (review-caught bug, e2e
forces a 500).
**Follow-up 3 merged 2026-09-29 (feat/set-folder), REPLACES follow-up 2 (operator: "it feels odd, and it doesn't snap
to the set"):** inside a collection view, phone-folder style. Pointer in a card's CENTRE (middle 50% width x 60% height):
the card stays still, arms after 300 ms ("Add to disk set"), drop opens the set dialog; drop before it arms does nothing.
EDGES reorder; the reorder preview only appears after the pointer RESTS in an edge and is not creeping toward the centre;
once previewing, the card's whole slot means reorder until the pointer leaves it. src/lib/set-folder.ts (pure, tested).
Measured in e2e: target 0 px movement on hand-pace and 1 px/30 ms approaches, mouse and touch at 390 px.
(Superseded) **Follow-up 2 merged 2026-09-29 (feat/set-dwell):** inside a collection view, hold a dragged card over another card for
500 ms (ARM_DELAY_MS, src/lib/set-dwell.ts) -> it arms ("Add to disk set") and a drop opens the same dialog; a quick drag
still reorders. Known UX quirk to show the operator: before arming, the target slides aside (reorder preview), then snaps
back under the pointer once armed.
Known flaky/broken e2e, NOT this branch: `mobile.spec.ts` "the drop strip fits ... drags an entry onto a folder" fails on
master too (2026-09-29); several library-count tests time out under load / slow Neon and pass on re-run.

**Bench (operator):** build a set of 2+ disks (e.g. upload the AmigaOS 3.1.4 disks, accept the suggestion), mount disk 1,
Next through it with the card, and write to disk 2 (protected disk 1 -> writable disk 2: Info must not show write-protected;
the save lands as a history version on disk 2).

### 3ap. Multi-disk "Next disk", the Next-disk NFC card, and preloading -- 2026-09-28 (spec/plan 2026-09-28-multi-disk-next)

**STATUS 2026-09-28: MERGED (`92ec133`) and deployed; migration 0027 applied (guarded, before e2e); firmware
`1.6.0+g62236b4` published as seq 32 and targeted at WifiFloppy1 (was on 1.5.1, nothing mounted).** Full e2e 397/397,
vitest 1309, firmware host tests green, device build clean. Subagent-driven: 13 tasks, each reviewed; final whole-branch
review found 1 Critical + 3 Important, all fixed and re-reviewed.

What it does:
- One server rule (`src/lib/next-disk.ts`): next = the lowest disk number above the WANTED disk (desired ?? mounted),
  wrapping; duplicates resolve to the lowest id (`disks` has no timestamp); disks the board cannot hold are skipped.
- Web: "Next disk: Disk N of M" in the drive-chip menu and a "Next: disk N" button on the device card
  (`POST /api/devices/[id]/next`); a preload line: "Disk N ready (instant swap)" / "loading…" / "not preloaded yet".
- Card: a universal WFDK **v2** tag with payload `next` (no disk, no org). Tap -> `POST /api/device/tap {action:"next"}`.
  Older firmware reads v2 as BAD_DATA and ignores it. Written from the Devices page header ("Write a Next-disk card"),
  offered only for boards on 1.6.0+ (they report `preload`); the route refuses older ones with 409 firmware_too_old.
- Board: the poll carries `next: {diskId, sha256, diskNo}` (after `desired`; worst-case poll body 1384/1536). The board
  preloads it into the idle PSRAM slot without publishing, only when there are no unsent writes, no uploader work
  (parked included), no held swap and no firmware update in progress; a Next tap then publishes the slot at once if its
  sha256 matches. A tap interrupts a preload. WPROT and the mount report for a swap happen before any preload (final
  review C1). OLED: "Next: disk N of M", "Saving, then disk N" (only when the swap really waits), "Next: single disk",
  "Next: no disk". Status reports `preload`; status buffers raised to 1280/1792.

Rulings (all in the plan/spec): minimal `next` shape (budget); a changed `next` does not drop the preload record at lift
(the swap compares sha256); preload line shows "not preloaded yet" rather than a false "loading".

**Bench acceptance owed (operator):** (2026-09-28 19:49: 1.6.0 confirmed on WifiFloppy1; card tap on a two-disk title
swapped as expected at 19:22, last_tap_outcome `mounting`, preload reported `ready` -- steps 1-2 PASS. Step 5, a tap straight after a swap while preloading, PASS (operator). **Step 3 PASS 2026-09-29 18:40:** on the
Workbench 3.1 disk set, card tap disk 4 (WP) -> disk 5 Locale (RW): Info shows read/write; copying a file landed as disk 5
history seq 1 (amiga, 4 sectors). The first attempt failed only because the NFC reader's wiring had come loose
(server showed nfc_reader 'absent'); reseated -> 'present'. **Step 4 PASS 2026-09-29 18:45:** card tapped at 18:45:09 during a save to disk 5; the save landed as disk 5 history seq 2
(amiga, 36 sectors) at 18:45:23, THEN the board swapped to disk 6. All 3ap bench steps done; the feature is CLOSED.)
1. 1.6.0 installs (Amiga on and idle); the Devices page then offers "Write a Next-disk card".
2. Write a Next-disk card from the Devices page; tap it with a 2-disk title mounted -> OLED "Next: disk 2 of 2", swap in
   under ~1 s once the web shows "Disk 2 ready (instant swap)" (compare ~5 s without preload).
3. **C1 check:** protected disk 1 -> writable disk 2 via the card: the Amiga must NOT show disk 2 as write-protected
   (`Info`), and a save to disk 2 must land as a history version. Then back the other way.
4. Tap the card while a save is uploading: OLED "Saving, then disk N", the swap happens after the upload, no save lost.
5. Tap during a preload: the tap is handled at once, not after the preload.

Known, pre-existing, for a decision: any mount change (tap, web mount, and now Next) discards a PARKED uploader's
dirty tracks (`uploader.c` up_refresh). Parked = a session the server would not take; Next makes mount changes more
frequent.

### 3ao. HD disks: Amiga writes, full history, browser editing, blank HD disks -- 2026-09-27 (spec/plan 2026-09-27-hd-writes-and-editing)

**STATUS 2026-09-28: MERGED (`6c15c10`) and deployed; firmware `1.5.0+g200c493` published (registry seq 30) and on
the bench board. Bench on the A500 (Kickstart 3.1, rev A2 board):**
- **Step 1 PASSED** -- DD Workbench boots; a DD save (a file dragged to a writable DD scratch disk) was captured
  (11/11, decode 3.3 ms), uploaded, closed, and appears in the library's version.
- **Step 2 PASSED** -- HD Workbench disk set writable; Icons -> Copy of Clock: 5 HD tracks captured 22/22, decode
  5.2-6.6 ms, capture 27,248 bytes (32 KB buffer: ~5.5 KB margin), uploaded, closed; `Utilities/Copy_of_Clock`
  (+ .info) is in the library version. Heap low-water after TLS 45,056 bytes (expected ~47 K; floor 20 K).
- **Step 3 FOUND A LOST TRACK** -- Icons -> Copy of the Utilities drawer: 27 of 28 HD captures perfect, but one
  capture of track 51 decoded to nothing (`sec 0x000000/22 PART bad 42`, `ns 1640-31253`, 94,040 intervals vs ~100 k,
  decode 38.5 ms). Every good capture's minimum interval is 3,600 ns; a 1,640 ns interval is a spurious WDATA edge.
  The board rejected it (correctly), the Amiga then re-read track 51 and rewrote it without the lost blocks, so
  `Copy_of_Utilities/Clock.info` and `MultiView.info` are zero-filled in the library. Cause (probable): the rev A2
  bench board has no WDATA pull-up and the A500 has none either (real drives carry their own termination). Rev B
  has 1 kOhm on all eight host-driven lines -- see the PENDING TEST ON REV B note in the Rev B backlog entry.
  Follow-up (defence in depth): a firmware glitch filter that merges impossibly short intervals before decode.
- Steps 4 (offline), 5 (heap during a large write), 6 (restore), 7 (Format/DiskCopy) not yet run.
 Spec `docs/superpowers/specs/2026-09-27-hd-writes-and-editing-design.md`,
plan `docs/superpowers/plans/2026-09-27-hd-writes-and-editing.md` (its "Rulings" section lists every call made
while planning).

What it does:
- adffs reads an image's geometry from its length (`src/lib/adffs/geometry.ts`): DD 1,760 blocks / root 880, HD
  3,520 / root 1,760, one bitmap block on both. Every read, write, allocate and format path takes it;
  `readVolume` returns `rootBlock`, and the file browser's controls send it. `pnpm adffs:verify` cross-checks HD
  with xdftool both ways (as `.hdf`: amitools 0.4.0's ADF device is DD-only).
- History takes its sector count (1,760/3,520) and track size (5,632/11,264) from the image; the WDLD format is
  unchanged; a disk's versions are all one size (`size_mismatch`). The write route takes 11,264-byte tracks for
  an HD disk and 400s the other density's size.
- Every HD refusal is gone: the write-protect toggle, the drive chips, the file browser, file edits, volume
  rename, restore, and `readDesired` (an HD disk is sent writable when its row is). `plays_hd` and
  `hd_unsupported` stay. Blank HD disks: "Create HD ADF (FFS/OFS)" in the create menu.
- Firmware 1.5.0: capture window 800 ms and buffer 32 KB (sized for the write's lead gap, not just the track;
  the spec said 28 KB); the decoder is told the mounted disk's sector count (11/22) and counts good sectors
  numbered `nsec` or more as foreign (`WB_REJECT_DENSITY`: an HD track on a DD disk, and vice versa) -- on a DD
  disk this means a good sector numbered 11 or more now counts under `foreign` in the write log, not `bad`; a
  verified HD track goes into its `ADF_HD` slot as ADF bytes (`psram_image_store_adf`); the uploader posts those
  bytes and hashes 160 x 11,264 at close; `DC_POST_BODY_MAX` is 11,264; WPROT follows the server for HD.
- **Older boards:** a 1.4.1 board still asserts WPROT for HD itself. An HD disk set writable in the web app is
  still protected on such a board until it updates to 1.5.0. No capability flag; this note and the README are
  the documentation.
- New or changed log lines to read on the bench: `write: trk N <iv> iv <bytes> B sec 0x3fffff/22 ALL bad 0
  foreign 0 rng 0 dec <us> us` (` OVERFLOWED` appended when the capture filled its buffer; the `B` figure is the
  capture size, and `dec` is the decode's own time in microseconds -- ~6-7 ms expected for HD, during which
  core0 serves no read), `write: trk N rejected: not all 22 sectors verified` /
  `sectors numbered 11 or more: an HD track on a DD disk` (DD) / `sectors numbered 22 or more` (HD), `wprot: …
  (mounted=… server=… uploader=…)` (no `hd=` field any more), `hd: track N encoded in X us (new max)` (watch
  this while an HD close is hashing -- the hash runs alongside the next capture, so PSRAM contention could show
  up as a new max here), and `heap: free low-water N bytes`.

**Bench prep (controller):**
0. Confirm the ribbon: a continuity test from J1 pin 10 to pin 9 beeps when the ribbon is fitted reversed (3an's
   lesson -- check the ribbon before blaming firmware).
1. Deploy the web app first (merge to master ships it). 1.4.1 boards keep protecting HD, so this is safe.
2. Build 1.5.0 from the committed tree and publish it to the registry marked as a bench candidate -- OTA install
   needs a registry entry, so there is no way to get 1.5.0 onto the board without publishing it first. Install it
   on the bench board over OTA. Announce it only once bench steps 1 and 2 below pass. The registry is
   append-only and a release installs only on boards someone targets at it, so a candidate that fails the bench
   is simply left untargeted and superseded by the next version -- there is nothing to withdraw.
3. The HD Workbench test disk from 3an (`HDBench.adf`, `scripts/hd-test-disk.sh`) is in the library. Set it
   writable in the web app. Have a DD Workbench 3.1 disk, set writable, for step 1.

**Bench checklist (A500 rev 8a.1, Kickstart 3.1; each step a visible pass or fail; one physical step per turn):**
1. DD regression: the DD Workbench disk boots, and `Echo >DF0:ddcheck hi` makes a new version in the library.
2. HD save: boot the HD Workbench disk; `Echo >DF0:hello hi` and `Copy RAM:HDCheck.txt DF0:copy.txt` (copy
   HDCheck.txt to RAM: first). The log shows `sec 0x3fffff/22 ALL` per written track and no `rejected`; the new
   version appears in the history panel with `hello` and `copy.txt` added, and both can be opened in the browser.
3. Large write: `Copy` a several-hundred-KB file onto the HD disk. Every `write: trk` line says `ALL`; the
   library's newest version matches (its file opens and has the right size). Record the largest `… B` figure
   from the `write: trk` lines here (the capture size; the buffer is 32,768 -- its margin rests on an estimated
   lead gap, so this figure tells us whether the estimate held). Also watch the `hd: track N encoded in X us (new
   max)` line while this write's close is hashing; record it if a new max appears well above the earlier tracks'
   times (possible PSRAM contention between the hash and the next capture). Read the `short <N>` field on each
   `write: backlog` line (fw 1.5.1): it must be 0 -- this is the rev B retest of the 1,640 ns WDATA glitch below.
4. Offline: switch WiFi off, save to the HD disk, switch it back on. The version arrives.
5. Memory: record the lowest `heap: free low-water` line during steps 2-4 here. 1.4.1 was 69,632 after TLS; this
   release adds ~22 KB of static buffers (+16,384 capture, +5,632 POST buffer), so expect around 47,000 and
   require it stay at or above roughly 20,000.
6. Restore: put an older HD version back from the history panel (eject first); the Amiga sees it after the
   disk change.
7. Back-to-back track writes: on a scratch HD disk (the library's "Create HD ADF (FFS)"), set writable,
   `Format DRIVE DF0: NAME HDFmt` -- no `QUICK`, so every track is written -- or a `DiskCopy` onto it; either
   writes all 160 tracks one after the other. Every `write: trk`
   line says `ALL`; record the largest `dec … us` figure (the decode time, ~6-7 ms expected) and any `not a
   write` / `rejected` line or track missing from the sequence (a lost capture). The library's newest version is
   the formatted (or copied) disk.

### 3an. HD floppies, read-only -- 2026-09-26 (spec/plan 2026-09-26-hd-floppies-read-only)

**FIXED AND VERIFIED ON HARDWARE 2026-09-27: firmware `1.4.1+g615026d` (registry seq 29) is on the bench board and passed
the bench rerun on an A500 rev 8a.1 (Kickstart 3.1): DD Workbench boots and DF0 Info shows 880K; DD->HD swap while
running; the HD disk's 560000-byte HDCheck.txt copies exactly; `Echo >DF0:test hi` says write protected; cold power-on
with the HD disk desired boots from it. Merged to master.** (On the A500 the floppy ribbon was first fitted reversed:
every input read low with SIDE floating, the Amiga said "no disk", and a staged OTA never applied because the board read
"selected, motor on". Check the ribbon before blaming firmware; a continuity test J1 pin 10 -> pin 9 beeps when reversed.
The NFC reader has read "absent" since the move -- a loose bench lead, not firmware.) Root cause
of the dropped GP12 output enable below: **pico-sdk 2.3.0's `pio_encode_mov(pio_osr, src)` returns `mov pindirs, src`**
in a release build -- with PARAM_ASSERTIONS off the `_PIO_INVALID_*` flags are 0, so `pio_osr == pio_exec` (7), which
pio_encode_mov remaps to `pio_exec_mov` (4) `== pio_pindirs`, which it remaps again to `pio_pindirs_mov` (3). Measured on
the board: `pio_encode_mov(pio_osr, pio_null) == 0xa063`. 1.4.0's HD load was `pio_encode_mov(pio_osr, pio_isr)`, so
every HD reload turned RDY's output off (`pio_encode_mov_not` is not affected: DD's `0xa0eb` was right). The load words
now come from `drive_id_load()` (drive_id.h), built from the MOV fields: HD `0xa0e2` `mov osr, y`, DD `0xa0eb`
`mov osr, ~null`; test_drive_id_pio.c asserts the words and that their destination field is OSR, and test/run.sh fails
on any `pio_encode_mov(pio_osr` in src/. Ported from `bench/id-probe` without its diagnostics: the ID lives in Y (nothing
restarts the drive_id SM; ISR "reading as 0" on the bench was the same encoder bug -- the HD load never wrote OSR), MTR is tested with `jmp pin`, clkdiv 10 so `wait 0 gpio 2 [7]` gives MTR ~0.5 us, and **the
amiga-hddlw PAL's phase: a motor-on select resets the answer and the FIRST motor-off select after it carries bit 31**
(the host model test_drive_id.c now says so; 1.4.0's "the reset select carries no bit" was wrong). The level is put on
RDY once per motor-on select; bus_out_set also execs `set pins, 1` on an assert while the machine waits at
`on_selected_wait`. drive_id is 15 instructions on pio0 (29 of 32). Bench results of the DIAGNOSTIC build
bench/id-probe `7565cea` (Kickstart 3.1), which differs from 1.4.1: drive_id on **pio2**, plus a main-loop `set pindirs`
re-assert and a Y reseed on every HD mount. 1.4.1 runs drive_id on pio0 without either, so these results are the
design's, not the release's:

| Check | Result |
|---|---|
| DD disk boots, DF0 Info shows 880K | pass |
| HD disk boots | pass |
| A 560,000-byte file copies exactly from the HD disk | pass |
| Saving to the HD disk | "write protected" (pass) |
| DD <-> HD swaps while running | pass |
| Cold power-on with the HD disk in boots | pass |

**BENCH 2026-09-27: STEP 1 FAILED; HD DOES NOT WORK YET; THE BOARD RUNS `1.4.0+g864f871` = master built with
`-DWF_DRIVE_ID=OFF` (published seq 24): DD/HFE/NFC as 1.3.1, `plays_hd=false` so the server refuses HD. Verified: Workbench
3.1 DD boots on it.** What the bench established (diagnostic builds on branch `bench/id-probe`, worktree
`.claude/worktrees/id-probe`, published as seq 12-23 "BENCH DIAGNOSTIC ONLY" -- never target a real board at them):
1. `1.4.0+g40c8614` (the merged design): DD disk -> black screen, DF0 never read (step 1 failed, so 1.4.0-with-ID
   was not published). A variant whose DD answer never asserts RDY boots DD and DF0 Info shows 880K.
2. **The ID never reached the wire.** A probe (pio2 state machine + chained DMA, `WF_ID_PROBE`) logs, per SEL0 select,
   MTR, our RDY level, drive_id's PC and pio0's output enable for GP12. Findings, in order:
   - The PIO program's logic is right on hardware: motor-off selects take the ID path (PC past `out pins, 1`).
   - DD answers (`mov osr, ~null`) put `1` on RDY on polling selects -- the pad, funcsel (PIO0) and pindir are fine then.
   - Keeping the HD word in ISR failed (SM_RESTART clears ISR; datasheet RP2350 CTRL.SM_RESTART). Moved to Y.
     (Corrected 2026-09-27: nothing restarts the drive_id SM; this too was the `mov pindirs` encoder bug -- see FIXED.)
   - **Decisive: pio0's output enable for GP12 (DBG_PADOE bit 12) goes to 0 at the Amiga's first motor-on select
     after a disk is mounted, and stays off during every later ID read** (`!` in the probe log), so RDY floats low
     (pad pull-down) whatever the program writes. A main-loop `set pindirs, 1` re-assert (~2 ms later) is too late
     for a microsecond ID read and gave a black screen. Nothing in src/ writes pindirs at runtime and no pio0
     program has a pindir/side-set-pindir write (side-set touches GP11 only, datasheet 11.5.6); ROOT CAUSE NOT FOUND.
3. Also learned: the amiga-hddlw PAL (github.com/schlae/amiga-hddlw, pal/amiga-hddlw.pld) is ground truth for a real
   drive: a motor-ON select resets the ID; RDY is asserted on the FIRST motor-off select (DD: every motor-off select;
   HD: asserted/released alternately, starting asserted) -- i.e. the reset select carries bit 31, asserted = 1.
   1.4.0's "reset select carries no bit" was wrong. The spike's A/B results predate the probe and are unreliable.
4. drive_id sampling MTR 53 ns after SEL0 falls is marginal; clkdiv 10 (~0.5 us) worked (PC shows the ID path).
5. OTA works with no one at the board, but a staged update applies only when idle: nothing mounted, motor off --
   **with the Amiga OFF the lines float low and read as "selected, motor on", so the update waits until the Amiga is on.**
   BOOTSEL by hand was unreliable (four failed attempts; the board is also powered from the floppy connector).
Next: find what clears pio0's GP12 pindir (candidates: an SM on pio0 other than drive_id -- try moving drive_id to its
own PIO block, e.g. pio2 without the probe, or move flux_in/flux_out off pio0 and see if the drop stops); then re-test
with the PAL phase. Web side of HD is live and harmless (HD mounts refused while `plays_hd` is false).

**STATUS 2026-09-27 05:55: MERGED to master (`fc23a26`) and deployed; migration 0026 applied; firmware
`1.4.0+g40c8614` INSTALLED ON THE BENCH BOARD BY USB (trial confirmed) but NOT PUBLISHED to the registry --
bench prep 3 says publish only after checklist step 1 (DD boots and DF0 reads as DD). Bench checklist below owed.**
Overnight, with the Amiga OFF (board-side only): the DB shows `firmware_version 1.4.0+g40c8614, plays_hd true`;
boot logs `drive-id: answering DD 0xffffffff`; heap low-water 139,264 bytes before WiFi, 69,632 after TLS came up.
Mounting the HD bench disk fetched and verified 1,802,256 bytes in 2.7 s, logged `drive-id: now answering HD
0xaaaaaaaa`, served track 0 at 202,688 bits, first encode 5,969 us (cold). Remounting Workbench 3.1 DD logged
`now answering DD 0xffffffff` and 101,344-bit tracks. The HD bench disk is in the library as
"HD Bench (Workbench 3.1 on HD)" (disk `d8f054fd-fcee-590d-a4b7-2efd22d7c3a5`, built by `scripts/hd-test-disk.sh`
from the library's Workbench 3.1; HDCheck.txt sha256 21ea2d28...1183). The board is left with Workbench 3.1 DD
mounted, ready for step 1. Firmware CI was red since the NFC merge (gcc -Wformat-truncation at
device_client.c:691); fixed in `864f871`, green again. Parked for later: the live PIO golden check skips in CI
(host tests run before the build); a rolled-back board re-installed by USB with HD desired can block the HD
digest until reboot; HANDOFF step numbers here differ from spec §7's (a cold-boot step was inserted).
RP2350 datasheet (RP-008373-DS-2, §11.5, read 2026-09-27) on the drive-ID responder's exec'd `set x`: an instruction
written to SMx_INSTR runs instead of the one that would have been fetched and the PC does not advance, so a
`set x` landing on a stalled `wait` runs once and the wait resumes -- safe. `set` never stalls, which satisfies
"instructions written to INSTR must not stall". Undocumented: an exec landing inside the `[7]` delay after a
satisfied `wait` (whether the delay pauses or is cut short); worst case MTR is sampled a few cycles early, and
RDY-level changes during motor-off ID selects are near-impossible. Accepted. Spec `docs/superpowers/specs/2026-09-26-hd-floppies-read-only-design.md`,
plan `docs/superpowers/plans/2026-09-26-hd-floppies-read-only.md`.

What it does:
- An ADF of exactly 1,802,240 bytes is HD (`adfDensity`, `src/lib/disk-format.ts`, the only place that knows).
  It is tagged HD on the game page, the library table and the upload list. It cannot be made writable, and
  the file browser says "HD disks can't be browsed in the browser yet". Every write route refuses it
  (`hd_read_only`).
- The server mounts HD only on a board that reports `playsHd` (column `devices.plays_hd`, migration 0026,
  applied as guarded SQL). Anywhere else it answers 409 `hd_unsupported`, "Update the drive's firmware to
  play HD disks". An NFC tap on such a board answers `too_long`: old firmware knows no other refusal word.
- The board gets HD as **WFAD** (16-byte header + the ADF). PSRAM slots are tagged `ADF_HD`, and
  `track_cache_get` encodes each track on read (`adf_mfm.c`) in core0's service loop -- thread mode, not an
  interrupt; the old track keeps streaming. SRAM track buffers grew to 25,344 bytes (~33 KB more).
- The drive-ID responder (`floppy.pio` drive_id on pio0, 30/32 instruction slots) answers HD `0xAAAAAAAA`
  while an HD disk is mounted and DD `0xFFFFFFFF` otherwise. **The reset select carries no bit** (the
  spike's off-by-one fix); the host model `test_drive_id.c` is the reference. `WF_DRIVE_ID=OFF` removes
  it and the `playsHd` claim.
- WPROT is asserted for HD whatever the server sends; a captured write to HD is discarded
  (`WB_REJECT_READ_ONLY`) and never uploaded.
- New log lines to read on the bench: `drive-id: answering DD …` at boot, `drive-id: now answering HD …`
  on an HD mount, `hd: track N encoded in X us (new max)`, `heap: free low-water N bytes`, and `wprot: …
  hd=read-only`.

**Bench prep (controller):**
1. Build 1.4.0 from a clean tree (`pnpm firmware:build`) and install it on the bench board over USB
   (BOOTSEL + `picotool load -p 0 -x wifi-floppy/firmware/build/wifi_floppy.uf2`) -- NOT through the web
   app's Update flow, because 1.4.0 is not published yet.
2. Confirm the boot log's `pio claims:` line shows pio0 with three state machines claimed (flux_out,
   flux_in, drive_id).
3. Run bench checklist step 1 below (DD boots and DF0 reads as DD) and the DD regression steps (2-5). Only
   once those pass, publish 1.4.0 to the release registry (`pnpm firmware:publish --notes "HD disks,
   read-only"`) and update the board from the web app as usual. **If step 1 fails, 1.4.0 is not published**
   (or is withdrawn from the registry if it was already published) -- a phase or polarity bug in the
   drive-ID responder must never reach a board over the air.
4. `scripts/hd-test-disk.sh <a Workbench 3.1 DD ADF> <a scratch dir>` makes `HDBench.adf` and prints
   `HDCheck.txt`'s sha-256. Upload `HDBench.adf` to the library.
5. Also look for real HD disks already in the library: `select d.id, g.title from disks d join games g on
   g.id = d.game_id where d.image_format = 'adf' and d.size_bytes = 1802240;`. Try one not built here.

**Bench checklist (each step is a visible pass or fail; one physical step per turn):**
1. On the 1.4.0 (`WF_DRIVE_ID=ON`) build, a DD Workbench 3.1 disk boots AND DF0 is recognised as a DD
   drive -- e.g. the Workbench DF0 icon's Info shows an 880K disk and no read errors. Reason this is its
   own step, not folded into step 2: the spike's evidence cannot tell a phase error from a polarity error
   apart. HD passes under both hypotheses, but DD reads `0xFFFFFFFF` only under the phase one -- under the
   polarity one it reads `0x80000000`, which Kickstart would treat as invalid, a black screen like the
   spike's first HD attempt. This step is the one that distinguishes them.
2. A DD game loads (regression).
3. Turrican (HFE) boots (regression).
4. DF1 with the real drive works (regression: drive_id looks at SEL0 only).
5. An NFC tap mounts a DD disk (regression).
6. **Warm path:** with the Amiga already on and a DD disk running, mount the HD Workbench disk from the
   web app and reset with Ctrl-Amiga-Amiga. It boots. The log shows `drive-id: now answering HD
   0xaaaaaaaa`.
7. **Cold power-on with the HD disk already desired:** power OFF both the Amiga and the board, power both
   ON, and record whether the HD disk boots with no reset. Why this is its own step: at power-on the
   drive-ID responder answers DD (no disk has been fetched yet), and the HD disk is published only seconds
   later, after WiFi, TLS and a 1.8 MB fetch complete -- a cold HD boot depends on Kickstart re-reading the
   ID on disk insertion, which is the same unknown as the swap step (step 10) and is not guaranteed by
   anything proven so far. If it does not boot cleanly, the §5.4 fallback (reset once the disk is in) applies
   to every cold boot with HD desired, and that must be recorded here, not assumed from the warm-path pass.
8. Its Workbench window shows ~1.7 MB capacity. `Copy HDBench:HDCheck.txt RAM:` completes with no error,
   `List RAM:HDCheck.txt` shows 560000 bytes, and `Type RAM:HDCheck.txt` ends "HDCHECK line 20000 of 20000".
   Record how long the `Copy` takes, alongside step 11's largest `hd: track N encoded in X us (new max)`
   value -- together they tell an encode stall apart from a stale-stream retry.
9. Saving anything to the HD disk gives "Disk is write protected". The log shows `wprot: ASSERTED … hd=read-only`
   and no `write: trk` log line at all -- WPROT means the Amiga refuses before WGATE, so nothing is ever
   captured to upload.
10. Swap DD -> HD and HD -> DD while the Amiga runs; record whether each needs a reset (Ctrl-Amiga-Amiga).
    If one does, the follow-up (not built) is the web-app note "reset the Amiga after switching between
    DD and HD" when a disk of the other density is mounted (spec §5.4).
11. Read the lowest `heap: free low-water` line and the largest `hd: … encoded in` line; record both here
    (also referenced by step 8 above).

### 3am. NFC tap-to-mount -- 2026-09-26 (spec/plan 2026-09-25-nfc-tap-to-mount)

**Built and shipped, not yet bench-accepted.** Spec `docs/superpowers/specs/2026-09-25-nfc-tap-to-mount-design.md`
(incl. the poll-interrupt/nfcAck amendment and the 21-char OLED amendment), plan
`docs/superpowers/plans/2026-09-25-nfc-tap-to-mount.md`. 12 tasks, subagent-driven, each reviewed; the
whole-branch review found an Important no task review could see (below); two fix passes.

**How it works.** The tag (MIFARE Classic 1K, sector 1, blocks 4-6, factory key A) holds `WFDK` v1 + the 36-char
`disks.id` + CRC-16 -- the disk id, not the sha, because the sha moves on every Amiga save. The reader is a
step-wise state machine on core0 in the display pump's slot (<= 4 register ops/pass; 1 op/pass while mounted on a
no-panel 100 kHz bus), handing events to core1 through seqlock mailboxes (WRITE_DONE has its own box, and its
report is retried 2 s doubling to 60 s until the server hears it). A tap POSTs `/api/device/tap`; a pending tap
INTERRUPTS the 25 s held poll (transport `interrupted` hook, `TRANSPORT_INTERRUPTED` -200) at the cost of a fresh
TLS handshake. Writing: `pnpm nfc:write` sets a write request on the device row; the poll carries it on the
board's `nfcAck` cursor; the board writes the next tag that ARRIVES (a tag already lying there is not written),
reads all 48 bytes back and POSTs `/api/device/tap-write`. The org always comes from the device token.

**The whole-branch review's catch:** a board on pre-1.3.0 firmware sends no `nfcAck`; treated as 0 it would have
made every poll return at once, forever, for any row that ever had a write request -- a tight loop per board.
Fixed: a missing `nfcAck` means the board does not speak NFC. Second fix pass: the write-report retry could run
every 50 ms while the uploader waited; it now has its own backoff.

**Rollout, 2026-09-26 02:13-02:15 CEST:** migration 0025 (nine additive `devices` columns) applied with guarded
SQL before e2e; merged `0f6fbd1`, deployed; firmware `1.3.0+g1457e53` published as seq 10 and targeted with
`requestFirmwareUpdate` directly (operator authorised the install overnight, in lieu of pressing Update with the
password). The board was on the unregistered bench build `1.2.0+g6b9db28`, which `refuseTarget` treats as the
recovery path. queued -> staged (waited for idle) -> applying -> trial proven -> bought -> "update to
1.3.0+g1457e53 confirmed (sequence 10)"; the DB shows `nfc_reader = present`; the blue fob lying on the reader read
as "Tag: not a disk tag" (correct -- it is blank); boot no longer pauses. `pnpm nfc:write` checked live up to its
pre-arming exit only.

**Gates:** vitest 1164; build clean; firmware host 3148/0; full e2e 367 passed + 2 latency failures, both test
fragility, fixed (`286ecce`: the burst test seeds `last_tap_at`; time-machine:198 gets its sibling's 120 s budget)
and those two specs re-run green.

**Bench acceptance still owed (operator present, one turn per physical step):**
1. `pnpm nfc:write "<a disk>"`, then tap the blue fob -> "written to tag 24:19:b6:01, read back OK".
2. Tap it -> the disk mounts. Tap again -> no-op ("Tag: already in drive").
3. Write the white card with another disk, tap it -> swap.
4. A blank tag -> "Tag: not a disk tag".
5. Pull the reader's SDA lead -> the drive carries on, status goes `absent`; reseat -> `present`. Watch TRACK-MISS.
6. Tap during an Amiga disk read -> 0 TRACK-MISS.
7. Write, then tap a different tag at once -> the write result still reaches the CLI.
8. Unverified on hardware: the soft reset before the vendor init (the prototype had none).

**Bench results 2026-09-26 (morning):**
- **Write proven:** `pnpm nfc:write` Turrican II disk 1 → blue fob `24 19 B6 01`, "read back OK", result recorded.
- **Tap-to-mount proven:** tap → server "mounting" → fetch 1.8 MB in 3.2 s (615 KB/s) → MOUNT; about 5.5 s end to end
  (≈1.1 s TLS handshake after the poll interrupt, 0.25 s tap, 3.2 s fetch). A second tap → "Tag: already in drive".
- **A defect the bench found, fixed in 1.3.1 (`1a65cc6`, seq 11):** a fob lying UNTOUCHED on the reader was re-detected
  as a new arrival three times in ~4.5 min, once receiving a write it was never presented for. Cause: detection dropouts
  longer than the 1 s debounce. 1.3.1 requires 3 s of absence, never writes a tag that was held when the write was armed,
  treats the reader chip's return like a sighting (review found a chip outage bypassed the guard), and logs every dropout
  (`nfc: held tag … unseen N ms`). First measured dropout on 1.3.1: 817 ms, correctly absorbed.
- Still owed from the list above: blank tag, pull-SDA, tap during an Amiga disk read (TRACK-MISS), write-then-other-tag.
- **1.3.1 was installed via `requestFirmwareUpdate` directly (operator-authorised)**; it queued until the disk was ejected.

**Fob button (web writing), merged `b6c4e7c`:** `/api/nfc/write` (POST arm, GET status, DELETE withdraw; session
auth, org-scoped, foreign ≡ unknown) over the same store functions as `pnpm nfc:write`; `src/components/nfc/fob-button.tsx`
on library cards (grid view) and game-page disk rows, rendered only when a board reports `nfc_reader = present`. A stale
POST withdraws only its own seq; unmount/pagehide withdraw; touch holds in card dialogs no longer start a dnd-kit drag
(fixed for the delete dialog and card controls too). Full e2e 378/378. Deferred minors: after a long bfcache stay the
deadline branch can overwrite "cancelled when you left" with "Timed out"; if a poll hangs in the last seconds the
wording can say "no tag was written" when it is unknown.

**Known and deferred (reviewed, none blocking):** nfcAck ahead of the server after a DB restore misses requests
until a reboot; a tag pulled during AUTH reads "locked"; a write NAK reads "moved" (should be "locked"); a
bad-id arm replaces a pending good one; 7-byte UIDs are shown as 4 bytes; test gaps (chip loss while writing, the
fake's ErrorReg is always 0). The e2e suite shares the live DB: never run two e2e runs at once (§ "Two sessions
running e2e").

### 3al. HFE v1 disks — upload, play, extract as ADF (2026-09-24)

**STATUS: merged and deployed 2026-09-24 (`e8126e8`); bench-proven 2026-09-25 (see 3al-a).**
The status text that follows is as written before the merge. Spec `docs/superpowers/specs/2026-09-24-hfe-disks-design.md`, plan
`docs/superpowers/plans/2026-09-24-hfe-disks.md`. Migration 0023 (three additive columns on
`disks`) is **already applied to production**. It was applied as a guarded `ADD COLUMN IF NOT
EXISTS`; this database has no `__drizzle_migrations` table, so nothing records it.

What it does:
- `.hfe` uploads are accepted by the dropzone and the CLI, and the original bytes are stored
  (never converted).
- The board is sent WFMF built from the HFE on every fetch: `hfeToWfmf`, per-track bit counts,
  and a `content-length` computed from the body.
- HFE disks are read-only on every path: edit, rename, restore, write-back, and write-protect
  off.
- The game page shows an HFE tag, the weak-bit notice and "Read-only (HFE)". It offers
  **Extract as ADF** when every AmigaDOS sector decodes, and otherwise says why not.
- Extract creates a new ordinary ADF disk in the same game.

Things a successor needs:
- **The column is `disks.image_format`, not `kind`.** `game-kind.ts` already uses "kind" for
  Game/Demo on the same pages.
- **HFE v3 files keep `formatrevision` 0 (measured).** Only the `HXCHFEV3` signature tells v3
  apart from v1.
- **What Greaseweazle writes (measured):** encoding 0xFF, 253 kbit/s, 12,668-byte sides. A PC
  720 KB image is 250 kbit/s with 12,500-byte sides.
- **Fixtures are made by Greaseweazle from synthetic ADFs** (`pnpm hfe:fixtures`), gzipped and
  reproducible, never from a real disk.
- **Amiga-ness is decided by content:** track 0 must decode AmigaDOS sectors 0 and 1.
- **The sector decoder scans bit by bit** and handles a sync word split across the index. A
  test was added for this after mutation testing showed the plan's own tests missed it.
- **Upload limits:** `MAX_DISK_BYTES` is now **2.25 MiB** for every file, because an HFE with
  82–84 cylinders or long tracks exceeds 2 MiB. At most **50 HFE files go in one `/complete`
  call** (`MAX_HFE_PER_BATCH`, and `splitBatches` in both clients).
- **Rulings made during the work** (reversible):
  - The HFE tag is on the disk rows, not the library grid.
  - The file browser redirects an HFE disk to its game page.
  - Clients validate HFE in the browser, and the server validates again on every
    registration, including dedupe hits.
- **Deferred minors, in the SDD ledger:**
  - Re-extracting after the extracted ADF was edited is a silent no-op that returns 200.
  - The not-extractable reason is only in a tooltip, which touch devices can't show.
  - Refused HFE bytes stay in storage with no database row.
  - HFE disks count as unidentified in TOSEC coverage.
- **BENCH ACCEPTANCE IS STILL OWED** (spec §7), for when the board is available:
  1. A clean AmigaDOS HFE boots.
  2. A long-track protected title loads.
  3. A weak-bit title fails the way the notice says.
  4. Extract, then mount the ADF; it behaves the same.

  No HFE has ever been played on real hardware.

#### 3al-a. Long-track HFEs: 14 KB tracks, and each board says what it holds (2026-09-24)

`Turrican_ECS.hfe` (the operator's) was refused at upload. Cylinders 9–78 use Turrican's
own track format: no 0x4489 sync, 13,500 bytes a side (108,000 cells), and **every byte is
data** (the non-filler span is 13,277–13,500). Trimming can't work. Cylinders 0–8 are
AmigaDOS.

The fix (operator approved "its good, proceed"):
- **Firmware:** `TRACK_MAX_BYTES` 13312 → **14336**.
  - PSRAM: 2×160×14,336 + the 2 MiB update stage = 6.68 MB of 8 MB.
  - SRAM: +17 KB, because track_cache holds several track-sized buffers.
  - Every status report now carries `"trackMaxBytes":14336`.
- **Server:**
  - `devices.track_max_bytes` stores the board's report.
  - `disks.max_track_bits` stores each HFE's longest served track, recorded at ingest.
  - `setDesired` refuses, inside its UPDATE, a disk longer than the board holds. The
    answer is `409 track_too_long`, with a sentence the mount toast shows.
  - A board that never reported the field counts as legacy (13,312).
  - Upload cap is **2.5 MiB**.
  - Migration 0024 is applied to production.
- **The reset rule:** a status report that names a firmware version but has no
  `trackMaxBytes` resets the column to null (legacy). Such a report comes from a board that
  rolled back to an older build.
- **ACCEPTED GAP:** if a board already HOLDS or WANTS a long-track disk when it rolls back,
  the desired disk stays set. The old loader refuses tracks over 13,312 (`image_loader.c`),
  so nothing is corrupted, but the Devices card shows the disk as pending with no reason.
  Fix only if it ever happens: clear the desired disk when the reset lowers the limit below
  its `max_track_bits`.
- **SHIPPED 2026-09-25 00:25 CEST.** Merged as `cca8299` after full e2e 349/349; deployed.
  Firmware `1.2.0+ge8ac726` (commit e8ac726 bumped the semver; the build dir had a stale cached
  `FIRMWARE_SEMVER=1.0.0`, cleared with `cmake -U`) was published as sequence 9. The operator pressed
  Update. Measured from the row: queued 00:23:36, applying 00:24:31 (disk ejected first), trial
  heartbeat 00:24:52 with `track_max_bytes=14336`, confirmed 00:25:10. Before the update, the
  1.1.4 board had `track_max_bytes` null after the deploy (legacy path confirmed).
  **BENCH-PROVEN 2026-09-25 morning:** the operator uploaded Turrican_ECS.hfe, mounted it and booted it
  on the Amiga: "it works perfectly". The DB agrees: mounted disk image_format=hfe,
  max_track_bits=108000, board 1.2.0 with track_max_bytes=14336, no last_error. The 216 ms
  revolution (108,000 cells at 2 us) is accepted by a real Amiga. The rest of spec §7's HFE bench items
  are still to run.
  **Observed, not investigated (operator's call, 2026-09-25):** booting AmigaTestKit.hfe right after
  Turrican once hung at cylinder 17 (OLED) and needed a second Amiga power cycle. The board is on USB-C,
  so an Amiga power cycle never resets it. Hypothesis (unproven): the Amiga was booting Turrican,
  which was still mounted while the new image downloaded; the swap (published only once the image is
  complete) landed mid-boot, and Turrican's trackloader (cyl 9+) then read AmigaTestKit's tracks. The
  operator declined to act unless reboots can be detected with certainty. The board has no RESET
  wire; only the bus pattern (select idle, re-home to TRK0, read cyl 0) is visible, and a trackloader
  can mimic it. A certain signal needs the Amiga's reset wired to a spare pin on a future board rev.
  **Extract round trip PASSED on the board, 2026-09-25.** AmigaTestKit.hfe (made by `gw convert` from
  adf-archive/AmigaTestKit.adf) was uploaded and booted as an HFE. Extract as ADF then produced sha
  4111eb94..., byte-identical to the original and to the local prediction. TOSEC independently
  matched it as "Amiga Test Kit v1.4 (2019-06-03)(Keirf)" and moved the HFE and the ADF into that
  game. The extracted ADF (disk d65dbe62) was mounted with the Amiga off, then booted to the Test Kit
  diagnostics. Spec §7 HFE bench status: clean HFE boots ✓, long-track HFE boots ✓ (Turrican),
  extract then mount the ADF ✓, weak-bit title ✗ (still owed; the operator needs a weak-bit HFE).
- **(Proven 2026-09-25, above.) Was unproven until the bench:** a 108,000-cell track plays as a 216 ms revolution at the
  fixed 2 µs cell, and INDEX follows the DMA wrap. A Gotek plays this HFE the same way, but
  only booting Turrican on the board proves the loader accepts it.

### 3ak. The board updates itself — 2b

**STATUS: MERGED AND DEPLOYED 2026-09-23 (see below); feature CLOSED 2026-09-25.** The lines
that follow up to "MERGED AND DEPLOYED" describe the branch before merge.
**Gates (branch head 137a4db, 2026-09-23):** firmware host suite 2,706 checks / 0 failed; vitest
996 passed / 1 skipped; `pnpm build` clean; the firmware builds under CI's condition (SDK-fetched
picotool, `-DPICOTOOL_FORCE_FETCH_FROM_GIT=ON`); full Playwright 322/4, where all four failures were
`ENOENT scandir 'adf-archive'` because the worktree lacked the untracked `adf-archive/` folder
(`.git/info/exclude`) — with it symlinked, those two specs ran 10/10, so effectively 326/326.
**A worktree needs `adf-archive/` linked in or four device specs fail for a reason that is not code.**

**MERGED AND DEPLOYED 2026-09-23 (master b4c44f3).** CI's first run failed on Linux gcc
`-Wformat-truncation` (a 24-byte register-body tail that macOS clang never flags); b4c44f3 sized it
32 and CI went green.
**The server half of the final-review I2 fix is PROVEN on hardware after deploy** (operator pressed
Update to `1.1.4+gb4c44f3`, seq 8, 21:16 CEST; device row sampled every second):
queued 21:16:36 -> applying 21:16:53 -> **21:17:16 `firmware_version=1.1.4+gb4c44f3`, desired still
set, `state=applying`** (the trial's heartbeat; before I2 this completed) -> 21:17:31 completed
(desired and state null) only after the confirmed boot.

Increment 2b. Spec: `docs/superpowers/specs/2026-09-22-firmware-update-device-design.md`
(read its new §9 addendum first — the bench moved the design past D8's text). Plan:
`docs/superpowers/plans/2026-09-22-firmware-update-device.md`, 12 tasks. Ledger (every ruling
and bench measurement, in order): `.superpowers/sdd/2026-09-22-firmware-update-device/progress.md`.
Commits `ecbe76f..71424e7` (`git log --oneline ecbe76f..HEAD`).

**What shipped**

- **A/B partitions + try-before-you-buy via the RP2350 boot ROM** (`partitions.json`: A at
  32K+4MB, B at the next 4MB). No bootloader of our own — the ROM already does slot choice,
  trial boot and revert.
- **Prove, THEN proven-reboot, THEN early-buy** (`fw_rom.c`, replaces spec D8's in-place buy —
  see THE FINDING below). The trial proves itself with a heartbeat naming its own version,
  writes a "proven" mark (magic + hash of `WF_FIRMWARE_VERSION`) to watchdog `scratch[0..1]`,
  and requests a `FLASH_UPDATE` reboot into its OWN slot. The next boot, single-core, before
  core1 launches and before PSRAM is touched, `fw_rom_boot_init` sees trial + matching mark,
  clears it, and calls `rom_explicit_buy` directly. Post-buy bookkeeping (`installed_sequence`,
  clearing `pending`) is the existing `fw_boot_reconcile` CONFIRMED_LATE path on core1.
- **Signed manifest, not just a hash** (`fw_verify.c`, vendored Monocypher 4.0.2
  `crypto_eddsa_check`): `webadf-fw-v1\n<version>\n<sequence>\n<sha256 hex>\n<sizeBytes>`,
  ed25519 against the compiled-in public key, keyId checked. `signature_format=2` rows only
  are offered to a board with `updateProtocol` ≥ 1.
- **Anti-rollback record**: a 4 KB firmware-state sector at 16 MB − 12 KB holds
  `installed_sequence` + `pending`; refuses any signed `sequence` ≤ installed.
- **PSRAM staging**: the release streams into PSRAM over the existing TLS client, hashing as
  it goes; nothing touches flash until SHA-256 and signature both pass.
- **Header-last slot writer** (`fw_apply.c`): writes the other slot with the first sector
  (IMAGE_DEF) LAST, reads the whole slot back through the no-translate window and compares
  SHA-256, then writes `pending`, then `rom_reboot` — a power cut before the header lands
  leaves the old slot as the only bootable one (bench item 8 below).
- **Idle gate** (D6): flashing starts only with no disk mounted, motor off, no write-back
  session open — same predicate as `fw_state_save`'s.
- **The instruction-cursor sync rule** (fix round 1, carried from §3aj): the first
  `instructionVersion` seen after `dc_init` with no update is a CURSOR SYNC — ack only, never
  `fwu_on_instruction` — so a boot-time REVERTED failure still reaches the server (spec D8/D9);
  a real cancel moves the cursor past the sync and still clears normally.
- **`WF_FW_DEBUG` bench build** (`cmake -DWF_FW_DEBUG=ON`): serial commands `fwdbg {json}`
  (injects a crafted offer through the SAME parse → check → fwu path a real poll takes) and
  `fwdbg-wdtest` (deliberately wedges core1 inside `flash_safe_execute` to prove the watchdog
  resets it). **Never publishable**: `firmware-manifest.ts`'s `refuseReleaseImage` byte-scans
  the built `.bin` for the literal string `fwdbg` and refuses to publish if found, on top of
  requiring `tbyb: not bought` and `hash: verified` in `picotool info` output.

**THE FINDING, load-bearing for the whole design**: the RP2350 boot ROM's `rom_explicit_buy`
**HANGS whenever PSRAM (QMI CS1) is configured, and the watchdog does NOT rescue it.** Three
separate wedges on the operator's board before this was isolated (BENCH T4.8, and two more
during the fix-round-4/5 bench isolation) — the trial image sent one heartbeat then went
silent: USB enumerated, serial dead, `picotool reset` ignored, the 8 s watchdog never fired.
Isolated with a throwaway probe against the same board+partition-table:
- no PSRAM configured → `rom_explicit_buy` returns rc=0 fine (V2H).
- PSRAM configured (`hardware_psram`, SDK runtime PSRAM init pre-main) → buy WEDGES, and an
  armed 4 s watchdog does NOT reset it (V2P).
- `PICO_RUNTIME_SKIP_INIT_PSRAM=1`, buy FIRST (PSRAM size reads 0 at that point), THEN
  `runtime_init_setup_psram()` explicitly afterward → buy rc=0, PSRAM comes up
  (size=8388608) right after, normal reboot keeps the bought slot (V2L). **Root cause
  confirmed.**

Hence the design: the firmware never calls the ROM buy with PSRAM live. `main()` calls
`fw_rom_boot_early` (the early buy) FIRST on every boot, before anything touches PSRAM, then
calls `runtime_init_setup_psram()` explicitly. The build sets
`PICO_RUNTIME_SKIP_INIT_PSRAM=1` so crt0 never brings PSRAM up on its own, and there is an
assertion that no *initialized* `__psram` data exists (only `__uninitialized_psram`), since
crt0 would otherwise copy it before PSRAM is up. Round 4's QMI M1 save/restore around the buy
and `psram_reinitialize` are gone — not needed once the buy never sees PSRAM at all.

**Other measured facts, each load-bearing somewhere in the code:**

- **`picotool load -p 0 -x <uf2>` STARTS a TBYB image; a plain `picotool reboot` after
  `load -p 0` leaves the board in BOOTSEL instead.** (BENCH T4.8.) This is why
  `scripts/firmware-install-partitioned.sh` needed fixing — see below.
- **The watchdog DOES rescue a core1 `flash_safe_execute` lockout wedge** (`fwdbg-wdtest`:
  reset ~21 s after the command, came back on the same bought image, heartbeat 3 s) **but does
  NOT rescue a hang inside the ROM buy itself** (the PSRAM finding above). The design keeps
  the buy away from PSRAM rather than relying on the watchdog to catch it.
- **The SDK's `rom_explicit_buy` already wraps itself in `flash_safe_execute`** (`bootrom.h`
  974-987). The plan's original `fw_rom_buy` wrapped it a second time → nested multicore
  lockout → deadlock. Fixed in fix round 3: call `rom_explicit_buy` DIRECTLY, never nest
  `flash_safe_execute` around it.
- **`XIP_BASE` reads outside the booted slot hard-fault** on a partitioned boot; `config_store.c`
  and `token_store.c` read through `XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE` instead (D2), shipped
  first as its own safe-on-unpartitioned-boards step (Task 1).

**Every bench acceptance item (spec §8), with evidence:**

1. **USB install** — BENCH T4.8 PASS (2026-09-23 10:08): debug build `1.0.0+g5e826aa` via
   `picotool load -p 0 -x`; trial boot → TLS up → "trial: proven — rebooting into slot 0
   (0x8000) to buy" at 16.5 s → reboot → second boot not a trial (bought), PSRAM ok: fetched
   mounted disk `3d16e0ac` into PSRAM; DB heartbeats 4-9 s, pairing intact.
2. **N → N+1 from the Devices tab** — PASS (13:13-13:14:54): `1.0.0+g2ac2617` (seq 2) →
   `1.1.0+ga2dd854` (seq 3). Update pressed with disk mounted → held in `queued`; operator
   ejected → applying → flashed slot A → reboot → trial partition 0 → proven reboot → early
   buy → "update to 1.1.0+ga2dd854 confirmed (sequence 3)" → cursor sync. **Measured
   deviation, since fixed**: the server derived completion at 13:14:54 from the TRIAL
   heartbeat, ~5 s *before* the image was actually confirmed (bought) — fixed in the final
   fix wave (I2), see below; not re-run on the bench.
3. **N+1 → N+2, the B → A direction** — PASS (13:16): `1.1.0` in slot A → `1.1.1+g9323c86`
   (seq 4) into slot B: offered → downloading → queued(staged) → applying 13:16:35 → trial
   partition 1 → proven reboot → confirmed (sequence 4) → cursor sync.
4. **A deliberately broken release that never buys** — PASS (13:33-13:38): `1.1.2+g959e9a6`
   (seq 5, throwaway branch, no heartbeat) applied into slot A → trial partition 0 → at
   287.85 s "trial: giving up (no heartbeat within 5 minutes) — rebooting to revert" → slot B
   `1.1.1` re-booted → "fw: reverted: no heartbeat within 5 minutes" → the next cursor sync did
   NOT wipe the failure. This release is deliberately superseded (`1.1.3+g71424e7`, seq 6,
   fixes it) — it exists only to prove the revert path and was never meant to be the board's
   final state.
5. **A tampered signature refused before any flash write** — PASS, item 5+6 together (13:42,
   debug build `1.1.3+g71424e7` via USB `-x`): `fwdbg`-injected a genuinely-signed seq-6 offer
   with one base64 character flipped → "signature does not verify", no download, slot
   untouched.
6. **A rollback target refused by the board even when the server is bypassed** — same run:
   `fwdbg`-injected a genuinely signed seq-3 offer (`1.1.0`, older than the installed `1.1.1`)
   → "not newer than the installed release (anti-rollback)", no download.
7. **Update requested while a disk is mounted waits, then proceeds** — covered by item 2
   above (held in `queued` until the operator ejected).
8. **A power cut during `applying`** — PASS (13:42): Update to `1.1.3` → applying at 13:42:28
   → operator pulled USB power → power-up booted the intact slot B (`1.1.1`, partition 1),
   cursor sync; DB read `1.1.1`, desired `1.1.3`, state null (the cut landed before `pending`
   was written, so the card read "update requested" — no auto-retry, by design).

**All 8 acceptance items PASS.**

**Accepted deviations and known gaps:**

- **Completion from the trial heartbeat — FIXED (final review I2), host-tested, not yet
  re-run on the bench.** Measured in item 2: the trial reported its new version before the
  buy, and the server cleared the target on it; a trial that then reverted left the card
  reading "up to date" with the failure nowhere. Now the trial's heartbeats carry
  `firmwareUpdateState: "applying"`, and `recordStatus` completes (clears desired/state/error)
  only when the reported version matches AND the state is not `applying` — still the single
  compare-and-clear UPDATE. The confirmed (bought) boot reports `null` and completes; a board
  that omits the field entirely still completes. `updateLabel` now shows `update failed —
  <reason>` even with no target left, and a trial whose heartbeat landed only past the buy
  cutoff gives up with "heartbeat came too late to confirm", not "no heartbeat".
- **`updateProtocol` reaches the server with the first status report, not at registration**
  (`dc_set_fw_report` is attached after `dc_register`) — matches the same accepted deviation
  §3aj already notes on the server side; the server accepts it on status.
- **A USB-install trial has no deadline (final review I3).** A trial with no pending update
  record (a USB install — on a new board the other slot is empty, nothing to revert to) no
  longer reboots at 5 minutes: it waits through the portal and pairing as long as they take
  and confirms on its first heartbeat. `main()` loads the update record before core1 starts
  and tells `fw_rom` (`fw_rom_set_trial_revertible`); only an OTA trial (pending record) arms
  the core0 deadline and `fw_trial_decide`'s deadline give-up. Before this, a new board's
  first install hit the deadline in the portal and landed in BOOTSEL. Host-tested; not yet
  re-run on the bench.
- **A first USB install whose core0 HANGS still ends in BOOTSEL** (the watchdog, fed only by
  core0, resets the unbought trial; A unbought, B empty, old IMAGE_DEF overwritten). **A core1
  (network-side) hang in a USB-install trial is not caught at all** — with no deadline since I3,
  the board waits until someone power-cycles it, and then lands in BOOTSEL. Recovery either way is
  the flash backup the install script takes — there is no other recovery path.
- **PSRAM-stage failure corner:** a board whose PSRAM stage check fails reports `updateProtocol 0`,
  which omits every firmware field — so a trial on such a board would let the server complete
  during the trial (the pre-I2 behaviour), and a confirmed boot that omits the state could leave a
  changed target stuck at `applying` (`update_in_flight`). Needs a PSRAM failure on the new image;
  recorded, not fixed.
- **Builds are TBYB-only now, and refuse an unpartitioned board.** On an UNPARTITIONED board
  even `picotool load -x` ends in BOOTSEL: the image starts as a trial, finds no partition to
  reboot into to confirm itself, and is never bought. The firmware does not stay on an
  unpartitioned board by design. **`pnpm firmware:install-partitioned` (partition table +
  image) is the only way on**; `load -p 0 -x` is how that script, and a bench reload of an
  already-partitioned board, start the image.
- **The ROM's own buy (flag-sector erase, then rewrite) is still a reset-sensitive window** —
  inherent to the boot ROM, not something this design can close further; covered in spirit by
  the power-cut acceptance item (8), which tests the slot write, not the buy itself.

**How to operate:**

- **One-time per board**: `pnpm firmware:install-partitioned`. **This task fixed the script**
  — see below.
- **Publish a release**: `pnpm firmware:publish` (signs the manifest, refuses TBYB/hash/debug
  violations, refuses a non-newer sequence).
- **Push an update**: Devices tab → select boards → Update → confirm with password (§3aj's
  UI). The board enforces the idle gate itself regardless of what the server thinks.
- **Bench-only debug builds**: `cmake -B build -G Ninja -DWF_FW_DEBUG=ON ...`, then
  `fwdbg {"version":"...", ...}` to inject a crafted offer, `fwdbg-wdtest` to prove the
  watchdog rescues a lockout wedge. Never build a debug image for `firmware:publish` — it
  will refuse it, but don't rely on that; it's a backstop, not the plan.

**The install script needed fixing, and this task fixed it**: `scripts/firmware-install-partitioned.sh`
ended its sequence with `picotool load -p 0 "$FW/wifi_floppy.uf2"` followed by a separate
plain `picotool reboot` — exactly the sequence BENCH T4.8 measured as landing in BOOTSEL, not
booting. It now loads with `-x` in one step (`picotool load -p 0 -x "$FW/wifi_floppy.uf2"`),
which BENCH T4.8 confirmed starts the image directly, and the trailing `picotool reboot` is
gone.

**Do not copy secrets out of a flash backup.** `scripts/firmware-install-partitioned.sh` saves
a full flash image to `~/.webadf/board-backups/` (0600, owner-only) before every install —
it contains the Wi-Fi password and device token. Location only; contents stay off the record.

### 3aj. Select boards, press Update — the server half — MERGED 2026-09-22

**STATUS: merged to `master` (`7c22892`) and live since 2026-09-22; the board half is 3ak; the
feature is CLOSED (2026-09-25).** The status text below is as written before the merge.


Increment 2a. Spec: `docs/superpowers/specs/2026-09-22-firmware-update-server-design.md`.
Plan: `docs/superpowers/plans/2026-09-22-firmware-update-server.md`. Builds directly on
§3ai, which is what makes "did the update take?" answerable at all.

**NO FIRMWARE IMPLEMENTS THIS.** Every test drives a *simulated* device — the e2e suite
holds a real bearer token via `pairDevice`, so it polls, downloads and reports like a board.
That proves the server instructs, serves, tracks and verifies correctly. It proves nothing
about a board flashing itself. **Expect this protocol to move when firmware lands**: it
happened to write-back, where HANDOFF §4g had to become the authority over the spec text.
**It has now landed — see §3ak, on its own unmerged branch — and it did move: D8's in-place
buy could not survive contact with PSRAM.**

**An update is desired state, not a job.** It rides the poll body the device already parses,
is fetched through a route mirroring `/api/device/image/[sha256]`, and is confirmed by the
heartbeat. There is no `update_jobs` table: a second state machine that must be kept
consistent with the first, for fleet-scale observability one board does not need.

**What shipped**

- **A capability gate.** `updateProtocol` in the register and status bodies. Absent means
  the board cannot be updated — which is every board today — and **no control is rendered
  for it at all**, not a disabled one. This is what let the increment ship to production
  honestly before any firmware exists.
- **Six columns on `devices`** (migration 0018, applied as the generated `ADD COLUMN`
  statements with a guard, **not** via `db:push`): `update_protocol`,
  `desired_firmware_version`, `desired_firmware_set_at`, `desired_firmware_set_by_user_id`,
  `firmware_update_state`, `firmware_update_error`.
- **`POST /api/devices/firmware-update`** — all-or-nothing across the batch, behind a
  password re-verified per request. `DELETE` cancels, with no password.
- **`GET /api/device/firmware/[version]`** — bearer-authed, 404 for anything unpublished,
  **503 rather than 404** when the row exists but the object does not, so a board retries
  instead of concluding the version is gone.
- **Multi-select in the Devices tab**, a selection bar naming the full version, and a confirm
  dialog listing every board, the release notes, the security flag, and the sentence that a
  board holding a disk will wait.

**Gates as at the end of 2026-09-22:** 978 vitest, `pnpm build` clean, 2,467 firmware host
checks (untouched), Playwright **324 passed / 2 failed** — `adf-browser.spec.ts:180` and
`disk-files-edit.spec.ts:259`, both of which **pass in isolation (14/14)**. Neither touches
firmware. Two earlier full runs on this branch failed on *different* unrelated specs that
also passed alone (`create-adf` x4, `demozoo`), and one run was 326/0, so the suite has
intermittent cross-spec interference that predates this work. **Do not treat that as
settled** — it deserves a bisect of its own, and until then a full run's result has to be
read with the isolation re-run beside it.

**THE TWO THINGS TO READ BEFORE TOUCHING THIS**

1. **How an update wakes a long-holding device (spec §4.2).** The poll returns a body only
   when `desiredVersion` moves, and a 204 carries no `update` object. **Do not bump
   `desiredVersion` to announce an update:** the device echoes it back as `mountedVersion`
   and the server reads that for an upload's `not_mounted`/`behind` verdict (§4g) — an
   unrelated feature could strand an Amiga write mid-session.

   Instead there is a SECOND counter: `firmware_instruction_version`, bumped whenever the
   desired firmware changes (set, changed **or cancelled**), against
   `firmware_instruction_ack`, which the device echoes. The hold releases while
   `version > ack`. **The poll body always carries `instructionVersion`, and carries
   `update` only when there is one** — that asymmetry is load-bearing: a cancellation
   delivers no instruction, and without a cursor to echo the board could never acknowledge
   it, so the hold would collapse into an immediate-return loop forever.

   It was first written as a level-triggered boolean (`firmwareUpdateState === null`) and
   that was wrong in a way worth remembering: it could not express a re-request while one
   was in flight, a retry of a version the board had already failed, or a cancellation an
   acknowledged board needed to hear about — which meant a board waiting for an eject would
   have flashed a release the operator had already withdrawn. Every other wake on that
   route is an edge-triggered cursor comparison; this one now matches.
2. **Completion is derived, never reported.** There is deliberately no `succeeded` state.
   `recordStatus` clears the desired firmware when the board reports running that exact
   version, as a **compare-and-clear `CASE` inside the single UPDATE** — not a SELECT, a
   decision in JS, and then a write. On the neon-http driver those are two round trips with
   no transaction available, and an operator requesting a new version inside that window
   had their request silently erased: 200 returned, success toasted, nothing pending.

   The `else` branches of that CASE carry **whatever the same report asked for**, not the
   column's old value. Written the other way, a heartbeat carrying both a version and a
   state — the normal shape, since a board sends its version every time — had its state
   overwritten, so progress never landed and the `update_in_flight` guard could never fire.

**Two test traps this increment walked into, both mine, both worth knowing**

- **A poll with no update pending HOLDS for 25 s.** Asserting "nothing was written" by
  polling times the test out instead of answering the question. Use `desiredFirmwareOf()`
  and read the row.
- **`since=1` against a device whose `desiredVersion` is 0** trips the pre-existing
  "since ahead of version" clamp, which delivers immediately by design — so a hold test
  written that way passes whether or not the rule under test is correct.

**Fixtures:** `publishTestRelease` records a `blobPath` with **no object behind it** — fine
for UI specs, useless for the download path. `publishTestReleaseWithBlob` puts real bytes
and registers them for teardown.

**WHERE IT STANDS, AND WHAT TO DO NEXT (written 2026-09-22, end of session).**

The branch is complete against its plan and has been through **two whole-branch review
rounds**. Round one found fourteen findings; round two found seven more, **two of which were
regressions round one's own fixes introduced** — so a third pass over the round-two fixes is
the next thing, before any merge. That is not pessimism: each round so far has found real
defects in the previous round's fixes, and there is no evidence yet that it has stopped.

Round two's fixes, in case a fresh session needs the shape of them: the completion `CASE`
was clobbering the state carried by the same heartbeat; a cancellation moved the cursor but
sent nothing to acknowledge, so the hold collapsed into an immediate-return loop; the lockout
counter never decayed; `content-length` came from a row rather than the bytes; the tick read
had become two queries; and the Update button could post an empty batch.

**Known and NOT fixed**, deliberately, each with a reason:
- **The e2e suite writes to the live global `firmware_releases`.** During a run its rows are
  the newest release the product compares every board against. The real fix is a separate
  database for the suite (Neon branching) and it is its own increment. It is bounded today
  because no real board reports `updateProtocol`, so `refuseTarget` refuses every one of
  them — a `channel` column was written to close this and then reverted, because any guard
  strong enough to protect a real board also blocks the simulated one that tests the feature.
- **The 50-device batch cap has no UI counterpart** — it surfaces as a generic toast.
- **The confirm dialog is a third hand-rolled modal**, missing `role="dialog"`,
  `aria-modal`, Escape-to-close and the portal that `delete-user-dialog.tsx` has.

**What increment 2b owes:** the firmware. A/B flash slots, the download, signature
verification against the compiled-in public key, anti-rollback on the `sequence` this
protocol already sends, refusing to flash while a disk is mounted (the device must enforce
this itself), and reporting the four states. Then a real board on the bench, which is the
only acceptance that counts. The per-device auto-update opt-in (**default OFF**, ruling
2026-09-13) is still not built and still not needed: every update here is a human pressing
a button.

### 3ai. The firmware version identifies a build, and the registry knows what is current — DONE 2026-09-22

Increment 1 of 2 toward the operator's request for in-app firmware updates. Spec:
`docs/superpowers/specs/2026-09-22-firmware-release-registry-design.md`. Plan:
`docs/superpowers/plans/2026-09-22-firmware-release-registry.md`.

**Why it is only half.** The operator asked for a pending-upgrade callout in Devices and a
multi-select Update button. **The board has no way to update itself** — there is no OTA path
in the firmware at all: no second flash slot, no image download, no verify-and-boot, no
rollback. `config_store.c` and `token_store.c` each write a single 4 KB sector and that is
the entire extent of flash-writing code. So this increment is the half that can be built and
verified with zero risk of bricking a board, and that makes the other half safe to build.
**There is deliberately no Update button.** A control that cannot work is worse than none.

**What shipped**

- **`FIRMWARE_VERSION` is gone.** It was a hand-set CMake cache string and had read
  `4b.0`/`4b.0-dev` through the display work, the capture work, the decoder, SEL0 gating and
  all three write-back pieces. `FIRMWARE_SEMVER` (`1.0.0`, hand-set, **not** a CACHE
  variable) plus `cmake/gen_version_header.cmake` now produce `1.0.0+g<hash>`, regenerated
  on **every build** rather than at configure time.
- **Every heartbeat carries it.** `dc_report_status` gained a `firmwareVersion` field;
  `devices.firmware_version` stops being write-once. Status body budgets moved to
  `device_client.h` and widened 512/1024 → 640/1152 (the old 512 would have overflowed at a
  maximal body, and `dc_report_status` fails **silently** on overflow — the heartbeat would
  just have stopped whenever an error string was long).
- **`firmware_releases`** (migration 0017), **global rather than org-scoped**, with a
  server-assigned monotonic `sequence`. "Is this board behind?" is a registry lookup, never
  a version comparison — a dirty bench build of `1.0.0` compares EQUAL to released `1.0.0`
  and differs only in the git suffix.
- **`pnpm firmware:keygen` / `pnpm firmware:publish`.** ed25519, private key at
  `~/.webadf/firmware-signing-key` (0600), public key committed under
  `wifi-floppy/firmware/keys/`. The key id is a **fingerprint of the key**, not a date.
- **Devices tab**: a notice band when any board is behind, and a per-card firmware line with
  five states — `unknown`, `no releases published`, `unrecognised build`, `up to date`,
  `N releases behind`. **`/admin/firmware`** lists releases read-only.

**Gates:** 956 vitest, 2,467 firmware host checks + 8 version-header checks, `pnpm build`
clean, **300/300 Playwright**.

**THE SIGNATURE IS RECORDED AND VERIFIED BY NOTHING.** No code checks it until increment 2
compiles the public key into the firmware. It is stored from the first release so increment
2 adds a check rather than re-signing a registry's worth of history. `/admin/firmware` says
`signed <keyid> (unverified)` out loud rather than implying a check with a padlock.

**What the whole-branch review caught — the fifth branch in this repo where it was the only
pass to find a Critical.** Per-task reviews passed clean; these were all composition:

- **CI was publishing mislabelled artifacts.** `.github/workflows/firmware.yml` still passed
  `-DFIRMWARE_VERSION`, which this branch deleted. **CMake answers an unused `-D` with a
  warning and exit 0**, so every CI build compiled `1.0.0+g<hash>` while the manifest — the
  thing that workflow's own header calls "THE POINT" — recorded a `git describe` string. It
  now reads the version out of the built header.
- **The dirty/identity test was repo-wide.** `git status --porcelain` and `rev-parse` ignore
  `WORKING_DIRECTORY`; they need a pathspec. So any uncommitted web-app file stamped the
  firmware `-dirty` and unpublishable, and an app-only commit produced a new firmware
  version for a byte-identical image. Both are `-- .` scoped now. **Gitignoring `.vscode/`
  had been treating one instance of an unbounded class** — `next dev` rewrites a block into
  the *tracked* AGENTS.md, which no ignore can cover.
- **`stat -f %m` is BSD-only** and CI is ubuntu. The check it guards would have failed the
  job or passed vacuously.
- **e2e seeded the GLOBAL registry at max+1**, making a fake release the newest one
  production compared every real board against **for the whole run** — including a
  `security: true` row, i.e. a fabricated security banner on the operator's real Devices
  page. The only cleanup was the *last* statement of a teardown whose catch merely warns.
  Now: swept first in its own try, again per spec file, and the insert is idempotent.
- **`+nogit` passed the "unidentifiable build" rule**, which matched only `-dirty`. It is the
  worse of the two: a dirty build at least names its base commit.
- **The blob uploaded before any rule ran**, with `allowOverwrite: false` — so a fixable
  refusal permanently wedged a version derived from the commit hash. Decide first now.
- **`--dry-run` exited before the rules**, so it could not report the refusal the real
  publish would hit; and **a typo'd `--dry-run` did a real, irreversible publish**. Both
  closed by `util.parseArgs`.
- **The signing key id came from `new Date().getFullYear()`**, computed independently at
  keygen and at publish — agreeing only within one calendar year.
- **The notice named a semver**, which two releases may share, so it could tell you that you
  were behind the version your own card said you were running.
- **The security flag read only the newest release**, going quiet for exactly the boards
  still missing a fix when an ordinary release followed a security one.
- **An empty registry called every board an unrecognised build** — the state this ships in.
  `unavailable` is now its own state.
- **`dc_register` truncated the version at 31 characters** against the new 64-character
  contract, so a long version registered short and changed on the first heartbeat.
- **Publishing never refreshed an open Devices tab**: the registry was not in the live
  fingerprint, though the plan asserted the opposite.

**Traps worth knowing**

- **`pnpm db:push` offered to TRUNCATE `disk_versions`** to add `disk_versions_disk_seq` — a
  constraint that **already exists**, on a table holding real Amiga write history. Measured:
  zero duplicate `(disk_id, seq)` pairs, constraint present. Migration 0017 was applied as
  the generated `CREATE TABLE` alone. **Read what push proposes before answering.**
- **The empty-registry case is covered in vitest, not e2e, deliberately.**
  `firmware_releases` is global and shared with real data: no spec can create an empty
  registry, and once a genuine release exists it never is one again.
- **There is no `/api/admin/firmware/releases` route.** The spec's §3.4 said POST; an admin
  route is guarded by a session cookie and there is no honest way to hand a CLI one, while
  the script already holds `DATABASE_URL` and `BLOB_READ_WRITE_TOKEN` — strictly more
  authority. It would have added a hop and an auth problem without adding a control.

**What increment 2 owes:** A/B flash slots, signed image download with the public key
compiled in, anti-rollback on `sequence`, never flashing while a disk is mounted, step-up
password auth per update, the per-device opt-in (**default OFF**, per the operator's ruling
of 2026-09-13), the prompt at pairing, and the multi-select Update button the operator
actually asked for. Read the backlog entry above — it carries the threat model.

### 3ah. The library reaches the history, and the category cards show what is in them — DONE 2026-09-21, merged and live

Three operator requests from the same morning, after piece 3 (§4l) shipped. No spec and no plan:
each is a single component plus, in one case, a query.

**The history is one click from the gallery.** A disk's version history was four steps away --
open the title, find the disk, Browse, scroll. Every **single-disk** library card now carries a
clock-and-arrow button that lands on `/disks/<id>/files#disk-history`; the panel anchors that id
and carries `scroll-mt-20` so its heading clears the header instead of tucking under it. Offered
only on single-disk titles for the reason the inline rename already gives: `diskId` is a `min()`
aggregate and "which disk's history?" has no answer on a multi-disk set. The operator confirmed
that scope ("do it for single disk titles for now").

**Remove-from-collection became a minus** in the card's footer row, immediately left of the
delete icon and sharing its subdued `--faint` resting colour, instead of a red circled X floating
over the cover art. The destructive pair still goes red on hover; the history control does not.

**All three controls are BUTTONS, including the history one that is really a navigation.** The
card is an `<a href>`, and an anchor inside an anchor is invalid HTML that browsers repair by
closing the outer one early -- which would break the card around it. The cost is no
middle-click-to-new-tab on that icon, which the operator accepted explicitly. Each control stops
its pointer events before they reach the card's link or dnd-kit's drag listeners, exactly as the
inline rename field does.

**The wordmark links to `/library`.** Every other shell had an explicit way back; the app shell
had only the nav pill, and the mark is where people click first. The admin shell's wordmark is
deliberately left alone -- it already has "Back to library".

**The category cards are square, with a mosaic of what is filed in them.** The overview (what an
empty inbox falls through to -- exactly the tidy-library state the operator was describing) now
shows each collection as a square whose face is up to four covers of its titles, name and count
over a scrim so the shape survives a long name. The cases that are not a neat four were each
decided by rendering them and looking:

- **1 cover fills the square.** One picture is a picture, not a broken grid.
- **2 or 3 tile a 2x2, and the empty cells show ONE continuous gradient** behind the whole
  mosaic rather than a gradient each. Per-cell hues beside two real covers read as noise.
- **0 is the plain gradient**, the app's own "no image" look (`Cover`), so a collection of
  unidentified titles looks intentional rather than half-loaded. **That is the common case**:
  OpenRetro recognises 6.6% of the archive (3d).

It looks THROUGH unidentified titles rather than stopping at them -- up to 12 members are
considered to find 4 covers -- because a collection whose first few happen to be unrecognised
would otherwise show an empty mosaic while the fifth has perfectly good box art.

**One ranking, not two.** `coverUrlsForGames` was extracted from `withDerived` (src/lib/queries.ts)
so the mosaic and the game cards choose a cover the same way; two rankings would tile a collection
with art its own title cards do not show. Cost: **two queries per page whatever the number of
collections**, bounded by the candidate cap, and only on the overview -- every other view renders
the game cards, which carry their own covers.

The choosing is pure, in `src/lib/collection-mosaic.ts` with its own tests, following
`collection-order.ts`'s split: rules deserve tests that do not need a database.

**Gates:** 911 unit tests, build clean, 290/290 Playwright. The two new e2e tests were each proved
non-vacuous by breaking what they cover (the history control rendered null: the card test fails on
the missing element; the mosaic query short-circuited: 3 tiles vs 0). The mosaic test also asserts
the browser decoded real pixels -- an `<img>` element is not a picture -- and measures the card
square rather than reading its class list.

**Watch this if you make the disk files page taller:** `mobile.spec.ts`'s press-and-hold drag
broke when the History panel made that page scrollable, because dnd-kit auto-scrolls near a
container edge and a scripted drag cannot chase a target that moves 174px mid-gesture (§4l). It
is the canary for that whole class of change.

### 3ag. Live device state in every open browser — DONE 2026-09-20, merged to `master`

Spec: `docs/superpowers/specs/2026-09-19-live-device-state-design.md`. Plan:
`docs/superpowers/plans/2026-09-19-live-device-state.md`. Asked for after the operator saw two
computers disagree about what was mounted until one of them was reloaded.

**What shipped.** `src/lib/live-state.ts` builds a **fingerprint** of the org's device state --
16 hex of a sha-256 over one canonical line per device -- served by `GET /api/live-state`
(session-scoped; a missing session answers 401, never a redirect, because `fetch` would follow
the redirect and hand LiveRefresh the sign-in page's HTML). `src/components/shell/live-refresh.tsx`
sits in the `(app)` layout, polls it, and calls `router.refresh()` when it changes, so every page
re-renders through its own existing server code. No page grew a second, client-side copy of the
state.

**The fingerprint covers exactly what the pages render**, which took two review rounds to get
right: desired/mounted disk ids, digests and versions, `deviceState()`, the disk's own `sha256`
and `writeProtected` (a board's write moves the disk digest before the device row follows),
`lastError`/`lastErrorAt`, the device name, `firmwareVersion`, an `online` bit, and -- for a
stale device -- the exact "last seen 5m ago" text the card draws. `lastSeenAt` itself is NOT in
it (it moves every 25 s); only what the pages derive from it, so the fingerprint changes when,
and only when, a page would look different.

**Two bugs the reviews caught, both of which would have been invisible in use:**
- The old per-page 5 s timer on `/devices` and `/games/[id]` was the only thing refreshing
  `lastError` and the header's online count. Deleting it (one mechanism, not two) would have
  left a board error sitting unseen until a manual reload; the fingerprint gained those fields
  in the same change.
- The poller used its own first fetch as the baseline, so a change landing between the server
  render and that fetch was folded into the baseline and never shown. The baseline now comes
  from the server render itself (`initial` prop), and an e2e holds the first poll response for
  3 s while making a change to prove it.

**Rate (operator, 2026-09-20):** 3 s while the tab is in use, 30 s after ten minutes without
input; any input -- including mouse movement -- or returning to the tab polls at once and
restores 3 s. A visible tab polled around the clock otherwise: ~1,200 requests an hour, each a
session lookup plus a query, keeping Neon awake for a tab nobody was looking at. The rule is the
pure `src/lib/live-poll.ts`; the e2e drives active → idle → input → fast with Playwright's fake
clock rather than waiting ten minutes.

**Known and accepted:** a game renamed while a device is pending on it is not watched (§6 of the
spec); `AbortSignal.timeout` needs Safari 15.4+ (older browsers simply never poll -- the page
still works); the layout runs one extra query per full render to compute `initial`.

**Gates:** vitest 875, build clean, full Playwright 283/283.

## Known accepted risks

- **`/api/ingest/check` is a global cross-tenant existence oracle**, and an entitlement is
  granted on digest knowledge alone (26+ blobs are already shared across orgs). That global
  check is load-bearing — it *is* the cross-tenant dedupe. Registration is invite-only
  (D13) to bound who can exploit it.
- **The device image endpoint (`GET /api/device/image/<sha256>`) is now live, and it is
  the download route the line above used to warn about re-examining.** It checks that the
  device's organization holds an entitlement for the requested sha256, which is the
  correct boundary against a compromised device — but it does not close the ingest oracle:
  a client who merely knows a published TOSEC hash can claim it, mount it to their own
  device, fetch the `WFMF`, and `decodeDisk` it straight back into a pristine ADF. **Ruled
  (operator, decided): ship it anyway.** The only thing bounding this is D13 — invite-only
  registration — and every account on this deployment is invited by the operator. The known
  fix if registration is ever opened is proof-of-possession at ingest (a random byte-range
  challenge on the already-exists path); **do not open registration without it.** Full
  reasoning in `2026-08-29-device-plane-disk-change-design.md` §6.
- Spec §5's wording was corrected: an entitlement *records a claim*, it does not *prove*
  possession.
- **CSRF on mount and eject rests entirely on Better Auth's default `SameSite=Lax` session
  cookie. There is no origin check on either route.** Lax is sufficient today: both routes
  are `POST` with a JSON body, so a cross-site form post cannot reach them and a cross-site
  `fetch` sends no cookie. What makes this worth writing down is how narrow the margin is —
  **configuring `crossSubDomainCookies`, or `sameSite: 'none'`, silently removes the only
  thing defending these two routes**, and an unasked eject is precisely what disk-change
  spec §1 rule 1 forbids. Either change means adding an explicit origin check first. Both
  `src/app/api/devices/[id]/mount/route.ts` and `.../eject/route.ts` carry this as a header
  comment so it is found by whoever touches the route rather than only by whoever reads this
  file. Plan 3b did not close it.

---

## Known firmware defects — both fixed in plan 4a

Found while building the encoder and its device-image endpoint. Both are now fixed on
`feat/device-firmware`; kept here as history since the design docs (encoder spec §7, plan
4a spec §8) refer back to them.

1. **Latent buffer overflow — FIXED.** `image_loader.c` used to accept a track payload up
   to `TRACK_SLOT_BYTES` (13,312 bytes), while `track_cache.c` copied it into an SRAM
   buffer of `TRACK_MFM_MAX` (13,000 bytes) — a 312-byte overflow for any track over
   13,000 bytes. Our tracks are 12,668 bytes, under both, so this was latent rather than
   live in production. The two constants are now one: `TRACK_MAX_BYTES` (13,312), with the
   SRAM staging buffer grown to match rather than the accepted maximum lowered.
2. **Revolution timing — still accepted, not a defect.** `BITCELL_NS` is 2,000 ns against
   a true Amiga bitcell of 1,973.6 ns, giving ~296 RPM against a nominal 300. Accepted —
   the Amiga's PLL locks to sync marks, not a stopwatch, and real drives vary by more than
   this. A one-line `clkdiv` trim in `flux_out_program_init` if plan 5 hardware bring-up
   ever says otherwise.
3. **`bit_count` overflow accepted a bogus image — FIXED.** `image_loader.c:51` used to
   compute `payload_bytes = (bits + 7) / 8` on a `uint32_t`; a `bit_count` at or above
   `0xFFFFFFF9` wrapped the addition to `payload_bytes = 0`, sailing past the
   `> TRACK_SLOT_BYTES` guard. Every track then parsed as present with a nonsense bit
   count, and `psram_image_missing_count()` returned 0 — the firmware would have presented
   a disk of empty tracks instead of refusing the image. `bits` is now bounded *before*
   the arithmetic.
   **`src/lib/adfmfm/firmware-parser.ts` no longer reproduces this** — it was updated in
   the same change as the firmware fix, since the mirror's job is to model what the device
   *actually* accepts, and the device no longer accepts this. The old instruction to never
   "fix" the mirror was correct only while the firmware itself was broken; it is inverted
   now. `readWfmf`, webadf's own reader, was already hardened against this and remains so.

---

## Known gaps in e2e test cleanup

`e2e/device-helpers.ts`'s `cleanupSeeded` (added in plan 3a Task 3b) keeps every device,
disk, game, entitlement, blob and pairing-code row this plan's specs create from
accumulating on the live database — verified by running the growth on and off and watching
the row counts. Two gaps remain, both known and accepted rather than accidental:

- **The `auth` schema's `user` and `organization` rows are not cleaned up.** Better Auth
  owns those tables, and tearing them down from an e2e helper is a larger change than this
  plan took on.
- ~~**`ingest-api`, `ingest-ui` and `library` specs still seed without cleanup.**~~ **CLOSED
  2026-09-01.** They create their rows through the REAL ingest flow, so no helper ever learned
  the ids — `cleanupSeeded` now reaches them from the other end, purging the whole catalog of
  every org `signUpFresh` made in that file. `signUpFresh` registers its own org (a plain array
  in `helpers.ts`, which must never import anything reaching `@/db` — `loadEnvLocal()` runs
  after imports are hoisted), so a spec cannot forget to opt in.

  **The safety boundary is still the email domain, and it is now enforced in SQL rather than
  assumed:** an org is purged only if it has at least one member and *every* member is
  `@example.test`, decided from `auth."member"` joined to `auth."user"` with bound parameters.
  An org id that reached the list without being a test org is skipped, not trusted.

  Blobs are reclaimed the same way `global-teardown` does it — only shas nothing anywhere still
  references, bytes removed before the row — because a blob is global and content-addressed and
  may be shared with the operator's real library.

  **Verified by running those three files with `globalTeardown` removed**, so only the per-file
  cleanup could act: 15 tests passed and `games`/`disks`/`entitlements`/`blobs` all finished at
  exactly their starting counts (6/11/11/11). The same run took `auth."user"` from 2 to 18,
  which is the gap above and is still `global-teardown`'s job.

---

## How this work has been running

Every plan since plan 1 has followed the same loop, and it is worth continuing: brainstorm to
a spec, `superpowers:writing-plans` to a task-by-task plan, then
`superpowers:subagent-driven-development` — a fresh subagent per task, a reviewer after each,
a fix round with a mutation proof, and one whole-branch review at the end.

Three things about it have earned their place:

- **Watch every test fail before making it pass.** On plan 3b this caught two tests that
  passed against a page that did not exist yet — both asserted only an absence.
- **Prove each fix with a mutation.** Break the code, watch a *named* test fail, revert. A
  fix without one is a claim.
- **Tell an implementer to stop and escalate rather than weaken a test.** It did exactly that
  once, and was right when I was wrong — see T6-5 in the 3b rulings.

Across plans 1, 2, 3a and 3b, essentially every defect found was in **plan text**, not in
implementer work on correct instructions. Several of the fix instructions were themselves
wrong and were caught by implementers who said so. Budget review time accordingly: the plan is
the risky artifact, not the code.

---

## Verification standard that has been paying off

Twelve defects were found across both plans. **All twelve were in the plan text I wrote;
none were implementer error on correct instructions.** Five were tests that passed while
testing nothing. Two were silent-fallback bugs where nothing errored and the screen looked
fine (a font rendering as Times; an API 400 rendering as success).

What reliably caught them: **breaking the code and watching the test fail to notice**,
rather than reading the test and judging it. And **verifying against the installed package**
(`node_modules`, real `.d.ts`, live probes) rather than the published docs — that changed
the design three separate times. Keep doing both.

---

## Before you touch the firmware again

The rulings taken during plan 4a — including three corrections to my own plan text on the
`Content-Length` fixtures, the pico-sdk version pin, the toolchain PATH requirement, and a
dozen deliberately deferred minor findings by file/task — are in
`docs/decisions/2026-08-30-device-firmware-rulings.md`. It also records two "green
suite/build proved nothing" incidents (Task 7's unexercised jitter, Task 9's TLS stack
that built green without linking any of its own code) worth knowing before trusting a
firmware gate at face value.
- (Task 3, at the time still open) `main.c` called `dskchg_image_inserted()`
  unconditionally while no image was ever loaded. **This was fixed within plan 4a**
  (Task 10) via `track_cache_check_swap()`; listed here only because it was flagged as a
  must-not-ship-this-way item and the record should show it was closed, not dropped.

The rulings taken on the operator's behalf while executing plan 4a — including the
pico-sdk version pin, the toolchain PATH requirement, and several corrections to the plan
text itself — are recorded in `docs/decisions/2026-08-30-device-firmware-rulings.md`,
following the same pattern as the existing rulings files below.

## Before you touch provisioning again

The rulings taken during plan 4b — all 8, plus 6 deferred minor findings by file/task and
the hardware-only list carried to plan 5 — are in
`docs/decisions/2026-08-31-device-portal-rulings.md`. **Read its "Ruling 8 and its
correction" section before touching `DC_HALTED` or the poll 404 handling in `main.c` again**:
a fix for a real, well-reasoned bug (a revoked-token board could never recover without a
reflash) shipped wider than its own justification and, for one review round, would have
erased every deployed board's token on the first infrastructure 404 rather than only on a
confirmed deleted-device response. Both the original ruling and the correction are recorded
in full, because the pattern — a sound fix landing wider than its reasoning — is worth
recognizing the next time a "this trigger is not transient" argument gets made.

---

## Reference

- **Parent spec (binding authority):** `docs/superpowers/specs/2026-08-23-webadf-design.md`
  — 17 decisions
- **Encoder spec:** `docs/superpowers/specs/2026-08-29-adfmfm-encoder-design.md` (D15)
- **Disk-change spec:** `docs/superpowers/specs/2026-08-29-device-plane-disk-change-design.md`
  (D17) — supersedes the parent spec's §7 device protocol; UI design lives in its §7
- **Plan 1 (done):** `docs/superpowers/plans/2026-08-24-webadf-foundation-library.md`
- **Plan 2 (partial — see "Where things stand"):**
  `docs/superpowers/plans/2026-08-29-webadf-device-plane.md`
- **Encoder plan (done):** `docs/superpowers/plans/2026-08-29-adfmfm-encoder.md`
- **Plan 3a — device protocol (done):**
  `docs/superpowers/plans/2026-08-29-device-protocol-disk-change.md`
- **UI spec:** `docs/superpowers/specs/2026-08-30-device-ui-design.md` — expands the
  disk-change spec's §7. **§4 was revised during implementation**; the reasoning is in it
- **Plan 3b — UI (done):**
  `docs/superpowers/plans/2026-08-30-device-ui.md`
- **Firmware protocol spec — plan 4a (done):**
  `docs/superpowers/specs/2026-08-30-device-firmware-protocol-design.md` — see its "What
  plan 4a delivered" section for the shipped/not-shipped split
- **Plan 4a — firmware protocol plane (done, merged to `master`):**
  `docs/superpowers/plans/2026-08-30-device-firmware-protocol.md`
- **Provisioning portal spec — plan 4b (done):**
  `docs/superpowers/specs/2026-08-30-device-provisioning-portal-design.md` — see its "What
  plan 4b delivered" section for the shipped/not-shipped split
- **Plan 4b — provisioning portal (done, merged to `master`):**
  `docs/superpowers/plans/2026-08-30-device-provisioning-portal.md`
- **Decision log:** `docs/decisions/` — rulings taken during implementation. The SDD ledgers
  under `.superpowers/` are **gitignored and do not survive a session**, so anything worth
  keeping was copied here: `2026-08-24-foundation-rulings.md`,
  `2026-08-29-device-plane-rulings.md`, `2026-08-30-device-ui-rulings.md`,
  `2026-08-30-device-firmware-rulings.md`, `2026-08-31-device-portal-rulings.md`
- **`adfmfm` module:** `src/lib/adfmfm/README.md`
- **Firmware contract:** `INTEGRATION.md` and `wifi-floppy/firmware/src/image_loader.c`
- **Firmware itself:** `wifi-floppy/firmware/` — see `wifi-floppy/README.md` for build
  requirements (pico-sdk ≥ 2.3.0, the official ARM GNU Toolchain) and its "Honest caveats"
  for what has and has not been verified
- **UI design:** `design/*.dc.html` artboards; canvas at
  https://claude.ai/code/artifact/fc7949f0-bdf8-4c7b-aedf-9d6712093e8b

**Commands:** `pnpm dev` · `pnpm vitest run` · `pnpm e2e` · `pnpm build` ·
`pnpm adfmfm:diff` (Greaseweazle differential gate, needs `adf-archive/` + pipx) ·
`pnpm adfmfm:fixtures` (regenerate golden fixtures) ·
`pnpm db:generate && pnpm db:migrate` (db:push removed, 3bp) · `pnpm db:dev start` · `bash scripts/e2e-local.sh` · `pnpm docker:smoke` · `bash scripts/docker-e2e.sh` (3bq) · `npx webadf push <dir>` (CLI bulk import) ·
`pnpm firmware:build` (needs pico-sdk ≥ 2.3.0 on `PICO_SDK_PATH` and the official ARM GNU
Toolchain on `PATH`, not homebrew's `arm-none-eabi-gcc`. `PORTAL_AP_PASSWORD` is **no longer
required** — it has a documented default, `wififloppy`; it is fatal only if set-but-empty) ·
`pnpm firmware:test` (plain-C host suite, clang, no SDK/toolchain/env vars needed — 2,467
checks across 13 binaries, plus 8 shell checks for the version header) ·
`pnpm firmware:keygen` (once, ever — writes `~/.webadf/firmware-signing-key` 0600 and the
public half into `wifi-floppy/firmware/keys/`; refuses to overwrite) ·
`pnpm firmware:publish [--notes "..."] [--security] [--dry-run]` (signs and records a
release; reads the version out of the built header, never an argument)

**Infrastructure:** Vercel project `webadf` · Neon Postgres (`auth` + `public` schemas) ·
Vercel Blob store `webadf-disks` (**private** access) · Vercel CLI 59.10.0
