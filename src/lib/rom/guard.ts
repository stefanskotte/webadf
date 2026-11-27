// Disk ingest lets an org register a sha256 the blob store already holds without sending the bytes. Kickstart sha256s
// are public, so for a sha that a ROM row names (any org) that shortcut would hand the ROM to whoever asks. SERVER ONLY.
import { and, eq, inArray } from 'drizzle-orm';
import { getDb } from '@/db';
import { entitlements } from '@/db/schema/catalog';
import { roms } from '@/db/schema/roms';

export const ROM_AS_DISK_WORDS = 'This is a Kickstart ROM: add it under ROM:';

/** Of `shas`, those a roms row (any org) names and `orgId` has no entitlement for: never grantable through disk ingest. */
export async function romShasNotOwned(orgId: string, shas: string[]): Promise<Set<string>> {
  if (shas.length === 0) return new Set();
  const db = getDb();
  const named = await db.selectDistinct({ sha256: roms.sha256 }).from(roms).where(inArray(roms.sha256, shas));
  if (named.length === 0) return new Set();
  const have = await db.select({ sha256: entitlements.sha256 }).from(entitlements)
    .where(and(eq(entitlements.orgId, orgId), inArray(entitlements.sha256, named.map((r) => r.sha256))));
  const owned = new Set(have.map((r) => r.sha256));
  return new Set(named.map((r) => r.sha256).filter((s) => !owned.has(s)));
}
