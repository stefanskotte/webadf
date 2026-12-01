import { inArray, isNotNull, ne } from 'drizzle-orm';
import { getDb } from '@/db';
import { blobs, disks, entitlements, games } from '@/db/schema/catalog';
import { devices } from '@/db/schema/devices';
import { diskVersions, diskWriteSessions } from '@/db/schema/disk-history';
import { transfers } from '@/db/schema/transfers';
import { amigaUploads } from '@/db/schema/amiga-uploads';
import { roms } from '@/db/schema/roms';
import { coverStore, diskStore } from '@/lib/storage';
import { planBlobGc, planCoverGc, withoutReferenced } from '@/lib/blob-gc';
import { ALWAYS_REFERENCED_BLOBS } from '@/lib/paulanet-disk';

/** A week: the job runs weekly, so anything it deletes was garbage for at least one full cycle. */
export const BLOB_GC_GRACE_MS = 7 * 24 * 60 * 60 * 1000;

export interface BlobGcResult {
  dryRun: boolean;
  storedObjects: number;
  rows: number;
  objects: number;
  /** Object deletions that failed (the row, if any, is then kept for the next run). */
  failed: number;
  refused: string | null;
  /** The cover/ pass (a title's own images): listed, deleted, and its own brake. */
  storedCovers: number;
  covers: number;
  coversRefused: string | null;
}

type Db = ReturnType<typeof getDb>;

/** Every blobs row and every digest some table names (the reference sources of the GC). */
async function readReferences(db: Db): Promise<{ rows: { sha256: string; createdAt: Date }[]; referenced: Set<string> }> {
  const [rows, diskRefs, entRefs, histBlob, histImage, devRefs, sessionRefs, derived, sendRefs, uploadRefs, romRefs] = await Promise.all([
    db.select({ sha256: blobs.sha256, createdAt: blobs.createdAt }).from(blobs),
    db.selectDistinct({ s: disks.sha256 }).from(disks),
    db.selectDistinct({ s: entitlements.sha256 }).from(entitlements),
    db.selectDistinct({ s: diskVersions.blobSha256 }).from(diskVersions),
    db.selectDistinct({ s: diskVersions.imageSha256 }).from(diskVersions),
    // quick_boot_sha256 (spec 2026-12-01): a board may still have to fetch its quick boot disk -- a pinned, possibly old,
    // version no disk row names once the disk moves on. quick_boot_boot_sha256: the slot's sha DF0 was loaded with at
    // this power-on (the read-only lock names it; desired usually does too, but the rule is every column that names one).
    db.select({ m: devices.mountedSha256, d: devices.desiredSha256, p: devices.preloadSha256, q: devices.quickBootSha256,
      b: devices.quickBootBootSha256 }).from(devices),
    db.selectDistinct({ s: diskWriteSessions.baseSha256 }).from(diskWriteSessions),
    db.selectDistinct({ s: blobs.derivedFromSha256 }).from(blobs),
    // Files queued for an Amiga (PaulaNET Phase 4): kept while a transfers row names them; the daily transfers cron
    // deletes finished rows after 7 days, and the next GC after that collects the bytes.
    db.selectDistinct({ s: transfers.blobSha256 }).from(transfers),
    // Files an Amiga sent up (spec 2026-10-18 §4): kept while the row is not deleted; the daily cron drops rows past
    // their 30 days, and the next GC after that collects the bytes.
    db.selectDistinct({ s: amigaUploads.blobSha256 }).from(amigaUploads).where(ne(amigaUploads.status, 'deleted')),
    // ROM library rows (hard-deleted with the ROM, so every row is live); roms.sha256 has an FK to blobs.
    db.selectDistinct({ s: roms.sha256 }).from(roms),
  ]);
  const referenced = new Set<string>();
  for (const list of [diskRefs, entRefs, histBlob, histImage, sessionRefs, derived, sendRefs, uploadRefs, romRefs]) {
    for (const r of list) if (r.s) referenced.add(r.s);
  }
  for (const d of devRefs) for (const s of [d.m, d.d, d.p, d.q, d.b]) if (s) referenced.add(s);
  for (const s of ALWAYS_REFERENCED_BLOBS) referenced.add(s);   // fixed images no row names (PaulaNET disk)
  return { rows, referenced };
}

/**
 * The weekly blob GC (cron: /api/cron/blob-gc). Reads every reference in the
 * database and every object in the store, asks planBlobGc what may go, and
 * deletes it -- bytes first, then the row, the order the e2e teardown uses: a
 * missing object under a surviving row is visible to the sweeper; a deleted row
 * over a surviving object is a leak nothing can ever find again.
 *
 * The reference lists are read BEFORE the store is listed, so an object
 * uploaded mid-run is younger than the grace period and therefore kept.
 */
export async function runBlobGc({ dryRun }: { dryRun: boolean }): Promise<BlobGcResult> {
  const db = getDb();
  const now = new Date();
  const { rows, referenced } = await readReferences(db);

  // Covers: a separate namespace (cover/), a separate reference (games), and a
  // separate plan, so a brake on one pass never stops the other. Referenced
  // digests are read before the listing, like the adf/ pass.
  const coverRefs = await db.selectDistinct({ s: games.coverOverrideSha256 })
    .from(games).where(isNotNull(games.coverOverrideSha256));

  const objects = await diskStore.listAll();
  const coverObjects = await coverStore.listAll();
  const plan = planBlobGc({ rows, objects, referenced, now, graceMs: BLOB_GC_GRACE_MS });
  const coverPlan = planCoverGc({
    objects: coverObjects, referenced: coverRefs.flatMap((r) => (r.s ? [r.s] : [])),
    now, graceMs: BLOB_GC_GRACE_MS,
  });
  const result: BlobGcResult = {
    dryRun, storedObjects: objects.length, rows: plan.rows.length, objects: plan.objects.length,
    failed: 0, refused: plan.refused,
    storedCovers: coverObjects.length, covers: coverPlan.objects.length, coversRefused: coverPlan.refused,
  };
  if (dryRun) return result;

  // Last look: a person may have re-chosen exactly these bytes since the
  // reference read. Re-select the planned digests and spare any now named.
  // If that look fails, delete no cover, and let the disk pass run as before.
  let coverDeletes = coverPlan.objects;
  if (coverDeletes.length > 0) {
    try {
      const named = await db.selectDistinct({ s: games.coverOverrideSha256 })
        .from(games).where(inArray(games.coverOverrideSha256, coverDeletes));
      coverDeletes = withoutReferenced(coverDeletes, named.flatMap((r) => (r.s ? [r.s] : [])));
    } catch {
      coverDeletes = [];
      result.coversRefused = 'the last reference re-check failed -- no cover deleted';
    }
  }
  let coversRemoved = 0;
  for (const sha256 of coverDeletes) {
    try { await coverStore.remove(sha256); coversRemoved++; } catch { result.failed++; }
  }
  result.covers = coversRemoved;
  if (plan.refused) return result;

  // Last look (the same sources again): storeSendBytes skips the put when the object exists, so a close or a send
  // that landed after the first read re-uses an object whose uploadedAt is old, and names it now. Spare those.
  const fresh = (await readReferences(db)).referenced;
  plan.rows = plan.rows.filter((sha) => !fresh.has(sha));
  plan.objects = plan.objects.filter((sha) => !fresh.has(sha));

  const stored = new Set(objects.map((o) => o.sha256));
  const rowsRemoved: string[] = [];
  for (const sha256 of plan.rows) {
    try {
      if (stored.has(sha256)) await diskStore.remove(sha256);
      rowsRemoved.push(sha256);
    } catch {
      result.failed++;
    }
  }
  for (let i = 0; i < rowsRemoved.length; i += 500) {
    await db.delete(blobs).where(inArray(blobs.sha256, rowsRemoved.slice(i, i + 500)));
  }
  let objectsRemoved = 0;
  for (const sha256 of plan.objects) {
    try { await diskStore.remove(sha256); objectsRemoved++; } catch { result.failed++; }
  }
  result.rows = rowsRemoved.length;
  result.objects = objectsRemoved;
  return result;
}
