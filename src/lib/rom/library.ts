// Server side of the ROM library: add a ROM from its bytes, list, rename, delete. (Imports @/db: never from a client
// component.) The bytes live in diskStore with blobs + entitlements rows, exactly as disks do. A ROM is only ever added
// from bytes the caller sent: they are normalised HERE (whatever the browser did) and stored under the canonical
// image's sha256, so an organisation can never claim another's ROM by naming its hash (spec anti-goal: ROM files
// leaking between organisations).
import { gzipSync } from 'node:zlib';
import { and, desc, eq } from 'drizzle-orm';
import { getDb } from '@/db';
import { blobs, disks, entitlements } from '@/db/schema/catalog';
import { roms } from '@/db/schema/roms';
import { contentHashes } from '@/lib/content-hashes';
import { storeSendBytes } from '@/lib/send-http';
import { diskStore } from '@/lib/storage';
import { stableId } from '@/lib/ingest';
import { normaliseRom, type RomInput } from './layout';
import { KNOWN_ROMS } from './known-roms';
import { recogniseRom } from './recognise';
import type { RomRow } from './types';

export const ROM_SIZES = [262144, 524288];

export type RomRegisterErrorCode = 'size_not_rom' | 'blob_unavailable';

export class RomRegisterError extends Error {
  constructor(readonly code: RomRegisterErrorCode) {
    super(code);
    this.name = 'RomRegisterError';
  }
}

type Row = typeof roms.$inferSelect;

function toRow(r: Row): RomRow {
  return {
    id: r.id, name: r.name, detectedName: r.detectedName,
    kind: r.kind as RomRow['kind'], ver: r.ver, rev: r.rev, size: r.size,
    bus: r.bus as RomRow['bus'], busConfirmed: r.busConfirmed, crc32: r.crc32, sha256: r.sha256, createdAt: r.createdAt.toISOString(),
  };
}

/**
 * The library changed: every ROM board of the org that can take jobs gets its boot menu again (menu.ts; its library
 * items and names come from here). Imported lazily: menu.ts reads the library through this module. Never throws.
 * registerRom/renameRom/deleteRom call it themselves unless told `notify: false` (a caller doing several in one
 * operation, the ROM: driver, calls it once at the end instead).
 */
export async function libraryChanged(orgId: string): Promise<void> {
  try {
    const { resendMenusAfterLibraryChange } = await import('./menu');
    await resendMenusAfterLibraryChange(orgId);
  } catch { /* the change stands */ }
}

function defaultName(sourceName: string): string {
  const base = (sourceName.split(/[\\/]/).pop() ?? sourceName).replace(/\.[A-Za-z0-9]{1,4}$/, '').trim();
  return (base || 'ROM').slice(0, 64);
}

/**
 * Add a ROM to the org's library from its file(s): one image in any layout, or the two files of a split pair.
 * Normalised to the canonical image (RomLayoutError when that fails: a single file that is no Kickstart in any layout
 * is refused unless `lenient`, which only the board's copy-back sets -- the board already runs it), stored by its
 * sha256, then blobs + entitlement + roms. `existed`: the org had it already.
 *
 * Its bus: an official Kickstart's (KNOWN_ROMS), confirmed; a copy back from a board (`boardBus`, the board runs it),
 * that board's, confirmed -- also for a row the org had unconfirmed; otherwise only a suggestion (busFromName, else 16),
 * unconfirmed, until the user says which Amiga it is for (setRomBus).
 */
export async function registerRom(
  orgId: string, userId: string | null,
  f: { files: RomInput[]; sourceName: string; lenient?: boolean; notify?: boolean; boardBus?: 16 | 32 },
): Promise<{ rom: RomRow; existed: boolean; warnings: string[] }> {
  const { image, warnings } = normaliseRom(f.files, { strict: !f.lenient });
  if (!ROM_SIZES.includes(image.length)) throw new RomRegisterError('size_not_rom');
  const db = getDb();

  let sha256: string;
  try {
    // Content-addressed: bytes already at the key are kept only when they hash right; otherwise overwritten.
    sha256 = await storeSendBytes(image);
  } catch {
    throw new RomRegisterError('blob_unavailable');
  }
  const info = recogniseRom(image, f.sourceName);
  const h = contentHashes(image);

  await db.insert(blobs).values({
    sha256,
    sizeBytes: image.length,
    gzipSizeBytes: gzipSync(image).byteLength,
    storageKey: diskStore.storageKey(sha256),
    crc32: h.crc32,
    md5: h.md5,
    sha1: h.sha1,
    hashedAt: new Date(),
  }).onConflictDoNothing();
  await db.insert(entitlements)
    .values({ orgId, sha256, sourceFilename: f.sourceName })
    .onConflictDoNothing();

  const mine = and(eq(roms.orgId, orgId), eq(roms.sha256, sha256));
  // Certain: the official list first (it names the machine), then the board the image came back from.
  const confirmedBus: 16 | 32 | null = info.busKnown ? info.bus : f.boardBus ?? null;
  const [have] = await db.select().from(roms).where(mine);
  if (have) {
    if (!have.busConfirmed && confirmedBus !== null) {
      const [now] = await db.update(roms).set({ bus: confirmedBus, busConfirmed: true })
        .where(and(mine, eq(roms.busConfirmed, false))).returning();
      if (now) {
        if (f.notify !== false) await libraryChanged(orgId);
        return { rom: toRow(now), existed: true, warnings };
      }
      const [again] = await db.select().from(roms).where(mine);
      return { rom: toRow(again ?? have), existed: true, warnings };
    }
    return { rom: toRow(have), existed: true, warnings };
  }

  const inserted = await db.insert(roms).values({
    id: stableId('rom', orgId, sha256, crypto.randomUUID()),
    orgId,
    sha256,
    name: info.name ?? defaultName(f.sourceName),
    detectedName: info.name,
    kind: info.kind,
    ver: info.ver,
    rev: info.rev,
    size: image.length,
    bus: confirmedBus ?? info.bus,
    busConfirmed: confirmedBus !== null,
    crc32: h.crc32,
    sourceName: f.sourceName,
    createdBy: userId,
  }).onConflictDoNothing().returning();
  if (inserted[0]) {
    if (f.notify !== false) await libraryChanged(orgId);
    return { rom: toRow(inserted[0]), existed: false, warnings };
  }
  // Lost a race with a concurrent registration of the same image.
  const [won] = await db.select().from(roms).where(mine);
  return { rom: toRow(won), existed: true, warnings };
}

export async function listRoms(orgId: string): Promise<RomRow[]> {
  const rows = await getDb().select().from(roms)
    .where(eq(roms.orgId, orgId))
    .orderBy(desc(roms.createdAt));
  return rows.map(toRow);
}

export type LibraryOpts = { notify?: boolean };

export async function renameRom(orgId: string, id: string, name: string, opts: LibraryOpts = {}): Promise<RomRow | null> {
  const n = name.trim();
  if (n.length < 1 || n.length > 64) return null;
  const [r] = await getDb().update(roms).set({ name: n })
    .where(and(eq(roms.id, id), eq(roms.orgId, orgId))).returning();
  if (!r) return null;
  if (opts.notify !== false) await libraryChanged(orgId);
  return toRow(r);
}

/**
 * The user says which Amiga a ROM is for: its bus, now certain (16 or 32). Org-scoped; null when the org has no such
 * ROM ('not_found'). One the user confirmed can be set to the other bus (they know their ROM); an official Kickstart's
 * bus is the list's and is never changed ('bus_known'). The boards' menus follow.
 */
export async function setRomBus(
  orgId: string, id: string, bus: 16 | 32, opts: LibraryOpts = {},
): Promise<{ ok: true; rom: RomRow } | { ok: false; reason: 'not_found' | 'bus_known' }> {
  if (bus !== 16 && bus !== 32) return { ok: false, reason: 'not_found' };
  const db = getDb();
  const mine = and(eq(roms.id, id), eq(roms.orgId, orgId));
  const [cur] = await db.select({ crc32: roms.crc32 }).from(roms).where(mine);
  if (!cur) return { ok: false, reason: 'not_found' };
  const known = KNOWN_ROMS[cur.crc32];
  if (known && known.bus !== bus) return { ok: false, reason: 'bus_known' };
  const [r] = await db.update(roms).set({ bus, busConfirmed: true }).where(mine).returning();
  if (!r) return { ok: false, reason: 'not_found' };
  if (opts.notify !== false) await libraryChanged(orgId);
  return { ok: true, rom: toRow(r) };
}

export async function deleteRom(orgId: string, id: string, opts: LibraryOpts = {}): Promise<boolean> {
  const db = getDb();
  // A hard delete: the blob GC must be able to remove the blobs row (roms.sha256 has an FK to it).
  const [r] = await db.delete(roms).where(and(eq(roms.id, id), eq(roms.orgId, orgId))).returning();
  if (!r) return false;
  // The entitlement goes once nothing else of this org names the sha (another ROM row, or a disk), so the GC can collect it.
  const [otherRom] = await db.select({ id: roms.id }).from(roms)
    .where(and(eq(roms.orgId, orgId), eq(roms.sha256, r.sha256))).limit(1);
  const [disk] = await db.select({ id: disks.id }).from(disks)
    .where(and(eq(disks.orgId, orgId), eq(disks.sha256, r.sha256))).limit(1);
  if (!otherRom && !disk) {
    await db.delete(entitlements).where(and(eq(entitlements.orgId, orgId), eq(entitlements.sha256, r.sha256)));
  }
  if (opts.notify !== false) await libraryChanged(orgId);
  return true;
}
