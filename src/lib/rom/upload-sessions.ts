// A ROM copied back from the Amiga in parts (POST /api/device/rom-upload?offset=&total=&sha256=): the staging rules and
// their sweep. Server only.
import { lt, sql } from 'drizzle-orm';
import type { Db } from '@/db';
import { romUploadParts, romUploadSessions } from '@/db/schema/roms';
import { WROM_HEADER } from './wrom';

/** A session not committed within this is dropped (every part sweeps, and the daily transfers cron). */
export const ROM_UPLOAD_SESSION_TTL_MS = 24 * 60 * 60 * 1000;
/** The largest container a board copies back: a 512 KB ROM in its WROM header. A session's total is at most this. */
export const ROM_UPLOAD_TOTAL_MAX = WROM_HEADER + 524288;
/** Uncommitted sessions a board may hold; opening one more drops its oldest (a board copies one ROM at a time). */
export const ROM_UPLOAD_OPEN_MAX = 2;
/** Bytes a board may have staged across its sessions (two whole containers fit). */
export const ROM_UPLOAD_STAGED_MAX = 1_200_000;

/** Expired sessions and their parts go, and any part whose session is gone. Cheap: both tables hold only uploads under way. */
export async function expireRomUploads(db: Db, now = new Date()): Promise<{ sessions: number; parts: number }> {
  const cutoff = new Date(now.getTime() - ROM_UPLOAD_SESSION_TTL_MS);
  const sessions = await db.delete(romUploadSessions).where(lt(romUploadSessions.createdAt, cutoff))
    .returning({ d: romUploadSessions.deviceId });
  const parts = await db.delete(romUploadParts)
    .where(sql`(${romUploadParts.deviceId}, ${romUploadParts.sha256}) not in (select device_id, sha256 from rom_upload_sessions)`)
    .returning({ d: romUploadParts.deviceId });
  return { sessions: sessions.length, parts: parts.length };
}
