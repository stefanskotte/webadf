// src/lib/files/rom-files.ts
// What ROM: and WIFIROM: share: the org's rom boards, how a board shows its state, and what a refused job says.
// SERVER ONLY.
import { and, asc, eq } from 'drizzle-orm';
import { getDb } from '@/db';
import { devices } from '@/db/schema/devices';
import { romBoardOnline } from '@/lib/rom/board';
import type { RomJobRefusal } from '@/lib/rom/jobs';
import type { RomState } from '@/lib/rom/state';
import { refuse } from './driver';
import type { FsPath } from './path';

export type RomBoard = { id: string; name: string; lastSeenAt: Date | null; romState: RomState | null };

export async function listRomBoards(orgId: string): Promise<RomBoard[]> {
  return getDb().select({ id: devices.id, name: devices.name, lastSeenAt: devices.lastSeenAt, romState: devices.romState })
    .from(devices).where(and(eq(devices.orgId, orgId), eq(devices.kind, 'rom'))).orderBy(asc(devices.name), asc(devices.id));
}

export async function findRomBoard(orgId: string, id: string): Promise<RomBoard | null> {
  const [b] = await getDb().select({ id: devices.id, name: devices.name, lastSeenAt: devices.lastSeenAt, romState: devices.romState })
    .from(devices).where(and(eq(devices.orgId, orgId), eq(devices.id, id), eq(devices.kind, 'rom'))).limit(1);
  return b ?? null;
}

/** A board's mark: none when it can take jobs. */
export function boardMarks(b: RomBoard, now = new Date()): string[] {
  const o = romBoardOnline(b, now);
  return o.ok ? [] : [o.reason === 'offline' ? 'offline' : 'amiga-off'];
}

export const JOB_WORDS: Record<RomJobRefusal, string> = {
  not_found: 'Board not found',
  not_rom: 'Not a ROM board',
  offline: 'Board is offline',
  amiga_off: 'Amiga is off',
  bus_mismatch: 'This ROM is for a different bus width than the board (16-bit and 32-bit boards cannot swap ROMs)',
  no_room: 'Not enough room left on the board',
  restart_32_later: 'Restart on 32-bit boards comes later',
  bad_args: 'The board cannot take that',
  running: 'That ROM is running now; restart into another one first',
};

/** The reasons that hold for the whole board, not one ROM: they refuse the op whatever it brings. */
export const BOARD_WIDE: ReadonlySet<RomJobRefusal> = new Set(['offline', 'amiga_off', 'not_found', 'not_rom']);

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
