import { z } from 'zod';
import { inArray } from 'drizzle-orm';
import { getDb } from '@/db';
import { blobs } from '@/db/schema/catalog';
import { requireOrg } from '@/lib/session';
import { ROM_AS_DISK_WORDS, romShasNotOwned } from '@/lib/rom/guard';
import { checkBody, splitKnownMissing } from '@/lib/ingest';

// One indexed IN (...) lookup over at most MAX_BATCH (500) hashes. Declared
// alongside the other ingest routes so none of them silently inherits a
// platform default that differs from the rest of the flow.
export const maxDuration = 60;

export async function POST(request: Request) {
  const { orgId } = await requireOrg();

  const parsed = checkBody.safeParse(await request.json());
  if (!parsed.success) {
    return Response.json({ error: z.flattenError(parsed.error) }, { status: 400 });
  }

  const { hashes } = parsed.data;
  const rows = await getDb()
    .select({ sha256: blobs.sha256 })
    .from(blobs)
    .where(inArray(blobs.sha256, hashes));

  // A ROM's sha is never "known" to an org without it: the client would skip the upload believing the server has the
  // file, and /complete refuses it. Reported missing, with the reason beside it.
  const romRefused = await romShasNotOwned(orgId, hashes);
  const known = new Set(rows.map((r) => r.sha256).filter((s) => !romRefused.has(s)));
  return Response.json({
    ...splitKnownMissing(hashes, known),
    refused: Object.fromEntries([...romRefused].map((s) => [s, ROM_AS_DISK_WORDS])),
  });
}
