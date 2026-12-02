import { and, desc, eq, sql } from 'drizzle-orm';
import { getDb } from '@/db';
import { devices } from '@/db/schema/devices';
import { romJobs } from '@/db/schema/roms';
import { requireDevice, deviceAuthResponse } from '@/lib/device-auth';
import { decodeWrom } from '@/lib/rom/wrom';
import { registerRom, RomRegisterError } from '@/lib/rom/library';
import { RomLayoutError } from '@/lib/rom/layout';
import { readCapped, ROM_BODY_MAX } from '@/lib/rom/read-capped';
import { hasRom } from '@/lib/device-kind';

const MAX_BODY = ROM_BODY_MAX;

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
  const [dev] = await db.select({ kind: devices.kind, name: devices.name, romState: devices.romState }).from(devices)
    .where(and(eq(devices.id, device.deviceId), eq(devices.orgId, device.orgId))).limit(1);
  if (!dev || !hasRom(dev.kind)) return Response.json({ error: 'not_found' }, { status: 404 });

  const read = await readCapped(request, MAX_BODY);
  if (!read.ok) return read.res;
  const body = read.bytes;

  let payload: Uint8Array;
  try {
    payload = decodeWrom(body).payload;
  } catch (e) {
    return Response.json({ error: 'bad_container', detail: (e as Error).message }, { status: 400 });
  }

  if (payload.length !== 262144 && payload.length !== 524288) return Response.json({ error: 'size_not_rom' }, { status: 400 });

  let out;
  try {
    // Normalised like every ROM into the library (lenient: the board already runs this image, Kickstart or not). The
    // board's bus is only a suggestion (its images are no proof of their bus): the user confirms it in ROM:.
    const boardBus = dev.romState?.bus === 16 || dev.romState?.bus === 32 ? dev.romState.bus : undefined;
    out = await registerRom(device.orgId, null, {
      files: [{ name: `From ${dev.name}`, bytes: payload }], sourceName: `From ${dev.name}`, lenient: true, boardBus,
    });
  } catch (e) {
    if (e instanceof RomLayoutError) return Response.json({ error: 'not_a_rom', detail: e.message }, { status: 400 });
    if (e instanceof RomRegisterError) return Response.json({ error: e.code }, { status: e.code === 'blob_unavailable' ? 503 : 400 });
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
