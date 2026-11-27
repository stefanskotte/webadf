import { createHash } from 'node:crypto';
import { and, desc, eq, sql } from 'drizzle-orm';
import { getDb } from '@/db';
import { devices } from '@/db/schema/devices';
import { romJobs } from '@/db/schema/roms';
import { requireDevice, deviceAuthResponse } from '@/lib/device-auth';
import { diskStore } from '@/lib/storage';
import { decodeWrom } from '@/lib/rom/wrom';
import { registerRom, RomRegisterError } from '@/lib/rom/library';

const MAX_BODY = 600 * 1024;

// A ROM board copies a ROM back from the Amiga: the body is a WROM container.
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
  const [dev] = await db.select({ kind: devices.kind, name: devices.name }).from(devices)
    .where(and(eq(devices.id, device.deviceId), eq(devices.orgId, device.orgId))).limit(1);
  if (dev?.kind !== 'rom') return Response.json({ error: 'not_found' }, { status: 404 });

  const declared = Number(request.headers.get('content-length') ?? 0);
  if (declared > MAX_BODY) return Response.json({ error: 'too_large' }, { status: 413 });
  const body = new Uint8Array(await request.arrayBuffer());
  if (body.length > MAX_BODY) return Response.json({ error: 'too_large' }, { status: 413 });

  let payload: Uint8Array;
  try {
    payload = decodeWrom(body).payload;
  } catch (e) {
    return Response.json({ error: 'bad_container', detail: (e as Error).message }, { status: 400 });
  }

  const sha256 = createHash('sha256').update(payload).digest('hex');
  try {
    // Content-addressed: put is a no-op when the object is already there.
    if (!(await diskStore.stat(sha256))) await diskStore.put(sha256, payload);
  } catch {
    return Response.json({ error: 'blob_unavailable' }, { status: 503 });
  }

  let out;
  try {
    out = await registerRom(device.orgId, null, { sha256, size: payload.length, sourceName: `From ${dev.name}` });
  } catch (e) {
    if (e instanceof RomRegisterError) return Response.json({ error: e.code }, { status: 400 });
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
  return Response.json({ romId: out.rom.id, existed: out.existed });
}
