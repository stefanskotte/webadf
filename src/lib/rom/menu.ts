// The boot menu's server side: the stored settings (devices.rom_menu), the `menu` job built from them and the ROM
// names the card shows. (Imports @/db: never from a client component.)
import { and, eq, inArray } from 'drizzle-orm';
import { getDb } from '@/db';
import { devices } from '@/db/schema/devices';
import { romBoardOnline } from './board';
import { createRomJob } from './jobs';
import { listRoms } from './library';
import { buildMenuArgs, isDefaultImage, menuKey, normaliseMenu, settleKeys, type MenuJobArgs, type RomMenuConfig, type RomMenuItem } from './menu-config';
import type { RomJobRefusal } from './job-words';
import type { RomJobView } from './types';
import { hasRom, ROM_KINDS } from '@/lib/device-kind';

export { transliterate } from './menu-config';
export type { MenuJobArgs, RomMenuConfig } from './menu-config';

async function loadBoard(orgId: string, deviceId: string) {
  const [d] = await getDb().select({ kind: devices.kind, romState: devices.romState, romMenu: devices.romMenu })
    .from(devices).where(and(eq(devices.id, deviceId), eq(devices.orgId, orgId))).limit(1);
  return d && hasRom(d.kind) ? d : null;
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

/** What a save sends: only the fields it changes. Board settings (title, countdown, startup) and per-ROM items. */
export type MenuInput = Partial<Pick<RomMenuConfig, 'title' | 'countdown' | 'startup' | 'resetHold' | 'look'>> & { items?: Record<string, RomMenuItem> };

/** `input` over `stored`: a board field not sent keeps its stored value; items merge (an entry replaces its key). */
function mergeMenu(stored: RomMenuConfig | null, input: MenuInput): RomMenuConfig {
  return normaliseMenu({
    title: input.title ?? stored?.title,
    countdown: input.countdown ?? stored?.countdown,
    startup: input.startup ?? stored?.startup,
    resetHold: input.resetHold ?? stored?.resetHold,
    // A look sent replaces the stored one (the default one clears it: normaliseMenu drops it).
    look: input.look ?? stored?.look,
    items: { ...(stored?.items ?? {}), ...(input.items ?? {}) },
  });
}

/** Thrown under the lock when a save that landed meanwhile took the same start-up key: the transaction rolls back. */
class KeyTaken extends Error {}

/**
 * Store the settings and send them: a `menu` job (superseding one still waiting). `input` carries only what changed (a
 * ROM's item from the card, or the board settings from Board settings); it is merged over the stored settings inside
 * the job's transaction, under the device lock, so concurrent saves never drop each other's fields, and the job's args
 * are built from that merge. Nothing is stored when the job is refused (the board offline, the Amiga off...). Hiding the
 * default is refused. An empty input re-sends what is stored. An item merged over the stored ones replaces its key (an
 * empty one clears it), so a name survives its ROM being removed and added again. A start-up key another ROM on the
 * board holds is refused ('key_taken', settleKeys), checked again under the lock.
 */
export async function saveRomMenu(orgId: string, userId: string | null, deviceId: string, input: MenuInput): Promise<SaveMenuResult> {
  const d = await loadBoard(orgId, deviceId);
  if (!d) return { ok: false, reason: 'not_found' };
  const st = d.romState;
  if (!st) return { ok: false, reason: 'no_report' };
  const hidesDefault = (c: RomMenuConfig, s: NonNullable<typeof st>) => s.images.some((im) => isDefaultImage(s, im) && c.items[menuKey(im)]?.hidden);
  const changed = Object.keys(input.items ?? {});
  const first = settleKeys(st, d.romMenu, mergeMenu(d.romMenu, input), changed);
  if (first === 'key_taken') return { ok: false, reason: 'key_taken' };
  if (hidesDefault(first, st)) return { ok: false, reason: 'default_hidden' };
  const library = await listRoms(orgId);
  let config = first;
  let r: Awaited<ReturnType<typeof createRomJob>>;
  try {
    r = await createRomJob(orgId, userId, deviceId, 'menu', buildMenuArgs(st, library, first), new Date(), {
      // Under the lock: the settings as they are now (another save may have landed since `d` was read).
      rebuildArgs: async (tx) => {
        const [row] = await tx.select({ romState: devices.romState, romMenu: devices.romMenu }).from(devices).where(eq(devices.id, deviceId));
        const now = settleKeys(row.romState ?? st, row.romMenu, mergeMenu(row.romMenu, input), changed);
        if (now === 'key_taken') throw new KeyTaken();
        config = now;
        return buildMenuArgs(row.romState ?? st, library, config);
      },
      store: async (tx) => { await tx.update(devices).set({ romMenu: config }).where(eq(devices.id, deviceId)); },
    });
  } catch (e) {
    if (e instanceof KeyTaken) return { ok: false, reason: 'key_taken' };
    throw e;
  }
  return r.ok ? { ok: true, job: r.job, config } : r;
}

/**
 * Send the stored settings again, as an automatic job (no user): after an `add` job is done, so the new ROM's name
 * reaches the Amiga, and after the ROM: library changed (libraryChanged). The args are read under the device lock, so
 * a save that landed meanwhile is not sent stale. Null when it could not be queued.
 */
export async function resendMenu(deviceId: string): Promise<RomJobView | null> {
  const [d] = await getDb().select({ orgId: devices.orgId, kind: devices.kind })
    .from(devices).where(eq(devices.id, deviceId)).limit(1);
  if (!d || !hasRom(d.kind)) return null;
  const args = await buildMenuJobArgs(d.orgId, deviceId);
  if (!args) return null;
  const library = await listRoms(d.orgId);
  const r = await createRomJob(d.orgId, null, deviceId, 'menu', args, new Date(), {
    rebuildArgs: async (tx) => {
      const [row] = await tx.select({ romState: devices.romState, romMenu: devices.romMenu }).from(devices).where(eq(devices.id, deviceId));
      return buildMenuArgs(row.romState!, library, row.romMenu);
    },
  });
  return r.ok ? r.job : null;
}

export const sendMenuAfterAdd = resendMenu;

/**
 * The ROM: library changed (a ROM added, renamed or deleted): the names of a board's own ROMs in its menu come from
 * it, so each of the org's ROM boards that can take jobs now is sent its menu again (the menu's ROM: folder needs
 * nothing sent: the Amiga reads it from the server page by page). A board that can't (offline, the Amiga off) gets it with its next settings save or add. Never
 * throws: the library change stands whatever happens here.
 */
export async function resendMenusAfterLibraryChange(orgId: string, now: Date = new Date()): Promise<RomJobView[]> {
  try {
    const boards = await getDb().select({ id: devices.id, lastSeenAt: devices.lastSeenAt, romState: devices.romState })
      .from(devices).where(and(eq(devices.orgId, orgId), inArray(devices.kind, [...ROM_KINDS])));
    const out: RomJobView[] = [];
    for (const b of boards) {
      if (!romBoardOnline(b, now).ok) continue;
      const j = await resendMenu(b.id).catch(() => null);
      if (j) out.push(j);
    }
    return out;
  } catch {
    return [];
  }
}
