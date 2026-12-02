import { and, eq, inArray, sql } from 'drizzle-orm';
import { getDb } from '@/db';
import { devices } from '@/db/schema/devices';
import { ROM_KINDS } from '@/lib/device-kind';
import type { RomNetPort, SaveRomNetOutcome } from './net';

/**
 * romnet from the web app (src/lib/rom/net.ts): one org-scoped conditional UPDATE (the saveOrigDrive pattern). Only a
 * board that hosts ROM adapters (a wifirom main board or a combined board) takes it; the version moves on every save and
 * the poll carries it to a board that sends ?romNetAck=.
 */
export async function saveRomNet(orgId: string, deviceId: string, on: boolean, port?: RomNetPort): Promise<SaveRomNetOutcome> {
  const db = getDb();
  const scope = and(eq(devices.id, deviceId), eq(devices.orgId, orgId));
  const [row] = await db.update(devices)
    // No port named (a one-port board's control): the saved one stays.
    .set({ romNet: on, ...(port ? { romNetPort: port } : {}), romNetVersion: sql`${devices.romNetVersion} + 1` })
    .where(and(scope, inArray(devices.kind, [...ROM_KINDS])))
    .returning({ version: devices.romNetVersion });
  if (row) return { version: row.version };
  const [r] = await db.select({ kind: devices.kind }).from(devices).where(scope).limit(1);
  return r ? 'not_capable' : 'not_found';
}
