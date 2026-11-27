// Server side of the ROM library: register an uploaded canonical image, list, rename, delete. (Imports @/db: never
// from a client component.) The bytes live in diskStore with blobs + entitlements rows, exactly as disks do.
import { and, desc, eq } from 'drizzle-orm';
import { getDb } from '@/db';
import { blobs, disks, entitlements } from '@/db/schema/catalog';
import { roms } from '@/db/schema/roms';
import { diskStore } from '@/lib/storage';
import { stableId } from '@/lib/ingest';
import { verify } from '@/lib/ingest-complete';
import { crc32, recogniseRom } from './recognise';
import type { RomRow } from './types';

export const ROM_SIZES = [262144, 524288];

export type RomRegisterErrorCode = 'size_not_rom' | 'not-stored' | 'size-mismatch' | 'digest-mismatch';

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
    bus: r.bus as RomRow['bus'], crc32: r.crc32, sha256: r.sha256, createdAt: r.createdAt.toISOString(),
  };
}

function defaultName(sourceName: string): string {
  const base = (sourceName.split(/[\\/]/).pop() ?? sourceName).replace(/\.[A-Za-z0-9]{1,4}$/, '').trim();
  return (base || 'ROM').slice(0, 64);
}

export async function registerRom(
  orgId: string, userId: string | null, f: { sha256: string; size: number; sourceName: string },
): Promise<{ rom: RomRow; existed: boolean }> {
  if (!ROM_SIZES.includes(f.size)) throw new RomRegisterError('size_not_rom');
  const db = getDb();

  const [known] = await db.select({ sha256: blobs.sha256 }).from(blobs).where(eq(blobs.sha256, f.sha256));
  const v = await verify(f.sha256, f.size, !!known, true);
  if (!v.ok) throw new RomRegisterError(v.reason === 'hfe-refused' ? 'not-stored' : v.reason);
  if (!ROM_SIZES.includes(v.sizeBytes)) throw new RomRegisterError('size_not_rom');

  const bytes = v.bytes ?? await diskStore.read(f.sha256);
  const info = recogniseRom(bytes);

  await db.insert(blobs).values({
    sha256: f.sha256,
    sizeBytes: v.sizeBytes,
    gzipSizeBytes: v.gzipSizeBytes,
    storageKey: diskStore.storageKey(f.sha256),
    crc32: v.hashes?.crc32 ?? null,
    md5: v.hashes?.md5 ?? null,
    sha1: v.hashes?.sha1 ?? null,
    hashedAt: v.hashes ? new Date() : null,
  }).onConflictDoNothing();
  await db.insert(entitlements)
    .values({ orgId, sha256: f.sha256, sourceFilename: f.sourceName })
    .onConflictDoNothing();

  const live = and(eq(roms.orgId, orgId), eq(roms.sha256, f.sha256));
  const [have] = await db.select().from(roms).where(live);
  if (have) return { rom: toRow(have), existed: true };

  const inserted = await db.insert(roms).values({
    id: stableId('rom', orgId, f.sha256, crypto.randomUUID()),
    orgId,
    sha256: f.sha256,
    name: info.name ?? defaultName(f.sourceName),
    detectedName: info.name,
    kind: info.kind,
    ver: info.ver,
    rev: info.rev,
    size: bytes.length,
    bus: info.bus,
    crc32: crc32(bytes),
    sourceName: f.sourceName,
    createdBy: userId,
  }).onConflictDoNothing().returning();
  if (inserted[0]) return { rom: toRow(inserted[0]), existed: false };
  // Lost a race with a concurrent registration of the same image.
  const [won] = await db.select().from(roms).where(live);
  return { rom: toRow(won), existed: true };
}

export async function listRoms(orgId: string): Promise<RomRow[]> {
  const rows = await getDb().select().from(roms)
    .where(eq(roms.orgId, orgId))
    .orderBy(desc(roms.createdAt));
  return rows.map(toRow);
}

export async function renameRom(orgId: string, id: string, name: string): Promise<RomRow | null> {
  const n = name.trim();
  if (n.length < 1 || n.length > 64) return null;
  const [r] = await getDb().update(roms).set({ name: n })
    .where(and(eq(roms.id, id), eq(roms.orgId, orgId))).returning();
  return r ? toRow(r) : null;
}

export async function deleteRom(orgId: string, id: string): Promise<boolean> {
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
  return true;
}
