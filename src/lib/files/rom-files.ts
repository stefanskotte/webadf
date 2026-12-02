// src/lib/files/rom-files.ts
// What ROM: and WIFIROM: share: the org's rom boards, how a board shows its state, and what a refused job says.
// SERVER ONLY.
import { and, asc, eq, inArray } from 'drizzle-orm';
import { getDb } from '@/db';
import { devices } from '@/db/schema/devices';
import { romBoardOnline } from '@/lib/rom/board';
import { JOB_WORDS } from '@/lib/rom/job-words';
import type { RomJobRefusal } from '@/lib/rom/jobs';
import type { RomState } from '@/lib/rom/state';
import { boardKeys, menuKey, type RomMenuConfig } from '@/lib/rom/menu-config';
import { refuse } from './driver';
import type { FsPath } from './path';
import { ROM_KINDS } from '@/lib/device-kind';

export type RomBoard = { id: string; name: string; lastSeenAt: Date | null; romState: RomState | null; romMenu?: RomMenuConfig | null };

/**
 * The start-up key (F1-F10) a board gives an image, as the Amiga will act on it (boardKeys: the first ROM on the board
 * holding a key wins), or null. Shown beside the ROM in Files so the keys handed out are easy to see.
 */
export function startupKeyOf(b: RomBoard, im: { crc: string; size: number }): number | null {
  if (!b.romState) return null;
  return boardKeys(b.romState, b.romMenu ?? null).get(menuKey(im)) ?? null;
}

/** A start-up key as the row shows it: "F3". */
export const keyMark = (k: number) => `F${k}`;

export async function listRomBoards(orgId: string): Promise<RomBoard[]> {
  return getDb().select({ id: devices.id, name: devices.name, lastSeenAt: devices.lastSeenAt, romState: devices.romState, romMenu: devices.romMenu })
    .from(devices).where(and(eq(devices.orgId, orgId), inArray(devices.kind, [...ROM_KINDS]))).orderBy(asc(devices.name), asc(devices.id));
}

export async function findRomBoard(orgId: string, id: string): Promise<RomBoard | null> {
  const [b] = await getDb().select({ id: devices.id, name: devices.name, lastSeenAt: devices.lastSeenAt, romState: devices.romState, romMenu: devices.romMenu })
    .from(devices).where(and(eq(devices.orgId, orgId), eq(devices.id, id), inArray(devices.kind, [...ROM_KINDS]))).limit(1);
  return b ?? null;
}

const MARK = { offline: 'offline', no_report: 'no-report', amiga_off: 'amiga-off', adapter_error: 'adapter-error' } as const;

/** A board's mark: none when it can take jobs. */
export function boardMarks(b: RomBoard, now = new Date()): string[] {
  const o = romBoardOnline(b, now);
  return o.ok ? [] : [MARK[o.reason]];
}

export { JOB_WORDS } from '@/lib/rom/job-words';

/** The reasons that hold for the whole board, not one ROM: they refuse the op whatever it brings. */
export const BOARD_WIDE: ReadonlySet<RomJobRefusal> = new Set(['offline', 'no_report', 'amiga_off', 'adapter_error', 'not_found', 'not_rom']);

export function refuseJob(reason: RomJobRefusal): never {
  const notFound = reason === 'not_found' || reason === 'not_rom';
  return refuse(reason === 'no_room' ? 'disk_full' : notFound ? 'not_found' : 'unsupported', notFound ? 404 : 409, JOB_WORDS[reason]);
}

const IMAGE = /^([0-9a-f]{8})-(262144|524288)$/;

/** The board and image a WIFIROM: path names, or null. The image must be one the board reports (and a ROM size). */
export async function imageOf(orgId: string, p: FsPath): Promise<{ board: RomBoard; crc: string; size: number } | null> {
  if (p.device !== 'WIFIROM' || p.segments.length !== 2) return null;
  const m = IMAGE.exec(p.segments[1]);
  const board = await findRomBoard(orgId, p.segments[0]);
  if (!m || !board) return null;
  const size = Number(m[2]);
  return board.romState?.images.some((i) => i.crc === m[1] && i.size === size) ? { board, crc: m[1], size } : null;
}
