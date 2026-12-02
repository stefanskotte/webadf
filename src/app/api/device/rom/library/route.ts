import { and, asc, eq } from 'drizzle-orm';
import { getDb } from '@/db';
import { devices } from '@/db/schema/devices';
import { roms } from '@/db/schema/roms';
import { requireDevice, deviceAuthResponse } from '@/lib/device-auth';
import { menuName } from '@/lib/rom/menu-config';
import { hasRom } from '@/lib/device-kind';

/** At most this many entries a page: one LIB_PAGE frame on the adapter link holds 20. */
const LIBRARY_PAGE_MAX = 20;

/** A page of the boot menu's ROM: folder, as the main board relays it to the adapter (LIB_PAGE). */
type LibraryPage = { total: number; items: { c: string; s: number; n: string }[] };

const intParam = (v: string | null, dflt: number) => (v === null || v === '' ? dflt : /^\d{1,9}$/.test(v) ? Number(v) : NaN);

// The boot menu's ROM: folder, page by page: GET ?offset=<o>&limit=<l> (device token). The board's organisation's
// ROM: ROMs confirmed for the bus the board reported (roms.bus_confirmed: a guessed bus never reaches a board), on a
// 16-bit board only (as Boot once; any other gets an empty folder), in a stable order (name, then id), each crc + size
// once (the first). Those already on the board are listed too: the Amiga marks them `on board` and boots them at once.
// `c` crc32 (8 lower-case hex), `s` size, `n` the name made to fit the menu (menuName; the main board converts it to
// Latin-1). `limit` is capped at 20; an offset past the end gives no items, with the total.
export async function GET(request: Request) {
  let device;
  try {
    device = await requireDevice(request);
  } catch (e) {
    const res = deviceAuthResponse(e);
    if (res) return res;
    throw e;
  }
  const q = new URL(request.url).searchParams;
  const offset = intParam(q.get('offset'), 0);
  const limit = intParam(q.get('limit'), LIBRARY_PAGE_MAX);
  if (!Number.isFinite(offset) || !Number.isFinite(limit) || limit < 1) return Response.json({ error: 'bad_query' }, { status: 400 });

  const db = getDb();
  const [dev] = await db.select({ kind: devices.kind, romState: devices.romState }).from(devices)
    .where(and(eq(devices.id, device.deviceId), eq(devices.orgId, device.orgId))).limit(1);
  if (!dev || !hasRom(dev.kind)) return Response.json({ error: 'not_found' }, { status: 404 });
  const empty: LibraryPage = { total: 0, items: [] };
  if (dev.romState?.bus !== 16) return Response.json(empty, { headers: { 'cache-control': 'no-store' } });

  // A library is a few hundred rows at most: read the ordered list, drop repeats of a crc + size, then cut the page.
  const rows = await db.select({ name: roms.name, crc32: roms.crc32, size: roms.size }).from(roms)
    .where(and(eq(roms.orgId, device.orgId), eq(roms.bus, dev.romState.bus), eq(roms.busConfirmed, true)))
    .orderBy(asc(roms.name), asc(roms.id));
  const seen = new Set<string>();
  const all = rows.filter((r) => {
    const k = `${r.crc32.toLowerCase()}:${r.size}`;
    if (seen.has(k)) return false;
    seen.add(k);
    return true;
  });
  const page: LibraryPage = {
    total: all.length,
    items: all.slice(offset, offset + Math.min(limit, LIBRARY_PAGE_MAX)).map((r) => ({ c: r.crc32.toLowerCase(), s: r.size, n: menuName(r.name) })),
  };
  return Response.json(page, { headers: { 'cache-control': 'no-store' } });
}
