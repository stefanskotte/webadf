// The registration half of ingest, moved here unchanged from
// src/app/api/ingest/complete/route.ts so a second caller (/api/ingest/url)
// can share it. See registerUploads() below.

import { after } from 'next/server';
import { sweep } from '@/lib/tosec-sweep';
import { gzipSync } from 'node:zlib';
import { z } from 'zod';
import { and, eq, inArray, isNotNull, or, sql } from 'drizzle-orm';
import { BlobServiceRateLimited } from '@vercel/blob';
import { getDb } from '@/db';
import { blobs, entitlements, games, disks } from '@/db/schema/catalog';
import { diskVersions } from '@/db/schema/disk-history';
import { selectReleasableUploads } from '@/lib/blob-gc';
import { diskStore } from '@/lib/storage';
import { blobRefsElsewhere } from '@/lib/amiga-uploads';
import { completeBody, stableId } from '@/lib/ingest';
import { groupDisks } from '@/lib/grouping';
import { parseTosecName } from '@/lib/tosec';
import { contentHashes } from '@/lib/content-hashes';
import { volumeNameOf } from '@/lib/disk-label';
import { mapLimit } from '@/lib/pool';
import { chunk } from '@/lib/chunk';
import { inspectHfe, type HfeInspection } from '@/lib/hfe/inspect';
import { isHfeFilename } from '@/lib/disk-format';
import { MAX_HFE_PER_BATCH } from '@/lib/blob-upload';
import { ROM_AS_DISK_WORDS, romShasNotOwned } from '@/lib/rom/guard';

/** head() calls in flight at once. Bounded so a 500-file batch cannot fan out 500 requests. */
const STAT_CONCURRENCY = 12;
/** Full read-backs in flight at once. Lower: each one pulls ~880 KB. */
const VERIFY_CONCURRENCY = 4;
/** Rows per INSERT. Keeps any single statement well inside Postgres' parameter limit. */
const INSERT_CHUNK = 250;

export type Verdict =
  | { ok: true; sizeBytes: number; gzipSizeBytes: number | null;
      // Present only on the first-registration path, which is the only
      // branch that reads the bytes. A dedupe hit skips the read-back by
      // design and its blob already carries hashes from that first write.
      hashes: { crc32: string; md5: string; sha1: string } | null;
      // The bytes verify() read, kept only when the caller asked (an HFE,
      // which is inspected next): holding every read of a 500-file batch
      // would be ~440 MB.
      bytes?: Uint8Array;
      // The AmigaDOS volume name, read on the first-registration path only
      // (the bytes are in memory anyway): the disk row's label, which the
      // board prints after "Disk n/c" (src/lib/disk-label.ts). Null for a
      // non-DOS disk or a blank name; absent on a dedupe hit.
      volumeName?: string | null }
  | { ok: false; reason: 'not-stored' | 'size-mismatch' | 'digest-mismatch' | 'hfe-refused' };

/**
 * Decides whether the store really holds the content this file claims, and at
 * what size. Nothing about the client's payload is taken on trust.
 *
 * `alreadyRegistered` blobs skip the read-back: their digest was verified when
 * the row was first written and the key is immutable (allowOverwrite: false),
 * so re-reading ~880 KB on every dedupe hit would buy nothing. That is the
 * common case by far, and it stays a single head().
 *
 * A blob being registered for the FIRST time is read in full and hashed. This
 * is the only moment content addressing can actually be enforced, and it is
 * the moment the `blobs` row is created — before this, a PUT of arbitrary
 * bytes under any claimed hash was accepted with a 200 and catalogued.
 *
 * The digest is checked BEFORE the size claim, and is what decides deletion.
 * The size claim only describes the client's own belief; the digest is proof
 * about the content. So authentic bytes are never deleted because a client
 * miscounted, and inauthentic bytes are always deleted however the client
 * described them — which matters, because leaving them would park unverified
 * content at a key nobody can ever overwrite.
 */
export async function verify(
  sha256: string, claimedSize: number, alreadyRegistered: boolean, keepBytes = false,
): Promise<Verdict> {
  const stat = await diskStore.stat(sha256);
  if (!stat) return { ok: false, reason: 'not-stored' };

  if (alreadyRegistered) {
    if (stat.sizeBytes !== claimedSize) return { ok: false, reason: 'size-mismatch' };
    return { ok: true, sizeBytes: stat.sizeBytes, gzipSizeBytes: null, hashes: null };
  }

  const bytes = await diskStore.read(sha256);
  // One pass over bytes that are already in memory. This is the only moment
  // they ever are (see the comment on verify()), so it is the only free
  // opportunity to record the other three digests.
  const h = contentHashes(bytes);
  if (h.sha256 !== sha256) {
    await release(sha256);
    return { ok: false, reason: 'digest-mismatch' };
  }

  // Authentic content, wrongly described. Rejected (the caller has to send a
  // payload that matches reality) but deliberately NOT deleted: these bytes
  // are provably the content of this key, and the next /complete describing
  // them correctly will register them.
  if (bytes.byteLength !== claimedSize) return { ok: false, reason: 'size-mismatch' };

  // Recorded at ingest (Spec) so the "should we store these gzipped?" decision
  // can be revisited against real numbers instead of a guess. Free here: the
  // bytes are already in memory for the digest check, and this is the only
  // time they ever are.
  return {
    ok: true,
    sizeBytes: bytes.byteLength,
    gzipSizeBytes: gzipSync(bytes).byteLength,
    hashes: { crc32: h.crc32, md5: h.md5, sha1: h.sha1 },
    volumeName: volumeNameOf(bytes),
    ...(keepBytes ? { bytes } : {}),
  };
}

/**
 * Deletes the bytes at a key that failed verification, unless something names
 * the key (releaseRefused's check).
 *
 * Without this, a rejected upload leaves unverified content parked at
 * adf/<sha> that nobody can ever overwrite (allowOverwrite: false) — so the
 * legitimate owner of those bytes could never store them. Only ever called
 * for an UNREGISTERED key: content that already has a row was verified when
 * that row was written and must never be touched. And it asks first: a Send or
 * a STASH: file may name the key, whose bytes storeSendBytes has put there
 * (overwriting planted ones) since this request read them (Files increment 3,
 * carry b), and those must never be deleted.
 */
async function release(sha256: string): Promise<void> {
  await releaseRefused([sha256]);
}

/** The delete itself, best effort; only releaseRefused calls it, after its reference check. */
async function removeBytes(sha256: string): Promise<void> {
  try {
    await diskStore.remove(sha256);
  } catch {
    // Best effort. A key we could not free is a wedged key, but failing the
    // whole request over it would be worse — the rejection still stands.
  }
}

/**
 * Deletes the stored bytes of refused uploads that NOTHING references.
 *
 * `blobs` is global and content-addressed: another org may hold these exact
 * bytes (uploaded as an .adf, or as a playable copy of the same file), and
 * deleting them would break its disk. So this asks the teardown's own
 * question -- is the sha named by any blobs row, disk, entitlement or disk
 * history? -- and asks it NOW, not from the lookup at the top of the request:
 * a concurrent upload may have registered the same bytes since.
 *
 * A window remains between that check and the delete: a request that
 * verifies and registers the same bytes inside it would get a blobs row whose
 * object is gone. Closing it would need a lock spanning the store and the
 * database, which nothing in ingest takes; the window is two round trips
 * wide, and the bytes are ones this very request just refused.
 *
 * Best effort, like removeBytes(): a failed lookup leaves the bytes where they
 * were, which is the state before this existed, and never fails the request.
 */
export async function releaseRefused(shas: string[]): Promise<void> {
  if (shas.length === 0) return;
  const db = getDb();
  let rowed, diskRefs, entRefs, history, elsewhere;
  try {
    [rowed, diskRefs, entRefs, history, elsewhere] = await Promise.all([
      db.select({ sha256: blobs.sha256 }).from(blobs).where(inArray(blobs.sha256, shas)),
      db.select({ sha256: disks.sha256 }).from(disks).where(inArray(disks.sha256, shas)),
      db.select({ sha256: entitlements.sha256 }).from(entitlements).where(inArray(entitlements.sha256, shas)),
      db.select({ blob: diskVersions.blobSha256, image: diskVersions.imageSha256 }).from(diskVersions)
        .where(or(inArray(diskVersions.blobSha256, shas), inArray(diskVersions.imageSha256, shas))),
      blobRefsElsewhere(db, shas),
    ]);
  } catch (err) {
    console.error('ingest: could not check refused uploads for references; keeping their bytes', err);
    return;
  }
  const releasable = selectReleasableUploads(
    shas,
    rowed.map((r) => r.sha256),
    diskRefs.map((r) => r.sha256),
    entRefs.map((r) => r.sha256),
    // History, plus bytes a file from the Amiga or a queued transfer names: Add to library hands registerUploads bytes
    // the From the Amiga area still shows (plan 2026-10-19 ruling P6), and a refusal must not delete them.
    [...history.flatMap((h) => [h.blob, h.image]), ...elsewhere],
  );
  for (const s of releasable) await removeBytes(s);
}

export type CompleteFile = z.infer<typeof completeBody>['files'][number];

/**
 * Verifies and registers files whose bytes are already at adf/<sha256> in the
 * store: the whole of /api/ingest/complete after authentication and body
 * parsing. Shared by that route (bytes a browser or the CLI PUT to a presigned
 * URL) and by /api/ingest/url (bytes this server fetched and put itself), so
 * hashing, dedupe, HFE inspection, entitlements, grouping and the TOSEC sweep
 * stay ONE code path whichever way the bytes arrived.
 *
 * `orgId` must come from the session, never from a request body. Returns the
 * Response the route answers with, unchanged in shape and status.
 */
export async function registerUploads(orgId: string, files: CompleteFile[]): Promise<Response> {
  const db = getDb();

  // Each HFE costs ~100 ms of inspection (spec D3), and a ~2 MB read on a
  // dedupe hit, on top of verification, inside a 60 s budget. Both clients split their batches
  // with splitBatches(), so only a hand-rolled caller ever sees this.
  const hfeFiles = files.filter((f) => isHfeFilename(f.filename));
  if (hfeFiles.length > MAX_HFE_PER_BATCH) {
    return Response.json({ error: 'too_many_hfe', max: MAX_HFE_PER_BATCH }, { status: 400 });
  }
  const hfeNamed = new Set(hfeFiles.map((f) => f.sha256));
  const requestedShas = [...new Set(files.map((f) => f.sha256))];

  // A Kickstart ROM is never handed out by its hash: a sha a ROM names, that this org has no entitlement for, is
  // refused here, before anything is verified or granted. (Not released either: a roms row names the bytes.)
  const romRefused = await romShasNotOwned(orgId, requestedShas);
  const uniqueShas = requestedShas.filter((s) => !romRefused.has(s));

  // Which of these already have a blobs row? Drives whether verification has
  // to read the bytes back, and is a plain indexed PK lookup.
  const existingRows = await db
    .select({ sha256: blobs.sha256 })
    .from(blobs)
    .where(inArray(blobs.sha256, uniqueShas));
  const registered = new Set(existingRows.map((r) => r.sha256));

  // Claimed size per hash. If one request describes the same hash at two
  // different sizes, at most one can be right — take the first and let the
  // size check decide.
  const claimed = new Map<string, number>();
  for (const f of files) if (!claimed.has(f.sha256)) claimed.set(f.sha256, f.sizeBytes);

  const hfeInfo = new Map<string, Extract<HfeInspection, { ok: true }>>();
  const hfeRefusal = new Map<string, string>();

  const verdictFor = new Map<string, Verdict>();
  try {
    // Split by cost. Already-registered hashes are one head() each and run
    // wider; first-time registrations pull the whole blob and run narrower.
    // Both bounded -- neither may fan out 500 concurrent requests.
    const alreadyKnown = uniqueShas.filter((s) => registered.has(s));
    const needsRead = uniqueShas.filter((s) => !registered.has(s));

    const knownVerdicts = await mapLimit(alreadyKnown, STAT_CONCURRENCY, (s) =>
      verify(s, claimed.get(s)!, true));
    const newVerdicts = await mapLimit(needsRead, VERIFY_CONCURRENCY, (s) =>
      verify(s, claimed.get(s)!, false, hfeNamed.has(s)));

    alreadyKnown.forEach((s, i) => verdictFor.set(s, knownVerdicts[i]));
    needsRead.forEach((s, i) => verdictFor.set(s, newVerdicts[i]));

    // HFE (spec D3) is validated on EVERY registration, a dedupe hit
    // included: skipping the read-back above rests on the digest having been
    // proven once, which says nothing about whether these bytes are an HFE
    // the board can play -- another org may have uploaded them as anything.
    // A first registration reuses the bytes verify() already read; only a
    // dedupe hit pays for a read here.
    const hfeShas = uniqueShas.filter((s) => verdictFor.get(s)!.ok && hfeNamed.has(s));
    const inspections = await mapLimit(hfeShas, VERIFY_CONCURRENCY, async (s) => {
      const v = verdictFor.get(s) as Extract<Verdict, { ok: true }>;
      const bytes = v.bytes ?? await diskStore.read(s);
      delete v.bytes; // not needed past this point; let it go before the inserts
      return inspectHfe(bytes);
    });
    hfeShas.forEach((s, i) => {
      const r = inspections[i];
      if (r.ok) {
        hfeInfo.set(s, r);
      } else {
        verdictFor.set(s, { ok: false, reason: 'hfe-refused' });
        hfeRefusal.set(s, r.reason);
      }
    });

    // A REFUSED HFE IS RELEASED, unlike a size-mismatch. Both are authentic
    // bytes, but a size-mismatch is a mis-described upload the next correct
    // /complete will register, while a refused HFE never can be: the bytes
    // themselves are what was refused. Kept, they sat at adf/<sha> with no
    // row, invisible to every scanner and to the teardown's GC. Only when
    // nothing at all names them -- see releaseRefused.
    await releaseRefused([...hfeRefusal.keys()].filter((s) => !registered.has(s)));
  } catch (err) {
    // Unhandled before: the blob service rate-limiting one batch used to 500
    // the whole request with a stack trace. It is transient and retryable, so
    // say so.
    if (err instanceof BlobServiceRateLimited) {
      return Response.json(
        { error: 'blob store rate limited, retry this batch' },
        { status: 503, headers: { 'retry-after': String(err.retryAfter ?? 10) } },
      );
    }
    throw err;
  }

  const rejected: string[] = [...romRefused];
  const rejectedReasons: Record<string, string> = Object.fromEntries([...romRefused].map((s) => [s, ROM_AS_DISK_WORDS]));
  for (const s of uniqueShas) {
    const v = verdictFor.get(s)!;
    if (!v.ok) {
      rejected.push(s);
      rejectedReasons[s] = v.reason === 'hfe-refused' ? hfeRefusal.get(s)! : v.reason;
    }
  }

  // Every landed file now carries the store's size, not the client's claim.
  const landed = files
    .filter((f) => !romRefused.has(f.sha256) && verdictFor.get(f.sha256)!.ok)
    .map((f) => {
      const v = verdictFor.get(f.sha256) as Extract<Verdict, { ok: true }>;
      return { ...f, sizeBytes: v.sizeBytes };
    });

  if (landed.length === 0) {
    return Response.json({ created: 0, rejected, rejectedReasons }, { status: 409 });
  }

  const blobRows = [...new Map(landed.map((f) => {
    const v = verdictFor.get(f.sha256) as Extract<Verdict, { ok: true }>;
    return [f.sha256, {
      sha256: f.sha256,
      sizeBytes: v.sizeBytes,
      gzipSizeBytes: v.gzipSizeBytes,
      storageKey: diskStore.storageKey(f.sha256),
      crc32: v.hashes?.crc32 ?? null,
      md5: v.hashes?.md5 ?? null,
      sha1: v.hashes?.sha1 ?? null,
      hashedAt: v.hashes ? new Date() : null,
    }];
  })).values()];
  for (const part of chunk(blobRows, INSERT_CHUNK)) {
    await db.insert(blobs).values(part).onConflictDoNothing();
  }

  const entitlementRows = [...new Map(landed.map((f) =>
    [f.sha256, { orgId, sha256: f.sha256, sourceFilename: f.filename }])).values()];
  for (const part of chunk(entitlementRows, INSERT_CHUNK)) {
    await db.insert(entitlements).values(part).onConflictDoNothing();
  }

  // parseTosecName returns title: '' for a filename that is empty or is
  // nothing but an extension/bracket clause (e.g. ".adf", "[cr].adf"). The
  // bytes still landed and the entitlement above is still valid — a bad
  // filename doesn't mean the upload failed — but we must not write a
  // games row with an empty title, and grouping these under one blank-title
  // "game" key would incorrectly merge unrelated uploads. So: filter them
  // out of the grouping input entirely and report them separately.
  const groupable = landed.filter((f) => parseTosecName(f.filename).title.trim() !== '');
  const skippedTitle = landed
    .filter((f) => parseTosecName(f.filename).title.trim() === '')
    .map((f) => f.sha256);

  const grouped = groupDisks(groupable.map((f) => ({
    filename: f.filename, sha256: f.sha256, sizeBytes: f.sizeBytes,
  })));

  // Deterministic ids, always including orgId: calling /complete twice
  // with the same payload (a CLI retry) or with a payload that overlaps
  // an earlier one (a batch that re-sends already-ingested files) must
  // land on the SAME game/disk primary keys so onConflictDoNothing turns
  // the repeat write into a no-op instead of a duplicate row. orgId is
  // part of every derivation so two tenants uploading the identical disk
  // set still get their own separate game/disk rows — the dedupe lives
  // only on `blobs`, never on these per-tenant catalog rows.
  //
  // Accumulated and inserted in bulk rather than two round trips per game:
  // a 500-disk batch used to mean up to ~1,000 sequential Neon round trips
  // inside one function invocation, which is most of the time budget spent
  // on latency alone.
  const gameRows = new Map<string, typeof games.$inferInsert>();
  const diskRows = new Map<string, typeof disks.$inferInsert>();

  const gameIdOf = (g: (typeof grouped)[number]) =>
    stableId('game', orgId, g.sortTitle, g.year === null ? '' : String(g.year));

  // Disk sets (final review I1): a person-arranged set keeps its target's
  // ORIGINAL deterministic id, so a later upload that parses to the same
  // title/year would land in it at its parsed number -- a patched
  // Install3_1_4.adf becoming a second "disk 1". Ingest never touches a
  // human-arranged set: such an upload's disks go to a fresh one-disk title
  // beside it instead. The one exception is a disk whose deterministic id
  // already exists (a re-send of a disk already ingested, wherever it now
  // lives): that stays the no-op it always was, so a CLI retry does not
  // make a duplicate title.
  const candidateGameIds = [...new Set(grouped.map(gameIdOf))];
  const humanSets = new Set<string>();
  for (const part of chunk(candidateGameIds, INSERT_CHUNK)) {
    const rows = await db.select({ id: games.id }).from(games).where(and(
      inArray(games.id, part), eq(games.orgId, orgId), eq(games.diskOrderSource, 'human')));
    for (const r of rows) humanSets.add(r.id);
  }
  const alreadyThere = new Set<string>();
  const intoHumanSets = grouped.filter((g) => humanSets.has(gameIdOf(g)))
    .flatMap((g) => g.disks.map((d) => stableId('disk', gameIdOf(g), d.sha256)));
  for (const part of chunk(intoHumanSets, INSERT_CHUNK)) {
    const rows = await db.select({ id: disks.id }).from(disks).where(inArray(disks.id, part));
    for (const r of rows) alreadyThere.add(r.id);
  }

  // An already-there disk re-sent as an HFE still gets the flip the upsert
  // below would have given it -- as a plain UPDATE, which can never insert.
  const hfeFlips: { id: string; sha256: string }[] = [];
  // Every disk this call placed or found already there: the answer names the title each one is in.
  const placedDiskIds = new Set<string>();

  for (const g of grouped) {
    const parsedGameId = gameIdOf(g);
    const besideSet = humanSets.has(parsedGameId);
    for (const d of g.disks) {
      let gameId = parsedGameId;
      let diskNo = d.diskNo;
      if (besideSet) {
        const existing = stableId('disk', parsedGameId, d.sha256);
        if (alreadyThere.has(existing)) {
          if (hfeInfo.has(d.sha256)) hfeFlips.push({ id: existing, sha256: d.sha256 });
          placedDiskIds.add(existing);
          continue;
        }
        gameId = stableId('game', orgId, g.sortTitle, g.year === null ? '' : String(g.year), 'beside-set', d.sha256);
        diskNo = 1;
      }
      if (!gameRows.has(gameId)) {
        gameRows.set(gameId, {
          id: gameId, orgId, title: g.title, sortTitle: g.sortTitle,
          year: g.year, publisher: g.publisher, metadataSource: 'filename',
        });
      }
      const diskId = stableId('disk', gameId, d.sha256);
      placedDiskIds.add(diskId);
      if (!diskRows.has(diskId)) {
        // Decided by the bytes (did this sha256 pass HFE inspection in this
        // batch?), not by this row's filename: the same bytes can appear
        // under an .adf name elsewhere in the same batch (or in `disks.set`,
        // which keeps only the FIRST filename seen per diskId), and a
        // filename check would silently drop the HFE stamping in that case.
        const hfe = hfeInfo.get(d.sha256);
        const volumeName = (verdictFor.get(d.sha256) as Extract<Verdict, { ok: true }>).volumeName;
        diskRows.set(diskId, {
          id: diskId, gameId, orgId, diskNo, sha256: d.sha256,
          tosecName: d.filename, isBoot: d.isBoot, sizeBytes: d.sizeBytes,
          // Insert-only (onConflictDoNothing for an ADF): an existing row's label is never touched.
          ...(volumeName ? { label: volumeName } : {}),
          ...(hfe ? {
            imageFormat: 'hfe' as const, writeProtected: true,
            extractable: hfe.extractable, extractReason: hfe.extractReason,
            maxTrackBits: hfe.maxTrackBits,
          } : {}),
        });
      }
    }
  }

  for (const part of chunk([...gameRows.values()], INSERT_CHUNK)) {
    await db.insert(games).values(part).onConflictDoNothing();
  }
  // Strictly after the games inserts: disks.game_id has an FK onto games.id.
  //
  // Split by format: the disk id is stableId('disk', gameId, sha256), so the
  // same bytes first uploaded under a .adf name already have a row. A later
  // .hfe upload of them must turn that row into an HFE, not leave it an
  // unmountable "ADF".
  const allDiskRows = [...diskRows.values()];
  const adfRows = allDiskRows.filter((r) => r.imageFormat !== 'hfe');
  const hfeRows = allDiskRows.filter((r) => r.imageFormat === 'hfe');
  for (const part of chunk(adfRows, INSERT_CHUNK)) {
    await db.insert(disks).values(part).onConflictDoNothing();
  }
  for (const part of chunk(hfeRows, INSERT_CHUNK)) {
    await db.insert(disks).values(part).onConflictDoUpdate({
      target: disks.id,
      // Write-back can move disks.sha256 while keeping disks.id, so an
      // existing row at this id may by now hold different (ADF) bytes.
      // Guarded so this upsert only flips a row that still holds these
      // exact HFE bytes -- never one that write-back has since replaced.
      setWhere: sql`${disks.sha256} = excluded.sha256`,
      set: {
        imageFormat: 'hfe', writeProtected: true,
        extractable: sql`excluded.extractable`, extractReason: sql`excluded.extract_reason`,
        maxTrackBits: sql`excluded.max_track_bits`,
      },
    });
  }

  for (const f of hfeFlips) {
    const hfe = hfeInfo.get(f.sha256)!;
    await db.update(disks).set({
      imageFormat: 'hfe', writeProtected: true,
      extractable: hfe.extractable, extractReason: hfe.extractReason, maxTrackBits: hfe.maxTrackBits,
    }).where(and(eq(disks.id, f.id), eq(disks.sha256, f.sha256)));
  }

  // Disk sets spec P4: a disk already moved into a set keeps its id
  // (stableId of its ORIGINAL game), so re-uploading it re-inserts that
  // original game with no disks. Remove any game this call inserted that
  // ended up with none.
  const insertedGameIds = [...gameRows.keys()];
  if (insertedGameIds.length > 0) {
    await db.delete(games).where(and(
      inArray(games.id, insertedGameIds), eq(games.orgId, orgId),
      sql`not exists (select 1 from disks d where d.game_id = ${games.id})`,
    ));
  }

  // applyMatch rewrites the games/disks rows that exist when it runs, so a blob
  // matched before these disks existed would never reach them. Clearing the
  // verdict puts these hashes back in front of the sweeper, which re-applies the
  // identity to the rows just created. Only hashes that were already decided are
  // touched; a brand-new blob has a null cursor already.
  const decided = [...new Set(landed.map((f) => f.sha256))];
  if (decided.length > 0) {
    await db.update(blobs).set({
      matchCheckedAt: null, matchState: null, tosecEntryId: null,
    }).where(and(inArray(blobs.sha256, decided), isNotNull(blobs.matchCheckedAt)));
  }

  // Identify and enrich what just landed, WITHOUT making the uploader wait for
  // it. Until now the only thing that ever ran the sweeper was a cron at 03:00
  // UTC, so somebody who uploaded sixty disks at lunchtime looked at sixty
  // untitled files until the next morning. For a library other people are
  // meant to be able to use, that is the whole experience.
  //
  // after() rather than a bare un-awaited promise: on a serverless platform
  // the function can be frozen the moment the response is returned, which is
  // precisely when a fire-and-forget sweep would be killed. after() is the
  // documented way to keep work alive past the response.
  //
  // A SHORT budget, not the cron's 240 s. This is the "make the new disks
  // appear" pass, and the nightly run remains the one that finishes long jobs
  // -- every phase is stamped and resumable, so stopping early costs nothing
  // but the next run's time.
  //
  // Overlap with the cron, or with another upload, is left possible on
  // purpose. Every write here is idempotent and stamped, and the one thing
  // that genuinely must not double up -- requests to openretro.org -- is
  // bounded by a rolling-hour budget that every run re-reads before fetching,
  // so concurrency costs a little duplicated local work and nothing external.
  after(async () => {
    try {
      await sweep(45_000);
    } catch (err) {
      // Never let a sweep failure reach the uploader: their disks ARE stored,
      // and the nightly run will identify them. Logged, not surfaced.
      console.error('ingest: post-upload sweep failed', err);
    }
  });

  // Read back, not taken from the parse: a title edited since the first upload,
  // or a disk that lives in a person-arranged set, is named as it is now.
  const titles: Record<string, { gameId: string; title: string }> = {};
  for (const part of chunk([...placedDiskIds], INSERT_CHUNK)) {
    const rows = await db.select({ sha256: disks.sha256, gameId: disks.gameId, title: games.title })
      .from(disks).innerJoin(games, eq(games.id, disks.gameId))
      .where(and(inArray(disks.id, part), eq(disks.orgId, orgId)));
    for (const r of rows) titles[r.sha256] = { gameId: r.gameId, title: r.title };
  }

  return Response.json({
    created: grouped.length,
    disks: groupable.length,
    rejected,
    rejectedReasons,
    skippedTitle,
    titles,
    notices: Object.fromEntries([...hfeInfo].map(([s, r]) => [s, r.notices])),
  });
}
