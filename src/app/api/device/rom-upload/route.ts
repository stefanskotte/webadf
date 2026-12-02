import { and, asc, desc, eq, isNull, lt, ne, not, sql } from 'drizzle-orm';
import { createHash } from 'node:crypto';
import { getDb } from '@/db';
import { devices } from '@/db/schema/devices';
import { romJobs, romUploadParts, romUploadSessions } from '@/db/schema/roms';
import { requireDevice, deviceAuthResponse } from '@/lib/device-auth';
import { decodeWrom } from '@/lib/rom/wrom';
import { registerRom, RomRegisterError } from '@/lib/rom/library';
import { RomLayoutError } from '@/lib/rom/layout';
import { readCapped, ROM_BODY_MAX } from '@/lib/rom/read-capped';
import { hasRom } from '@/lib/device-kind';
import { expireRomUploads, ROM_UPLOAD_OPEN_MAX, ROM_UPLOAD_STAGED_MAX, ROM_UPLOAD_TOTAL_MAX } from '@/lib/rom/upload-sessions';

const MAX_BODY = ROM_BODY_MAX;
/** A part's most (the board sends 32 KB). */
const ROM_UPLOAD_PART_MAX = 64 * 1024;

type Dev = { kind: string; name: string; romState: { bus?: number } | null };
type DeviceRef = { deviceId: string; orgId: string };

// The container's registration (a whole body, or the parts put together): the ROM into the library, the newest fetch
// job still waiting on this board told its id.
async function registerContainer(device: DeviceRef, dev: Dev, body: Uint8Array):
  Promise<{ ok: true; romId: string; existed: boolean } | { ok: false; res: Response }> {
  const db = getDb();
  let payload: Uint8Array;
  try {
    payload = decodeWrom(body).payload;
  } catch (e) {
    return { ok: false, res: Response.json({ error: 'bad_container', detail: (e as Error).message }, { status: 400 }) };
  }

  if (payload.length !== 262144 && payload.length !== 524288) {
    return { ok: false, res: Response.json({ error: 'size_not_rom' }, { status: 400 }) };
  }

  let out;
  try {
    // Normalised like every ROM into the library (lenient: the board already runs this image, Kickstart or not). The
    // board's bus is only a suggestion (its images are no proof of their bus): the user confirms it in ROM:.
    const boardBus = dev.romState?.bus === 16 || dev.romState?.bus === 32 ? dev.romState.bus : undefined;
    out = await registerRom(device.orgId, null, {
      files: [{ name: `From ${dev.name}`, bytes: payload }], sourceName: `From ${dev.name}`, lenient: true, boardBus,
    });
  } catch (e) {
    if (e instanceof RomLayoutError) return { ok: false, res: Response.json({ error: 'not_a_rom', detail: e.message }, { status: 400 }) };
    if (e instanceof RomRegisterError) {
      return { ok: false, res: Response.json({ error: e.code }, { status: e.code === 'blob_unavailable' ? 503 : 400 }) };
    }
    throw e;
  }

  // The newest fetch job still waiting on this board gets the ROM id; the board's status report then settles it.
  const [job] = await db.select({ id: romJobs.id }).from(romJobs)
    .where(and(eq(romJobs.deviceId, device.deviceId), eq(romJobs.kind, 'fetch'), eq(romJobs.state, 'sent')))
    .orderBy(desc(romJobs.seq)).limit(1);
  if (job) {
    await db.update(romJobs)
      .set({ result: sql`coalesce(${romJobs.result}, '{}'::jsonb) || ${JSON.stringify({ romId: out.rom.id })}::jsonb` })
      .where(eq(romJobs.id, job.id));
  }
  return { ok: true, romId: out.rom.id, existed: out.existed };
}

const int = (v: string | null) => (v !== null && /^\d{1,9}$/.test(v) ? Number(v) : NaN);

// A part of a container (?offset=&total=&sha256=): staged; the one that ends it commits the whole. Idempotent per offset
// (the same offset again replaces it); a part arriving after the commit gets the commit's answer (a retry of the last
// part, its answer lost). Offset 0 of a committed container starts it over (the same ROM copied back again).
// Bounded per board: a total of at most one WROM container, at most ROM_UPLOAD_OPEN_MAX sessions open (opening one more
// drops the oldest), at most ROM_UPLOAD_STAGED_MAX bytes staged; expired sessions are swept at every part.
async function postPart(request: Request, device: DeviceRef, dev: Dev, q: URLSearchParams): Promise<Response> {
  const offset = int(q.get('offset')), total = int(q.get('total'));
  const sha256 = q.get('sha256') ?? '';
  if (!Number.isFinite(offset) || !Number.isFinite(total) || total < 1 || total > ROM_UPLOAD_TOTAL_MAX || !/^[0-9a-f]{64}$/.test(sha256)) {
    return Response.json({ error: 'bad_part' }, { status: 400 });
  }
  const read = await readCapped(request, ROM_UPLOAD_PART_MAX);
  if (!read.ok) return read.res;
  const data = read.bytes;
  if (data.length === 0 || offset + data.length > total) return Response.json({ error: 'bad_part' }, { status: 400 });

  const db = getDb();
  await expireRomUploads(db);
  const key = and(eq(romUploadSessions.deviceId, device.deviceId), eq(romUploadSessions.sha256, sha256));
  const partsKey = and(eq(romUploadParts.deviceId, device.deviceId), eq(romUploadParts.sha256, sha256));
  let [s]: (typeof romUploadSessions.$inferSelect | undefined)[] = await db.select().from(romUploadSessions).where(key).limit(1);
  const last = offset + data.length === total;
  if (s && s.romId && !(offset === 0 && !last)) {
    if (s.total !== total) return Response.json({ error: 'bad_part' }, { status: 400 });
    return Response.json(last ? { romId: s.romId, existed: s.existed ?? true } : { ok: true, committed: true });
  }
  if (s && (s.total !== total || s.romId)) {   // another total for the same sha (never from a board), or starting over
    await db.delete(romUploadParts).where(partsKey);
    await db.delete(romUploadSessions).where(key);
    s = undefined;
  }
  if (!s) {
    // At most ROM_UPLOAD_OPEN_MAX open: the oldest uncommitted ones beyond go (an abandoned copy; a board sends one at a time).
    const open = await db.select({ sha256: romUploadSessions.sha256 }).from(romUploadSessions)
      .where(and(eq(romUploadSessions.deviceId, device.deviceId), isNull(romUploadSessions.romId)))
      .orderBy(asc(romUploadSessions.createdAt));
    for (const o of open.slice(0, Math.max(0, open.length - (ROM_UPLOAD_OPEN_MAX - 1)))) {
      await db.delete(romUploadParts).where(and(eq(romUploadParts.deviceId, device.deviceId), eq(romUploadParts.sha256, o.sha256)));
      await db.delete(romUploadSessions).where(and(eq(romUploadSessions.deviceId, device.deviceId), eq(romUploadSessions.sha256, o.sha256)));
    }
    await db.insert(romUploadSessions).values({ deviceId: device.deviceId, sha256, total }).onConflictDoNothing();
  }
  // A staged part this one overlaps at another offset goes: an upload of the same container started over with other part
  // sizes (offset 0 again, say 32 KB where 64 KB parts were staged) replaces the old tiling as it goes, instead of
  // failing the commit's check until the session expires. A retry (the same offset and size) overlaps nothing else.
  await db.delete(romUploadParts).where(and(partsKey, ne(romUploadParts.offset, offset),
    lt(romUploadParts.offset, offset + data.length),
    sql`${romUploadParts.offset} + octet_length(${romUploadParts.data}) > ${offset}`));
  // What this board has staged, but for the part this one replaces: never past ROM_UPLOAD_STAGED_MAX.
  const [staged] = await db.select({ n: sql<number>`coalesce(sum(octet_length(${romUploadParts.data})), 0)::int` })
    .from(romUploadParts)
    .where(and(eq(romUploadParts.deviceId, device.deviceId),
      not(and(eq(romUploadParts.sha256, sha256), eq(romUploadParts.offset, offset))!)));
  if (Number(staged?.n ?? 0) + data.length > ROM_UPLOAD_STAGED_MAX) return Response.json({ error: 'staged_too_large' }, { status: 413 });
  await db.insert(romUploadParts).values({ deviceId: device.deviceId, sha256, offset, data })
    .onConflictDoUpdate({ target: [romUploadParts.deviceId, romUploadParts.sha256, romUploadParts.offset], set: { data } });
  if (!last) return Response.json({ ok: true, offset, length: data.length });

  // The last part: the parts in order must tile [0, total) exactly, and hash to sha256.
  const parts = await db.select({ offset: romUploadParts.offset, data: romUploadParts.data }).from(romUploadParts)
    .where(partsKey).orderBy(asc(romUploadParts.offset));
  const body = new Uint8Array(total);
  let end = 0;
  for (const p of parts) {
    if (p.offset !== end || end + p.data.length > total) return Response.json({ error: 'parts_missing', have: end }, { status: 409 });
    body.set(p.data, end);
    end += p.data.length;
  }
  if (end !== total) return Response.json({ error: 'parts_missing', have: end }, { status: 409 });
  if (createHash('sha256').update(body).digest('hex') !== sha256) {
    await db.delete(romUploadParts).where(partsKey);
    await db.delete(romUploadSessions).where(key);
    return Response.json({ error: 'sha_mismatch' }, { status: 400 });
  }
  const r = await registerContainer(device, dev, body);
  // A failure of ours (5xx: blob storage down) keeps the parts and the session: the board's retry of the last part commits.
  if (!r.ok && r.res.status >= 500) return r.res;
  await db.delete(romUploadParts).where(partsKey);
  if (!r.ok) { await db.delete(romUploadSessions).where(key); return r.res; }
  await db.update(romUploadSessions).set({ romId: r.romId, existed: r.existed }).where(key);
  return Response.json({ romId: r.romId, existed: r.existed });
}

// A ROM board copies a ROM back from the Amiga: the body is a WROM container -- whole, or a part of it
// (?offset=&total=&sha256=: postPart).
export async function POST(request: Request) {
  let device;
  try {
    device = await requireDevice(request);
  } catch (e) {
    const res = deviceAuthResponse(e);
    if (res) return res;
    throw e;
  }
  const db = getDb();
  const [dev] = await db.select({ kind: devices.kind, name: devices.name, romState: devices.romState }).from(devices)
    .where(and(eq(devices.id, device.deviceId), eq(devices.orgId, device.orgId))).limit(1);
  if (!dev || !hasRom(dev.kind)) return Response.json({ error: 'not_found' }, { status: 404 });

  const q = new URL(request.url).searchParams;
  if (q.has('offset') || q.has('total') || q.has('sha256')) return postPart(request, device, dev as Dev, q);

  const read = await readCapped(request, MAX_BODY);
  if (!read.ok) return read.res;
  const r = await registerContainer(device, dev as Dev, read.bytes);
  if (!r.ok) return r.res;
  return Response.json({ romId: r.romId, existed: r.existed });
}
