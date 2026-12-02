import { and, eq } from 'drizzle-orm';
import { getDb } from '@/db';
import { devices } from '@/db/schema/devices';
import { roms } from '@/db/schema/roms';
import { requireDevice, deviceAuthResponse } from '@/lib/device-auth';
import { diskStore } from '@/lib/storage';
import { encodeWrom } from '@/lib/rom/wrom';
import { hasRom } from '@/lib/device-kind';

const SHA256_RE = /^[0-9a-f]{64}$/;

// A ROM board downloads one of its own organisation's ROMs as a WROM container.
export async function GET(request: Request, ctx: { params: Promise<{ sha256: string }> }) {
  let device;
  try {
    device = await requireDevice(request);
  } catch (e) {
    const res = deviceAuthResponse(e);
    if (res) return res;
    throw e;
  }
  const { sha256 } = await ctx.params;
  if (!SHA256_RE.test(sha256)) return Response.json({ error: 'bad_digest' }, { status: 400 });

  const db = getDb();
  const [dev] = await db.select({ kind: devices.kind, romState: devices.romState }).from(devices)
    .where(and(eq(devices.id, device.deviceId), eq(devices.orgId, device.orgId))).limit(1);
  // 404 throughout: a caller learns nothing about whether the ROM exists elsewhere.
  if (!dev || !hasRom(dev.kind)) return Response.json({ error: 'not_found' }, { status: 404 });
  // The org must hold the ROM (a roms row; deleted ROMs are hard-deleted), confirmed for the bus the board reported:
  // a guessed bus never reaches a board (the add and boot jobs refuse it; this is the last door).
  const [owned] = await db.select({ id: roms.id, bus: roms.bus, busConfirmed: roms.busConfirmed }).from(roms)
    .where(and(eq(roms.orgId, device.orgId), eq(roms.sha256, sha256))).limit(1);
  if (!owned || !owned.busConfirmed || owned.bus !== dev.romState?.bus) return Response.json({ error: 'not_found' }, { status: 404 });

  let stored: Uint8Array;
  try {
    stored = await diskStore.read(sha256);
  } catch {
    return Response.json({ error: 'blob_unavailable' }, { status: 503 });
  }
  const body = encodeWrom(stored);
  return new Response(body as unknown as BodyInit, {
    status: 200,
    headers: {
      'content-type': 'application/octet-stream',
      'content-length': String(body.byteLength),
      'cache-control': 'no-store',
    },
  });
}
