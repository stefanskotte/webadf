// The boot menu's server side: the stored settings (devices.rom_menu), the `menu` job built from them and the ROM
// names the card shows. (Imports @/db: never from a client component.)
import { and, eq } from 'drizzle-orm';
import { getDb } from '@/db';
import { devices } from '@/db/schema/devices';
import { createRomJob } from './jobs';
import { listRoms } from './library';
import { buildMenuArgs, isDefaultImage, menuKey, normaliseMenu, type MenuJobArgs, type RomMenuConfig } from './menu-config';
import type { RomJobRefusal } from './job-words';
import type { RomJobView } from './types';

export { transliterate } from './menu-config';
export type { MenuJobArgs, RomMenuConfig } from './menu-config';

async function loadBoard(orgId: string, deviceId: string) {
  const [d] = await getDb().select({ kind: devices.kind, romState: devices.romState, romMenu: devices.romMenu })
    .from(devices).where(and(eq(devices.id, deviceId), eq(devices.orgId, orgId))).limit(1);
  return d && d.kind === 'rom' ? d : null;
}

export async function getRomMenu(orgId: string, deviceId: string): Promise<RomMenuConfig | null | undefined> {
  const d = await loadBoard(orgId, deviceId);
  return d ? d.romMenu ?? null : undefined;
}

/** The menu job's args from the stored settings and the board's last report (an image per ROM on it); null without a report. */
export async function buildMenuJobArgs(orgId: string, deviceId: string): Promise<MenuJobArgs | null> {
  const d = await loadBoard(orgId, deviceId);
  if (!d?.romState) return null;
  return buildMenuArgs(d.romState, await listRoms(orgId), d.romMenu);
}

export type SaveMenuResult =
  | { ok: true; job: RomJobView; config: RomMenuConfig }
  | { ok: false; reason: RomJobRefusal };

/**
 * Store the settings and send them: a `menu` job (superseding one still waiting). Nothing is stored when the job is
 * refused (the board offline, the Amiga off...), as with every ROM job: the person tries again. Hiding the default is
 * refused.
 */
export async function saveRomMenu(
  orgId: string, userId: string | null, deviceId: string, input: Parameters<typeof normaliseMenu>[0],
): Promise<SaveMenuResult> {
  const d = await loadBoard(orgId, deviceId);
  if (!d) return { ok: false, reason: 'not_found' };
  const config = normaliseMenu({ ...input, startup: input.startup ?? d.romMenu?.startup });
  const st = d.romState;
  if (st) {
    for (const im of st.images) {
      if (isDefaultImage(st, im) && config.items[menuKey(im)]?.hidden) return { ok: false, reason: 'default_hidden' };
    }
  }
  const args = st ? buildMenuArgs(st, await listRoms(orgId), config) : buildMenuArgs({ images: [], default: -1 }, [], config);
  const r = await createRomJob(orgId, userId, deviceId, 'menu', args);
  if (!r.ok) return r;
  await getDb().update(devices).set({ romMenu: config }).where(eq(devices.id, deviceId));
  return { ok: true, job: r.job, config };
}

/** After an `add` job is done: send the stored settings again so the new ROM's name reaches the Amiga. Null when it could not be queued. */
export async function sendMenuAfterAdd(deviceId: string): Promise<RomJobView | null> {
  const [d] = await getDb().select({ orgId: devices.orgId, kind: devices.kind, romMenu: devices.romMenu })
    .from(devices).where(eq(devices.id, deviceId)).limit(1);
  if (!d || d.kind !== 'rom') return null;
  const args = await buildMenuJobArgs(d.orgId, deviceId);
  if (!args) return null;
  const r = await createRomJob(d.orgId, null, deviceId, 'menu', args);
  return r.ok ? r.job : null;
}
