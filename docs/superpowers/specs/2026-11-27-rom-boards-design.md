# ROM boards in webadf: a ROM: library and wifirom boards as volumes

Status: design, approved approach (brainstorm 2026-11-27). Supersedes the single-"desired ROM" model in
`wifi-rom/INTEGRATION.md` §2-§4 (that brief predates the adapter's own image store and RESTART).

## Intent

webadf gains a second kind of board: the **wifirom** board, a main board (Pico Plus 2 W) driving one ROM
adapter per Amiga ROM socket (one on a 16-bit machine, two on a 32-bit one). Each adapter keeps a *set* of ROM
images in its own flash, boots its saved default by itself (no Wi-Fi needed), and can restart a running Amiga
into any of them (link RESTART, no reset wire).

The user wants to keep their Kickstarts in webadf, manage them in one place that doesn't mix with disks, put
them on boards without disturbing a running Amiga, and switch, arrange and choose defaults from the web.

## Goals

1. **ROM:** a fourth Files device next to LIBRARY:, STASH:, NET:. Holds only ROM images, per organisation.
   Any dump dropped in is recognised, normalised to one canonical image and stored once.
2. **Each wifirom board is a Files volume** (`WIFIROM: <board name>`), listing what is on its adapter(s) in menu
   order with the default (★) and the running one marked. Copy ROM: → board adds; board → ROM: saves a ROM off a
   board; delete on the board volume removes it from the adapter.
3. **A device card for ROM boards** on Devices (layout "A" from the brainstorm, see mockup below): the board's
   list with running/★default, drag to reorder, a ⋯ menu per row, a pending-changes bar with *Save to
   adapter* / *Undo*, and *+ Add from ROM:*.
4. **Adding never disturbs the running Amiga.** When a ROM lands on the board, offer *Restart now* / *Later*.
5. **Switching does not change the default.** *Restart into it now* runs a ROM without touching ★; ★ changes
   only through *Make default* (and the Amiga's own menu, which the board reports back).
6. **The order is the Amiga's menu order** (its 1-9 keys too): one order, shown the same on the web and the Amiga.

## Guiding principle (user)

**Make it easy.** People want to add ROMs and boot them on the Amiga. Housekeeping is automatic wherever it can
be; advanced options are there for those who want to tinker, but never in the way of the simple path.

## Non-goals

- Customising ROM contents Remus-style (wifirom issue #4) and browsing a shared online ROM collection (#5).
- MapROM / fast-RAM Kickstarts (#12), the icon picker (#7/#13), "execute on hardware" (#15).
- **Restart and the ROM menu on 32-bit boards.** 32-bit boards get add, remove, order and ★ default; switching
  there is ★ + power-cycle. Restart/menu on a pair is a later step, after real 32-bit tests (A1200).
- Sharing ROMs across organisations, or any public ROM catalogue: Kickstarts are copyrighted; ROM: is per org,
  exactly as disks are (entitlements).
- Over-the-air updates of the main board's or adapters' firmware (later; the floppy's fw_* path is the model).

## Anti-goals (would make it a failure even if it works)

- A ROM change that crashes or resets a running Amiga without the user asking for a restart.
- The server "correcting" the board: a default chosen on the Amiga's own menu must stick.
- A ROM showing up on a board long after the user asked (no silent queues for offline boards).
- ROM files leaking between organisations, or mixing into disk/file views.
- A half-written image on the adapter being bootable (the adapter's store already guarantees this, issue #11).

## Constraints (from the hardware and the code as it is)

- The board talks to webadf only by long-polling (`GET /api/device/poll`, 25 s hold) and `POST
  /api/device/status`. No live channel. The main board's poll body buffer is 2 KB (`rom_client.c` BODY_MAX).
- Adapter store: images stacked in flash (no fixed slots, 256 KB / 512 KB / 1 MB), header written last, delete =
  magic cleared, no compaction yet; settings (default, role) in A/B sectors. Up to 32 entries (ROM_STORE_MAX).
- Adapter link commands today: HELLO, LIST, SELECT (= set default), ROLE, DELETE, LOG, RESTART, WRITE_*
  (`wifi-rom/firmware/adapter/src/link.c`). LIST gives per image: offset, size, crc32, Kickstart ver/rev.
- 32-bit machines: **both adapters store the whole image**; each serves its own 16 bits of every longword
  (role hi = D31-D16, lo = D15-D0, chosen in the adapter's settings and auto-repaired at power-on;
  `rom_image.c`). So both report the same crc32, and nothing is split or joined on the main board.
- Images on adapters are identified by crc32 + size only (no sha256 on the adapter).
- Image sizes: 256 KB and 512 KB (what `romslot.py`'s layout detection and the adapter serve today). 1 MB is out
  of scope (a 16-bit adapter can't serve it; no 1 MB layout detection exists yet). *(builder-check, Claude's call)*
- Blob storage, entitlements, `registerUploads` and `blob-gc-run.ts` are the patterns to reuse; GC must learn
  the new table or it will collect ROM blobs.
- Files has drivers per device (`src/lib/files/drivers.ts`), `EntryKind` per row (`src/lib/files/types.ts`).
- Client components must not import `@/db` (`client-bundle-boundary.test.ts`).

## Approaches considered

1. **A queue of jobs per board (chosen).** Each web action becomes a numbered job for that board (add, remove,
   arrange, restart, fetch back). The board picks up the next job on its poll, does it, and reports the result
   plus its fresh adapter list. The UI always shows what the adapter actually holds. Same shape as webadf's
   existing send queue (`xfer`/`xferAck`) and board requests (`req`/`reqAck`). One-off actions (restart,
   copy-back) are natural jobs; a default chosen on the Amiga simply shows up in the next report.
2. **Server keeps the wanted state; the board converges** (the floppy's "desired disk"). Clean for add/remove/
   order, but restart and copy-back are actions, not state, so a queue is needed anyway; and it fights the
   Amiga: a default chosen on the Amiga's menu would be "corrected" back. Rejected.
3. (Considered and dropped early) a live connection to the board: the firmware and server are built around
   polling; no gain for this.

The user picked 1.

## Design

### Board kind and what the board reports

- `devices.kind`: `'floppy' | 'rom'`, default `'floppy'`. Set at registration from the register body's
  `"kind":"rom"` (the main board already sends it; today's server strips it). Never changes afterwards.
- `POST /api/device/status` from a ROM board carries a `rom` object (validated with `.catch(undefined)` like the
  other telemetry, so a bad one never fails the report):
  ```jsonc
  "rom": {
    "bus": 16,                   // 16 (one adapter) or 32 (a pair)
    "adapters": ["ok"],          // per port: "ok" | "absent" | "unpowered" | "error"
    "free": 7340032,             // bytes free in the store (the smaller of the two on a pair)
    "running": 0,                // index into images, -1 unknown
    "default": 0,                // index into images, -1 none (= the first boots)
    "images": [                  // in menu order
      { "size": 524288, "crc": "fc24ae0d", "ver": 40, "rev": 63 }
      // on a pair both adapters hold the same images; the board reports one list and flags a mismatch
    ],
    "jobAck": 12,                // the last job seq the board has finished (see below)
    "job": { "seq": 12, "ok": true, "error": null, "index": 4 }   // the result of jobAck's job
  }
  ```
  The server stores it on the device row (`devices.rom_state jsonb`, `rom_state_at`). The board sends a status
  report after every job and every 60 s, and whenever its list changes on its own (a switch on the Amiga's
  menu: the main board polls the adapter's HELLO/LIST every few seconds while online).
- Images are matched to ROM: entries by `(size, crc32)` of the whole canonical image (the same on 16- and
  32-bit boards). An image with no match shows as "Unknown ROM (crc …)" with *Copy to ROM:*.

### The job queue

Table `rom_jobs`: `id`, `org_id`, `device_id`, `seq` (per device, increasing), `kind`, `args jsonb`, `state`
(`pending` | `sent` | `done` | `failed` | `expired`), `error`, `result jsonb`, `created_by`, `created_at`,
`sent_at`, `done_at`.

Kinds and args:

| kind | args | board does |
|---|---|---|
| `add` | `{ sha256, size, bus }` | GET `/api/device/rom/<sha256>` into PSRAM, check sha256 + the WROM CRC, upload the whole image to the adapter (32-bit: to both adapters); never touches the running image |
| `remove` | `{ crc, size }` | DELETE that image on the adapter(s) (identified by crc, not index: indices shift) |
| `arrange` | `{ order: [ {crc, size} … ], default: {crc…} \| null }` | write the order and default to the adapter(s) in one settings write |
| `restart` | `{ crc, size }` or `{ menu: true }` | link RESTART into that image without changing the default; `menu` opens the Amiga's ROM menu |
| `fetch` | `{ crc, size }` | read the image back off one adapter (it holds the whole image), POST it to `/api/device/rom-upload` |

- Poll: the board sends `?romAck=<seq>`; the poll answers with `"romJob": { seq, kind, args }` for the lowest
  pending/sent job above `romAck`, and wakes the hold when a job is created (same mechanism as `xfer`). One job
  at a time. The board reports the result in the next status (`rom.jobAck`, `rom.job`), and only then acks it
  on the following poll. A job is `sent` when first delivered, `done`/`failed` on the board's report.
- **No silent queues** (anti-goal): the web refuses to create jobs for a board that isn't online (last seen
  within the poll window). A job not finished within 5 minutes becomes `expired` and the UI says so; the board
  drops a job whose seq it was handed more than 5 minutes ago (its clock: since it received it).
- Ordering edits are client-side until *Save to adapter*, which creates one `arrange` job.
- Restart offer: after an `add` job is `done`, the card/volume shows *Restart now* / *Later*; *Restart now*
  creates a `restart` job for that image.

### Images endpoint and copy-back

- `GET /api/device/rom/<sha256>`: `requireDevice`, entitlement check (org owns the ROM), the WROM container
  from INTEGRATION.md §3 (`'WROM'`, version 1, size, crc32, payload: big-endian, whole, not split). 404 when not
  entitled or unknown; 503 on blob trouble. `cache-control: no-store`.
- `POST /api/device/rom-upload` (board, bearer): the WROM container of an image read off the board. The server
  checks its CRC, normalises, hashes and registers it into the board's org's ROM: exactly like a browser upload
  (dedupe by sha256), and puts the new ROM id in the job's result.

### ROM: library

- Table `roms`: `id` (stableId), `org_id`, `sha256` (canonical image), `name` (editable), `detected_name`,
  `kind` (`kickstart` | `other`), `ver`, `rev`, `size` (262144 / 524288), `bus` (16 | 32), `crc32`
  (of the whole canonical image; adapters hold whole images, so no per-half crcs),
  `source_name`, `created_by`, `created_at`. Unique `(org_id, sha256)`; a delete is a hard delete (final review).
- Bytes: `blobs` + `entitlements` as disks do, in a new `romStore` (`rom/<sha256>`), added to
  `blob-gc-run.ts`'s reference set.
- Ingest mirrors the disk path (`runLibraryIngest` → `registerUploads`): normalise **client-side before
  hashing**, so every layout of one ROM gets one sha256. The normaliser is a TypeScript port of
  `wifi-rom/firmware/tools/romslot.py` (`normalise`, `read_inputs`): byte-swapped dumps, split hi/lo halves
  (two files, or one file of interleaved/concatenated halves), 256 KB images mirrored or not; it must detect the
  layout itself and never ask the user (standing rule). Server re-verifies size and that the result is a
  plausible ROM. Final review ruling: a ROM upload proves possession -- `POST /api/roms` takes the image bytes
  (application/octet-stream, at most 600 KB), the server normalises them again and stores the canonical image; no
  `/api/ingest/check` or presign, and no entitlement for a sha the caller did not send. A single file that is no
  Kickstart in any layout is refused ("copy both halves together"), except the board's own copy-back.
- Recognition: Kickstart from the header (`0x1111`/`0x1114` + `jmp`, version/revision at offset 12) and a small
  table of known ROM crc32s → names ("Kickstart 3.1 (A500/A600/A2000)"); bus width from the table, else 16.
  Unknown ROMs keep their file name. Names are editable.
- Upload sizes: canonical 256 KB or 512 KB (inputs may be two split files). Others are refused with a reason.

### Files

- New device `ROM:` (driver `rom-driver.ts`): flat list of the org's ROMs; columns Name, Version, Size, Bus,
  On boards (names of boards whose reported list matches). Drop / upload into it ingests; rename, delete,
  download as elsewhere in Files. `EntryKind` gains `'rom'` (icon, size cell, actions).
- New volumes `WIFIROM: <board>` (driver `wifirom-driver.ts`), one per ROM board in the org, listing the board's
  reported images in menu order with ★ and "running". Greyed out and read-only when the board is offline.
  - copy/drag ROM: → board: an `add` job (refused with a reason when bus widths differ or there isn't room);
  - copy board → ROM:: a `fetch` job;
  - delete on the board volume: a `remove` job (with a confirm; refused for the running image).
  Copy progress shows as the job's state (pending → copying → done/failed) in the pane, as `NET:` jobs do.
- Floppy-only targets (`send-targets.ts`, NET:, Transfer) must exclude ROM boards.

### Devices: the ROM board card

Layout "A, with default, order and saving" from the brainstorm (`.superpowers/brainstorm/…/rom-card-v2.html`):

```
┌───────────────────────────────────────────────────────────────┐
│ [chip art]  wifirom                                 ● Online  │
│             Running Kickstart 3.1 (40.63) · ★ 3.1 · 16-bit    │
│  #  ROM                                   Version             │
│ ⋮⋮ 1 Kickstart 3.1 (A500/A600/A2000) ★     40.63  [running] ⋯ │
│ ⋮⋮ 2 Kickstart 3.2.1                       47.102            ⋯ │
│ ⋮⋮ 3 Kickstart 2.04                        37.175            ⋯ │
│ [ Order changed …        Save to adapter | Undo ]             │
│ [+ Add from ROM:]   7.1 MB free · adding never disturbs the Amiga │
└───────────────────────────────────────────────────────────────┘
⋯ menu: Restart into it now · ★ Make default · Move to top · Download · Remove from board
```

- Simple by default (guiding principle): the list, *Restart into it now*, *+ Add from ROM:*, and the restart offer.
  Reordering is an *Arrange* mode (drag handles and the Save bar appear only there) *(Claude's call, from the
  principle)*; ★ *Make default* and *Remove from board* live in the ⋯ menu.
- Drag reorders; ★ *Make default* and reorders are pending until *Save to adapter* (one `arrange` job);
  *Undo* drops them. *Restart into it now* is immediate (a `restart` job), never pending, never changes ★.
- After an `add` finishes: a yellow strip "X is on the board. Restart the Amiga into it? [Restart now] [Later]".
- *Download* streams the ROM: copy (if the image matches one) or offers *Copy to ROM:* first.
- `DeviceCard` branches on `devices.kind`: ROM boards get this card instead of DriveBox/DriveFront/
  SecondDrive/Transfer pieces; the alias, board settings (Wi-Fi, server) and online pill are shared.
- *Open ROM menu on the Amiga* (a `restart` job with `menu: true`) sits in the card's header menu.

### Adapter firmware changes (wifi-rom/firmware/adapter)

1. **RESTART no longer saves the default.** `romswitch_trap`'s boot path must not call `rom_store_select`
   (today `finish(RUN_SWITCHED)` saves it). The banner path (Amiga-side choice) keeps saving, as now.
2. **Order.** The settings record gains an order list (up to 32 image offsets; images not in it follow in store
   order). The banner/menu, its 1-9 keys, LIST and the link's indices all follow this order. New link command
   **ARRANGE** (order + default in one A/B settings write). Old settings without an order read as store order.
3. **READ** (offset, length → up to 1 KB) for copy-back; reads flash, never disturbs serving.
4. LIST/HELLO stay compatible; LIST reports images in menu order and adds the running index if not already
   derivable. Bump the link protocol version.
5. WinUAE model (`firmware/sim`) and `link.py` follow the new commands.

6. **Automatic space reclaim (compaction).** Removing a ROM must give its space back without the user doing
   anything. When an `add` needs more room than is left after the last live image and removed images hold
   enough, the adapter compacts first (also allowed while idle after removes). Constraints:
   - never disturbs the running Amiga (serving is from SRAM, as for any flash write);
   - power-loss safe (issue #11): at every instant at least the default and running images stay bootable, and
     the store scans to a valid list after a cut at any point (e.g. move one image at a time into free space
     below it, header last, and clear the old copy's magic only after the new one verifies);
   - the running image's identity (offset + crc in `romswitch_t`) and the default selection follow the moves.
   The design of the move order is left to the builder; it must be proven in the WinUAE model and with a power
   cut on the bench before shipping. `free` in the status report counts reclaimable space as free.

### Main board firmware changes (wifi-rom/firmware/mainboard)

- Poll with `romAck`; parse `romJob`; run jobs on the network core; report `rom` in status after each job and
  every 60 s, plus when a periodic adapter HELLO/LIST shows a change.
- `add`: stream `/api/device/rom/<sha>` into PSRAM (8 MB), check sha256 (floppy's `sha256.c`) and CRC, then
  link upload of the whole image; 32-bit: to both adapters, and if one fails the other's copy is removed again.
- Poll body: raise `BODY_MAX` to 4 KB so an `arrange` with 32 entries fits. *(builder-check, Claude's call)*
- `fetch`: READ from one adapter (whole image), POST to `/api/device/rom-upload`.
- `bus`/`adapters` from which ports have a powered adapter answering HELLO and their roles (16 / hi / lo).
- Drop the old single-`desired` handling in `rom_client.c`.

## Decided in the brainstorm (user's calls)

- ROM: is its own Files device; ROMs don't mix with disks or loose files.
- Loading a ROM onto a board adds it and *offers* a restart; sideloading never disturbs a running Amiga.
- You can list the board's ROMs, choose the active one, set the default, rearrange the order, and save it to
  the adapter.
- Device card layout A (list) with ★ default, drag order, pending changes saved to the adapter.
- Switching from the web never changes the default unless *Make default* is chosen.
- In Files, each board is its own volume (B), copy across to load, copy back to save off a board.
- The job queue (approach 1).
- 32-bit restart/menu deferred until real 32-bit tests.
- Housekeeping automatic ("make it easy"): compaction happens by itself; advanced options only for tinkerers.

## Proposed by Claude, accepted in the playback (correctable)

- Offline boards: volume greyed, jobs refused (no queue for later). "Online" for jobs means the board is polling
  **and** its adapters answer (`rom.adapters` all "ok" in the last report): the main board normally runs off the
  Amiga's 5 V, but on USB it can be online with the Amiga off; then the volume and card show the last known list
  greyed with "Amiga is off", and jobs are refused with that reason. *(builder-check, Claude's call)*
- Order/default edited on the card only; the volume does copy in, copy out, remove.
- A 32-bit board shows one volume; halves invisible; bus mismatches refused with a reason.
- Names from the Kickstart header + a known-checksum table; editable.

## Left to the builder

- Exact table/column names, migration numbering, API route shapes beyond the fields above.
- The known-ROM checksum table's contents and where it lives (a TS module is fine).
- Job expiry details, polling interval of the board's adapter watch (a few seconds), UI copy.
- Whether ROM: lists show a "used on boards" filter; icon art for ROM rows and the chip on the card.
- How the board reports progress inside a long `add` (optional `rom.job.progress`), if at all.
- Test plan: unit tests for the normaliser (fixtures from real dump layouts in the user's ROM folder, never
  committed), DB tests for jobs/ingest, e2e with the existing fake-board helpers extended for `kind: rom`, and
  the adapter changes in the WinUAE model before hardware.
