import { and, eq, or, inArray } from 'drizzle-orm';
import { getDb } from '@/db';
import { disks } from '@/db/schema/catalog';
import { diskVersions } from '@/db/schema/disk-history';

/**
 * The format rows behind a digest the image route serves, in this org: the disks naming it now, and the disks whose
 * history has it as an earlier version (a quick boot disk pinned at an old version, spec 2026-12-01). Which conversion
 * the bytes need is a property of the disk row, never of the bytes' size (spec D2); a disk keeps its format across
 * versions.
 */
export async function imageFormatsFor(orgId: string, sha256: string): Promise<{ imageFormat: string; sizeBytes: number }[]> {
  const db = getDb();
  const earlier = db.select({ id: diskVersions.diskId }).from(diskVersions)
    .where(and(eq(diskVersions.orgId, orgId), eq(diskVersions.imageSha256, sha256)));
  return db
    .select({ imageFormat: disks.imageFormat, sizeBytes: disks.sizeBytes })
    .from(disks)
    .where(and(eq(disks.orgId, orgId), or(eq(disks.sha256, sha256), inArray(disks.id, earlier))));
}
