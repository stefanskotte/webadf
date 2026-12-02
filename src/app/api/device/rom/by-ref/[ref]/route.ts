import { and, eq } from 'drizzle-orm';
import { getDb } from '@/db';
import { devices } from '@/db/schema/devices';
import { roms } from '@/db/schema/roms';
import { requireDevice, deviceAuthResponse } from '@/lib/device-auth';
import { diskStore } from '@/lib/storage';
import { encodeWrom, wromSlice, wromSliceParams } from '@/lib/rom/wrom';
import { hasRom } from '@/lib/device-kind';

/** `<crc32 8 lower-case hex>-<size>`, as the boot menu's library item names a ROM (menu-config.ts buildMenuArgs). */
const REF_RE = /^([0-9a-f]{8})-(262144|524288)$/;

// The boot menu's fetch: a ROM board downloads a ROM: library ROM by crc32 + size (what the Amiga's menu knows of it)
// as a WROM container, exactly as /api/device/rom/<sha256> serves it, with the sha256 in X-Rom-Sha256 (the board
// checks the image against it). Only a ROM of the board's own organisation, confirmed for the bus the board reported
// (roms.bus_confirmed: a guessed bus never reaches a board), on a 16-bit board (as Boot once); 404 otherwise.
export async function GET(request: Request, ctx: { params: Promise<{ ref: string }> }) {
  let device;
  try {
    device = await requireDevice(request);
  } catch (e) {
    const res = deviceAuthResponse(e);
    if (res) return res;
    throw e;
  }
  const { ref } = await ctx.params;
  const m = REF_RE.exec(ref);
  if (!m) return Response.json({ error: 'bad_ref' }, { status: 400 });
  const crc = m[1];
  const size = Number(m[2]);
  const slice = wromSliceParams(request.url);   // ?offset=&length=: a slice of the container (as /rom/<sha256>)
  if (slice === 'bad') return Response.json({ error: 'bad_range' }, { status: 400 });

  const db = getDb();
  const [dev] = await db.select({ kind: devices.kind, romState: devices.romState }).from(devices)
    .where(and(eq(devices.id, device.deviceId), eq(devices.orgId, device.orgId))).limit(1);
  // 404 throughout: a caller learns nothing about whether the ROM exists elsewhere.
  if (!dev || !hasRom(dev.kind) || dev.romState?.bus !== 16) return Response.json({ error: 'not_found' }, { status: 404 });
  const [rom] = await db.select({ sha256: roms.sha256 }).from(roms)
    .where(and(eq(roms.orgId, device.orgId), eq(roms.crc32, crc), eq(roms.size, size), eq(roms.bus, dev.romState.bus), eq(roms.busConfirmed, true)))
    .orderBy(roms.createdAt).limit(1);
  if (!rom) {
    // The org's own ROM whose machine is not set (a menu sent before it was unset lists it): said so, for the board's log.
    const [unset] = await db.select({ id: roms.id }).from(roms)
      .where(and(eq(roms.orgId, device.orgId), eq(roms.crc32, crc), eq(roms.size, size), eq(roms.busConfirmed, false))).limit(1);
    return Response.json({ error: unset ? 'bus_unconfirmed' : 'not_found' }, { status: 404 });
  }

  if (slice) {
    let body: Uint8Array | null;
    try {
      body = await wromSlice((o, l) => diskStore.readRange(rom.sha256, o, l), crc, size, slice.offset, slice.length);
    } catch {
      return Response.json({ error: 'blob_unavailable' }, { status: 503 });
    }
    if (!body) return Response.json({ error: 'bad_range' }, { status: 400 });
    return new Response(body as unknown as BodyInit, {
      status: 200,
      headers: {
        'content-type': 'application/octet-stream',
        'content-length': String(body.byteLength),
        'cache-control': 'no-store',
        'x-rom-sha256': rom.sha256,   // on every slice: the board checks each names the same ROM
      },
    });
  }

  let stored: Uint8Array;
  try {
    stored = await diskStore.read(rom.sha256);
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
      'x-rom-sha256': rom.sha256,
    },
  });
}
