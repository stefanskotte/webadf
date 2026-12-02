import { getDb } from '@/db';
import { expireTransfers } from '@/lib/transfers';
import { expireUploads } from '@/lib/amiga-uploads';
import { expireRomUploads } from '@/lib/rom/upload-sessions';

/**
 * Daily (vercel.ts; the self-host scheduler runs the same list): files waiting for an Amiga longer than 24 h are
 * marked expired, and rows finished more than 7 days ago are deleted (PaulaNET Phase 4, spec 2026-10-16 §4). Uploads
 * from the Amiga (spec 2026-10-18 §4): a partial upload older than 24 h fails and drops its chunks; a stored file
 * past its 30 days goes. A ROM copied back in parts (POST /api/device/rom-upload) and never finished: past its 24 h, its
 * session and parts go (each part sweeps too; this catches a board that stopped sending). Guarded like every cron: the shared CRON_SECRET, failing CLOSED when unset.
 */
export async function GET(request: Request) {
  const authHeader = request.headers.get('authorization');
  const cronSecret = process.env.CRON_SECRET;
  if (!cronSecret || authHeader !== `Bearer ${cronSecret}`) {
    return new Response('Unauthorized', { status: 401 });
  }
  const db = getDb();
  const result = await expireTransfers(db);
  const up = await expireUploads(db);
  const rom = await expireRomUploads(db);
  console.log(`transfers: expired ${result.expired}, deleted ${result.deleted}; uploads: failed ${up.failed}, deleted ${up.deleted}; rom uploads: ${rom.sessions} sessions, ${rom.parts} parts`);
  return Response.json({ ...result, uploadsFailed: up.failed, uploadsDeleted: up.deleted, romUploadSessionsDeleted: rom.sessions, romUploadPartsDeleted: rom.parts });
}
