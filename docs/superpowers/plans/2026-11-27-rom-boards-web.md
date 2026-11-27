# ROM boards in webadf (web side) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** webadf knows ROM boards: a per-org ROM: library in Files, each wifirom board as a Files volume, a ROM board card on Devices, and a per-board job queue the board polls (add, remove, arrange, restart, fetch).

**Architecture:** ROM bytes go through the existing blob path (`diskStore` + `blobs` + `entitlements`, so the blob GC
already keeps them) with a new `roms` table on top. Boards report their adapter contents in `POST
/api/device/status` (`rom` object, stored on `devices.rom_state`); web actions become `rom_jobs` rows delivered one
at a time in the poll (`romJob`, acked by `?romAck=`). Files gets two devices, `ROM` and `WIFIROM`, as drivers.

**Tech Stack:** Next.js (read `node_modules/next/dist/docs/` before writing route/page code, per AGENTS.md),
TypeScript, drizzle-orm + Postgres, zod, vitest (`pnpm test`, `pnpm test:db`), Playwright (`pnpm e2e`).

**Spec:** `docs/superpowers/specs/2026-11-27-rom-boards-design.md`. The main-board and adapter firmware parts of that
spec are separate plans (next); this plan stops at the HTTP contract the board uses, proved by an e2e fake board.

## Global Constraints

- ROM: is per organisation; bytes are only served to the org's own boards (entitlement check). No sharing.
- Canonical image: big-endian, whole, not split; sizes **262144 or 524288** only. 1 MB is refused.
- Normalisation happens **client-side before hashing**, so every layout of one ROM gets one sha256; never ask the
  user which layout (standing rule).
- Board kind: `devices.kind` `'floppy' | 'rom'`, default `'floppy'`, set once at registration from `"kind":"rom"`.
- Switching (`restart`) never changes the default; only `arrange` (from *Make default*) does.
- Jobs are refused unless the board is online (polled within 60 s) **and** its last report has every adapter `"ok"`;
  the refusal says "Board is offline" or "Amiga is off".
- A job not done 5 minutes after it was created becomes `expired`.
- 32-bit boards: no `restart` jobs (refused: "Restart on 32-bit boards comes later"); add/remove/arrange/fetch ok.
- Bus mismatch (a 32-bit ROM to a 16-bit board or the reverse) is refused with a reason.
- Simple by default: the ROM card shows list, *Restart into it now*, *+ Add from ROM:*, restart offer; reorder only
  in *Arrange* mode; ★ *Make default* and *Remove from board* in the row's ⋯ menu.
- Client components never import `@/db` (`src/lib/client-bundle-boundary.test.ts`).
- Real Kickstart dumps are never committed: tests build synthetic ROMs (`makeTestRom` in Task 1).

**Deviation from the spec, decided here:** the spec named a separate `romStore` (`rom/<sha>`); this plan stores ROM
bytes in `diskStore` instead. Reason: the blob GC already keeps any sha with an `entitlements` row and already walks
`diskStore`, so no GC change is needed, and `/api/ingest/check` + `/api/ingest/presign` are reused unchanged. Disk
routes cannot serve a ROM because they require a `disks` row.

## Review Focus

1. The same Kickstart uploaded twice in different layouts (byte-swapped, split hi/lo, even/odd) must end as **one**
   ROM: row, the second upload saying it was already there. (Task 1 + Task 4 tests.)
2. A board whose Amiga is off (adapters `"unpowered"`) or that stopped polling must refuse jobs with the right reason,
   and its volume/card show the last known list greyed. (Task 6, Task 7, Task 8 tests.)
3. The Amiga's own menu changing the default: the next status report must simply show the new ★; nothing on the
   server reverts it, and pending client-side arrange edits are dropped when the reported default changes. (Task 3
   + Task 8.)
4. Another org's board asking `/api/device/rom/<sha>` for a ROM it doesn't own gets 404, even if the sha exists.
   (Task 5.)
5. A job the board never finishes (it reboots mid-add) shows as expired after 5 minutes, the UI offers to try again,
   and a late result for an expired job is ignored. (Task 6.)

---

### Task 1: ROM normaliser and recogniser (pure TypeScript)

**Files:**
- Create: `src/lib/rom/layout.ts`, `src/lib/rom/recognise.ts`, `src/lib/rom/known-roms.ts`,
  `src/lib/rom/test-rom.ts` (test helper, also used by e2e)
- Test: `src/lib/rom/layout.test.ts`, `src/lib/rom/recognise.test.ts`

**Interfaces:**
- Produces:
  - `type RomInput = { name: string; bytes: Uint8Array }`
  - `class RomLayoutError extends Error {}`
  - `normaliseRom(inputs: RomInput[]): { image: Uint8Array; layout: string; warnings: string[] }` — throws
    `RomLayoutError` with a user-facing message
  - `kickChecksumOk(rom: Uint8Array): boolean`, `hasResetSignature(rom: Uint8Array): boolean`
  - `recogniseRom(image: Uint8Array): { kind: 'kickstart' | 'other'; ver: number | null; rev: number | null; name: string | null; bus: 16 | 32 }`
  - `crc32(bytes: Uint8Array): string` (8 lowercase hex) — reuse an existing crc32 in `src/lib` if one exists
  - `makeTestRom(opts: { ver: number; rev: number; size: 262144 | 524288 }): Uint8Array` — a synthetic image with
    reset signature `11 14 4E F9`, ver/rev at offset 12/14 and a valid Kickstart checksum (fix up the checksum word
    at `size - 24`, as real Kickstarts do)

- [ ] **Step 1: Write the failing tests** (`layout.test.ts`):

```ts
const rom = makeTestRom({ ver: 40, rev: 63, size: 524288 });
it('keeps a canonical image', () => expect(normaliseRom([{ name: 'k.rom', bytes: rom }]).image).toEqual(rom));
it('un-swaps a byte-swapped dump', () => expect(normaliseRom([{ name: 'k.bin', bytes: swap16(rom) }]).image).toEqual(rom));
it('un-swaps word-swapped and byte-reversed 32-bit dumps', () => { /* swapWords32, reverse32 → rom */ });
it('joins a 32-bit hi/lo pair in either file order', () => {
  const [hi, lo] = splitWords(rom);            // test helper: hi = bytes 0-1 of each longword, lo = 2-3
  expect(normaliseRom([{ name: 'hi', bytes: hi }, { name: 'lo', bytes: lo }]).image).toEqual(rom);
  expect(normaliseRom([{ name: 'lo', bytes: lo }, { name: 'hi', bytes: hi }]).image).toEqual(rom);
});
it('joins an even/odd byte pair', () => { /* splitBytes → rom */ });
it('refuses 1 MB with the reason', () => expect(() => normaliseRom([{ name: 'x', bytes: new Uint8Array(1 << 20) }])).toThrow(/256 KB and 512 KB/));
it('refuses a pair of unequal files', () => { /* toThrow(/same size/) */ });
it('keeps an unrecognisable single file as is, with a warning', () => { /* random 262144 bytes: image === input, warnings.length 1 */ });
it('warns for Kickstart older than 1.3', () => { /* ver 33 → warnings match /older than 1.3/ */ });
```

`recognise.test.ts`: `makeTestRom({ver:40,rev:63})` → `{kind:'kickstart', ver:40, rev:63}`; a test image whose crc is
added to a test-only entry of the known table gets that name and bus; an image without the signature → `kind:'other'`,
`ver:null`.

- [ ] **Step 2: Run** `pnpm test src/lib/rom` — Expected: FAIL (modules missing).
- [ ] **Step 3: Implement** `layout.ts` as a port of `wifi-rom/firmware/tools/romslot.py` `normalise` (single-file
  layouts: as is / swap16 / swapWords32 / reverse32; pairs: unit 2 with as-is or byte-swapped halves, unit 1 as is,
  both file orders; score = 2 × checksum + 1 × signature; best score wins; tie warning; score 0 with one file keeps it
  as is with a warning; score 0 with a pair throws). Zip and Cloanto-encrypted inputs are **not** handled here: a file
  starting with `AMIROMTYPE1` throws "Encrypted Amiga Forever ROM: decrypt it first". `recognise.ts` reads ver/rev
  (big-endian u16 at 12/14) when the signature is present; `known-roms.ts` maps crc32 → `{ name, bus }` for common
  Kickstarts (1.3 A500 c4f0f55f, 2.04 A500+ c3bdb240, 2.05 A600 83028fb5, 3.1 A500/A600/A2000 fc24ae0d, 3.1 A1200
  1483a091 bus 32, 3.1 A4000 d6bae334 bus 32, 3.2 47.96 8173d7b6, 3.2.1 47.102 4f078456; add others the builder can
  verify). Default bus 16.
- [ ] **Step 4: Run** `pnpm test src/lib/rom` — Expected: PASS.
- [ ] **Step 5: Commit** `feat(rom): normalise and recognise ROM dumps`.

### Task 2: Schema: board kind, reported ROM state, roms, rom_jobs

**Files:**
- Modify: `src/db/schema/devices.ts` (add `kind`, `romState`, `romStateAt`, `romJobVersion`)
- Create: `src/db/schema/roms.ts` (`roms`, `romJobs`), export from the schema index the others use
- Create: `drizzle/0062_rom_boards.sql` (+ `drizzle/meta` snapshot) via `pnpm db:generate`
- Create: `src/lib/rom/state.ts` (zod schema for the reported state, client-safe types)
- Test: `src/lib/rom/state.test.ts`

**Interfaces:**
- Produces:
  - `devices.kind: text('kind').notNull().default('floppy')`, `devices.romState: jsonb('rom_state').$type<RomState>()`,
    `devices.romStateAt: timestamp('rom_state_at', tz)`, `devices.romJobVersion: integer('rom_job_version').notNull().default(0)`
    (bumped on every job insert; wakes the poll)
  - `roms`: `id text pk` (stableId), `orgId`, `sha256` (→ blobs), `name`, `detectedName`, `kind` ('kickstart'|'other'),
    `ver int?`, `rev int?`, `size int`, `bus int`, `crc32 text`, `sourceName`, `createdBy`, `createdAt`, `deletedAt?`;
    unique index on `(orgId, sha256) where deletedAt is null`
  - `romJobs`: `id text pk`, `orgId`, `deviceId` (→ devices, cascade), `seq int`, `kind` ('add'|'remove'|'arrange'|
    'restart'|'fetch'), `args jsonb`, `state` ('pending'|'sent'|'done'|'failed'|'expired') default 'pending',
    `error text?`, `result jsonb?`, `createdBy?`, `createdAt`, `sentAt?`, `doneAt?`; unique `(deviceId, seq)`
  - `romStateSchema` (zod) and `type RomState = { bus: 16|32; adapters: ('ok'|'absent'|'unpowered'|'error')[]; free: number;
    running: number; default: number; images: { size: number; crc: string; ver: number|null; rev: number|null }[];
    jobAck: number; job: { seq: number; ok: boolean; error: string|null; index: number|null } | null }`
    — images max 32, crc `/^[0-9a-f]{8}$/`, size 262144|524288
- [ ] **Step 1: Write the failing test** `state.test.ts`: the spec's example object parses; `images` of 33 fails;
  a crc `"FC24AE0D"` is lower-cased or rejected (pick one, assert it); `adapters` with an unknown word fails.
- [ ] **Step 2: Run** `pnpm test src/lib/rom/state` — FAIL.
- [ ] **Step 3: Implement** the schema files and `state.ts`; run `pnpm db:generate` and rename the file to
  `0062_rom_boards.sql`; `pnpm db:migrate` against the dev db (`pnpm db:dev start`).
- [ ] **Step 4: Run** `pnpm test src/lib/rom/state && pnpm typecheck` (or `pnpm tsc --noEmit`) — PASS.
- [ ] **Step 5: Commit** `feat(rom): schema for ROM boards, roms and rom_jobs`.

### Task 3: Register with kind; status carries `rom`

**Files:**
- Modify: `src/app/api/device/register/route.ts` (body `kind: z.enum(['floppy','rom']).optional()`; insert `kind`)
- Modify: `src/app/api/device/status/route.ts` (body `rom: romStateSchema.optional().catch(undefined)`; for
  `kind='rom'` devices call `recordRomState`)
- Create: `src/lib/rom/board.ts`
- Test: `src/lib/rom/board.db.test.ts`

**Interfaces:**
- Consumes: Task 2 schema, `romStateSchema`.
- Produces:
  - `recordRomState(deviceId: string, state: RomState, now?: Date): Promise<void>` — stores `rom_state`,
    `rom_state_at`; if `state.job` names a job of this device in state `sent` (or `pending`), sets it `done`/`failed`
    with `error`, `result: { index }`, `doneAt`; a result for an `expired` or unknown seq is ignored.
  - `romBoardOnline(row: { lastSeenAt: Date|null; romState: RomState|null }, now?: Date): { ok: true } | { ok: false; reason: 'offline' | 'amiga_off' }`
    — offline when `lastSeenAt` older than 60 s; amiga_off when any adapter isn't `"ok"`.
- [ ] **Step 1: Write failing db tests:** registering with `kind:'rom'` stores `kind='rom'`, without it `'floppy'`;
  `recordRomState` stores the state; a `job` result marks the job done with `result.index`; a result for an expired
  job leaves it expired; a floppy device's `rom` field is ignored by the route (status 200, nothing stored);
  `romBoardOnline` returns `amiga_off` for `adapters:['unpowered']` and `offline` for a stale `lastSeenAt`.
- [ ] **Step 2: Run** `pnpm test:db src/lib/rom/board.db.test.ts` — FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** the db test and `pnpm test src/app/api/device` — PASS.
- [ ] **Step 5: Commit** `feat(rom): boards register as rom and report their adapters`.

### Task 4: ROM: library (ingest, list, rename, delete)

**Files:**
- Modify: `src/lib/ingest-complete.ts` (export `verify` and its `Verdict` type; no behaviour change)
- Create: `src/lib/rom/library.ts`; routes `src/app/api/roms/route.ts` (GET list, POST complete),
  `src/app/api/roms/[id]/route.ts` (PATCH rename, DELETE)
- Create: `src/lib/rom/ingest-client.ts` (client-side: normalise → sha256 → `/api/ingest/check` →
  `/api/ingest/presign` → PUT → `POST /api/roms`)
- Test: `src/lib/rom/library.db.test.ts`, `src/lib/rom/ingest-client.test.ts`

**Interfaces:**
- Consumes: `normaliseRom`, `recogniseRom`, `crc32` (Task 1); `verify` (exported); `stableId` (`src/lib/ingest.ts`).
- Produces:
  - `type RomRow = { id: string; name: string; detectedName: string | null; kind: 'kickstart'|'other'; ver: number|null;
    rev: number|null; size: number; bus: 16|32; crc32: string; sha256: string; createdAt: string }` (client-safe, in
    `src/lib/rom/types.ts`)
  - `registerRom(orgId: string, userId: string|null, f: { sha256: string; size: number; sourceName: string }): Promise<{ rom: RomRow; existed: boolean }>`
    — verifies the stored blob (via `verify`), re-checks size ∈ {262144, 524288} and recognises it **server-side from
    the bytes** (never trusts client names), upserts `blobs` + `entitlements` (`sourceFilename` = sourceName), inserts
    `roms` unless a live row with that sha exists (then `existed: true`).
  - `listRoms(orgId): Promise<RomRow[]>`, `renameRom(orgId, id, name): Promise<RomRow|null>` (1..64 chars, trimmed),
    `deleteRom(orgId, id): Promise<boolean>` (sets `deletedAt`; the entitlement stays until no live row for that sha
    remains in the org, then is removed so GC can collect it).
  - `POST /api/roms` body `{ sha256, size, sourceName }` → `{ rom, existed }`; `GET /api/roms` → `{ roms }`.
  - `ingestRomFiles(files: File[], io: { fetch: typeof fetch }): Promise<{ rom: RomRow; existed: boolean; warnings: string[] }>`
    — 1 file or 2 files (a split pair); throws `RomLayoutError` messages unchanged.
- [ ] **Step 1: Write failing tests:** db: registering the same sha twice returns `existed:true` and one row; a blob of
  1 MB is refused (`size_not_rom`); recognised name/ver come from the bytes even if the client lies; delete hides it
  from `listRoms` and a later re-upload creates a fresh row; another org can't rename or delete it. Unit
  (`ingest-client.test.ts`, fake fetch): a byte-swapped and a split upload of the same `makeTestRom` both POST the
  same sha256.
- [ ] **Step 2: Run** `pnpm test:db src/lib/rom/library.db.test.ts && pnpm test src/lib/rom/ingest-client` — FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** the same — PASS.
- [ ] **Step 5: Commit** `feat(rom): ROM: library ingest, list, rename, delete`.

### Task 5: Board endpoints: image download and copy-back upload

**Files:**
- Create: `src/app/api/device/rom/[sha256]/route.ts` (GET), `src/app/api/device/rom-upload/route.ts` (POST)
- Create: `src/lib/rom/wrom.ts` (container encode/decode)
- Test: `src/lib/rom/wrom.test.ts`, `src/lib/rom/device-rom.db.test.ts`

**Interfaces:**
- Produces:
  - `encodeWrom(payload: Uint8Array): Uint8Array` — 16-byte header, little-endian: `0x4D4F5257` ('WROM'), `1`,
    size, crc32 (as u32) then payload; `decodeWrom(bytes): { payload: Uint8Array } ` throws on bad magic/version/size/crc.
  - GET `/api/device/rom/<sha256>`: `requireDevice`; device kind must be `rom` (else 404); 404 unless the device's org
    has a **live `roms` row** with that sha; 503 `blob_unavailable` on a store failure; 200 `application/octet-stream`,
    `content-length`, `cache-control: no-store`.
  - POST `/api/device/rom-upload` (`requireDevice`, kind `rom`, body = WROM container, ≤ 600 KB): decode, refuse a bad
    container 400; put the payload into `diskStore` under its sha256 if absent; `registerRom(device.orgId, null, …,
    sourceName: "From <board name>")`; → `{ romId, existed }`. Also, if the device has a `sent` `fetch` job, put
    `{ romId }` into its `result` (the board's status report then marks it done).
- [ ] **Step 1: Write failing tests:** `wrom.test.ts` round-trip + each rejection; db: the owning board gets the bytes
  (header + payload, crc matches), another org's board gets 404 for the same sha, a floppy board gets 404, a deleted
  ROM gets 404; rom-upload of a container registers a ROM: row and is idempotent.
- [ ] **Step 2: Run** `pnpm test src/lib/rom/wrom && pnpm test:db src/lib/rom/device-rom.db.test.ts` — FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** the same — PASS.
- [ ] **Step 5: Commit** `feat(rom): board endpoints for ROM download and copy-back`.

### Task 6: The job queue and the poll

**Files:**
- Create: `src/lib/rom/jobs.ts`; routes `src/app/api/devices/[id]/rom-jobs/route.ts` (POST create, GET recent)
- Modify: `src/lib/mount.ts` (`readPollTick` selects `romJobVersion`), `src/app/api/device/poll/route.ts`
  (parse `romAck`, wake when `romJobVersion` moved past the last delivered, add `romJob` to the body)
- Test: `src/lib/rom/jobs.db.test.ts`, `src/lib/device-limits.test.ts` (extend the body-size check)

**Interfaces:**
- Consumes: `romBoardOnline` (Task 3), `RomRow`/`listRoms` (Task 4).
- Produces:
  - `type RomJobKind = 'add'|'remove'|'arrange'|'restart'|'fetch'`; args (all images identified by `{ crc: string; size: number }`):
    add `{ sha256, size, bus }`; remove `{ crc, size }`; arrange `{ order: {crc,size}[]; default: {crc,size} | null }`;
    restart `{ crc, size } | { menu: true }`; fetch `{ crc, size }`.
  - `createRomJob(orgId: string, userId: string|null, deviceId: string, kind: RomJobKind, args: unknown, now?: Date):
    Promise<{ ok: true; job: RomJobView } | { ok: false; reason: 'not_found'|'not_rom'|'offline'|'amiga_off'|'bus_mismatch'|'no_room'|'restart_32_later'|'bad_args'|'running' }>`
    — validates args with zod; `add` checks the ROM's bus vs the board's and `size ≤ romState.free`; `remove` refuses
    the running image (`running`); `restart` refused on bus 32; `seq` = max(seq)+1 per device; bumps `romJobVersion`.
  - `type RomJobView = { id; seq; kind; args; state; error; result; createdAt; doneAt }` (client-safe, `types.ts`).
  - `nextRomJob(deviceId: string, romAck: number, now?: Date): Promise<{ seq; kind; args } | null>` — first expires jobs
    older than 5 min (not done/failed), then returns the lowest `pending`/`sent` job with `seq > romAck`, marking it
    `sent` (`sentAt`) when first delivered.
  - Poll body field: `romJob?: { seq: number; kind: RomJobKind; args: object }`, only for `kind='rom'` boards that
    sent `romAck` (absent = a board that can't do jobs). Must keep the poll body ≤ 4096 bytes with a 32-entry arrange.
  - `listRomJobs(orgId, deviceId, limit = 20): Promise<RomJobView[]>`.
- [ ] **Step 1: Write failing db tests:** create refuses offline / amiga_off / bus_mismatch / no_room / running /
  restart on 32-bit with those reasons; seqs increase per device; `nextRomJob` returns jobs in order, one at a time,
  marks `sent`, skips ≤ romAck; a 6-minute-old pending job is `expired` and not delivered; a different org can't
  create jobs on the board (`not_found`). Extend `device-limits.test.ts`: a poll body with a 32-entry arrange fits 4096.
- [ ] **Step 2: Run** `pnpm test:db src/lib/rom/jobs.db.test.ts && pnpm test src/lib/device-limits` — FAIL.
- [ ] **Step 3: Implement** (`jobs.ts`, the routes, the poll changes; POST body `{ kind, args }`, 409 with
  `{ reason }` on a refusal).
- [ ] **Step 4: Run** the same plus `pnpm test src/app/api/device/poll` — PASS.
- [ ] **Step 5: Commit** `feat(rom): per-board job queue delivered in the poll`.

### Task 7: Files: the ROM: and WIFIROM: devices

**Files:**
- Modify: `src/lib/files/path.ts` (`Device` gains `'ROM' | 'WIFIROM'`; `DEVICES`; `PANE_DEVICES` order
  `['STASH','LIBRARY','NET','ROM','WIFIROM']`), `src/lib/files/types.ts` (`EntryKind` gains `'rom'`, `'romboard'`;
  `FsEntry` gains optional `rom?: { ver: number|null; rev: number|null; bus: 16|32; running?: boolean; isDefault?: boolean; onBoards?: string[]; known: boolean }`),
  `src/lib/files/drivers.ts`
- Create: `src/lib/files/rom-driver.ts`, `src/lib/files/wifirom-driver.ts`
- Modify: `src/lib/send-targets.ts` (and NET: board listing) to skip `kind='rom'` boards
- Test: `src/lib/files/rom-driver.db.test.ts`, `src/lib/files/wifirom-driver.db.test.ts`

**Interfaces:**
- Consumes: `listRoms`/`renameRom`/`deleteRom`/`registerRom` (Task 4), `createRomJob` (Task 6), `romBoardOnline` (Task 3).
- Produces:
  - `ROM:` root lists the org's ROMs as `kind:'rom'` entries, path `ROM:/<romId>`, name = ROM name, size, `rom.onBoards`
    = names of rom boards whose reported images contain its `(crc32,size)`. `read` = canonical bytes (download, name
    `<name>.rom`). `write` accepts incoming files (from STASH: or another device): runs `normaliseRom` server-side on
    each file (single-file only; a pair is the client drop path), puts bytes into `diskStore`, `registerRom`. `rename`,
    `remove` → library functions.
  - `WIFIROM:` root lists the org's `kind='rom'` boards as `kind:'romboard'` (path `WIFIROM:/<deviceId>`, name = board
    name); inside, the reported images in menu order as `kind:'rom'` with `running`, `isDefault`, `known` (matched to a
    ROM: row by `(crc,size)`; unknown ones are named "Unknown ROM (<crc>)"). A board not online (Task 3) lists with
    `marks: ['offline']` or `['amiga-off']` and refuses writes.
  - Copy `ROM:/<id>` → `WIFIROM:/<deviceId>`: `createRomJob(...'add'...)`; the outcome's `job` carries the job id so the
    pane follows it (as NET: copies do). Copy `WIFIROM:/<dev>/<crc>-<size>` → `ROM:`: a `fetch` job. Delete inside a
    board volume: a `remove` job. Moves between ROM: and WIFIROM: are refused (`unsupported`). Refusal codes map the
    job reasons to readable details.
- [ ] **Step 1: Write failing db tests** covering each listing and each op above, including: offline board refuses a
  copy with detail "Board is offline", Amiga off → "Amiga is off", 32-bit ROM to 16-bit board → bus mismatch detail;
  `onBoards` shows the board after a status report containing the ROM; send-targets no longer lists a rom board.
- [ ] **Step 2: Run** `pnpm test:db src/lib/files/rom-driver.db.test.ts src/lib/files/wifirom-driver.db.test.ts` — FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** the same plus `pnpm test src/lib/files` — PASS.
- [ ] **Step 5: Commit** `feat(files): ROM: library and WIFIROM: board volumes`.

### Task 8: UI: Files panes for ROMs, and the ROM board card

**Files:**
- Modify: `src/components/files/pane.tsx` (glyph for `rom`/`romboard`, Version/Bus columns when the pane is on ROM: or
  WIFIROM:, ★ and "running" marks, greyed rows for offline/amiga-off boards, drop onto ROM: → `ingestRomFiles`)
- Create: `src/components/devices/rom-board-card.tsx` (client), `src/components/devices/rom-board-actions.ts`
  (client fetch wrappers for `/api/devices/[id]/rom-jobs`), `src/lib/rom/arrange.ts` (pure)
- Modify: `src/components/devices/device-card.tsx` (branch: `kind === 'rom'` → `RomBoardCard` in place of DriveFront,
  DriveBox, SecondDriveSetting, TransferBox, GetStarted; alias, board settings and online pill shared),
  `src/lib/queries.ts` `listDevices` (select `kind`, `romState`, `romStateAt`, recent jobs for rom boards)
- Test: `src/lib/rom/arrange.test.ts`; e2e in Task 9

**Interfaces:**
- Consumes: `RomState`, `RomRow`, `RomJobView`, the jobs route (Task 6), `listRoms` via `GET /api/roms`.
- Produces:
  - `arrange.ts`: `type ArrangeDraft = { order: {crc:string;size:number}[]; default: {crc:string;size:number} | null }`;
    `draftFrom(state: RomState): ArrangeDraft`; `moveTo(d, from: number, to: number): ArrangeDraft`;
    `makeDefault(d, i): ArrangeDraft`; `isDirty(d, state): boolean`; `reconcile(d, state): ArrangeDraft | null` —
    null (drop the draft) when the reported images or default changed under it (Review Focus 3).
  - Card behaviour (spec layout A): header "Running <name> · ★ <name> · <bus>-bit · <n> adapter(s)"; rows in menu
    order with ★ and a `running` tag; row ⋯ menu: *Restart into it now* (hidden on 32-bit), *Make default*, *Move to
    top*, *Download* (ROM: copy if known, else *Copy to ROM:*), *Remove from board* (disabled on the running row);
    *Arrange* toggles drag handles + the blue bar "Order changed … [Save to adapter] [Undo]" (one `arrange` job);
    *+ Add from ROM:* opens a picker of compatible ROM: entries → `add` job; while a job runs its row shows
    "Adding… / Removing…"; after an `add` is done: yellow strip "<name> is on the board. Restart the Amiga into it?
    [Restart now] [Later]" (not on 32-bit); header menu *Open ROM menu on the Amiga* (16-bit only); greyed with "Board
    is offline" / "Amiga is off" and actions disabled when not online; expired/failed jobs show their reason with
    *Try again*. Polling: refresh the card every 3 s while a job is pending, else on the page's usual cadence.
- [ ] **Step 1: Write failing unit tests** `arrange.test.ts` for each function, including `reconcile` → null when the
  reported default changed.
- [ ] **Step 2: Run** `pnpm test src/lib/rom/arrange` — FAIL.
- [ ] **Step 3: Implement** `arrange.ts`, then the card, the device-card branch, `listDevices`, and the pane changes.
- [ ] **Step 4: Run** `pnpm test && pnpm build` (the build is the client-bundle gate) — PASS.
- [ ] **Step 5: Commit** `feat(rom): ROM board card and ROM rows in Files`.

### Task 9: End to end with a fake ROM board

**Files:**
- Modify: `e2e/device-helpers.ts` (or create `e2e/rom-board.ts`): `pairRomBoard(page)`, `reportRom(token, state)`,
  `pollRomJob(token, romAck)`, using the real HTTP endpoints
- Create: `e2e/rom-boards.spec.ts`

**Interfaces:**
- Consumes: everything above through HTTP only; `makeTestRom` (Task 1) to make upload files at test time.

- [ ] **Step 1: Write the e2e spec** with these cases (desktop project; one mobile smoke for the card):
  1. Upload a byte-swapped test ROM into ROM: → one row "Kickstart 40.63"; upload the canonical one → "already in ROM:".
  2. Pair a fake board with `kind: rom`, report 2 images; Devices shows the ROM card with ★ and running.
  3. Copy from ROM: to `WIFIROM:/<board>` → the fake board's poll gets `romJob {kind:'add', args.sha256}`; it fetches
     `/api/device/rom/<sha>` (200, WROM), reports the new list with `job ok` → the card shows the restart strip;
     *Restart now* → next poll has `restart` with that crc; ★ unchanged in the card.
  4. Arrange: drag row 3 to top, *Save to adapter* → `arrange` job with that order; reporting a different default
     from the "Amiga" meanwhile drops the draft (Review Focus 3).
  5. Report `adapters: ['unpowered']` → the card and volume show "Amiga is off", copying refuses.
  6. A job left unanswered shows "expired" after the clock is advanced past 5 min (use the test clock hook the other
     device specs use, or set `created_at` back in the db helper).
- [ ] **Step 2: Run** `bash scripts/e2e-local.sh e2e/rom-boards.spec.ts` — FAIL first (before the last fixes), then PASS.
- [ ] **Step 3: Fix whatever the e2e finds**, rerun until PASS; run the full `pnpm test`, `pnpm test:db`, `pnpm build`.
- [ ] **Step 4: Commit** `test(rom): end-to-end ROM board flow with a fake board`.

---

## Follow-on plans (not this one)

- **Main board firmware:** `romAck` polling, job runner (add via PSRAM + sha256 + link upload; remove; arrange;
  restart; fetch via READ), status `rom` object, periodic adapter watch, `BODY_MAX` 4 KB, drop the single-desired code.
- **Adapter firmware:** RESTART without saving the default; ARRANGE (order + default); READ; menu/keys/LIST in the
  saved order; automatic power-safe compaction; protocol bump; WinUAE model + bench power-cut test.
