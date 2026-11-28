// src/lib/files/wifirom-driver.ts
// The WIFIROM: driver (rom boards, Task 7): WIFIROM: lists the org's ROM boards (WIFIROM:/<deviceId>), a board lists the
// images it reports in menu order (WIFIROM:/<deviceId>/<crc>-<size>, an image being identified by crc and size, never
// its index). Changes are queued board jobs, as NET: queues files: a copy in from ROM: is an `add` job, a delete a
// `remove` job, a copy out to ROM: a `fetch` job (rom-driver.ts). A board that is not online lists with a mark and
// refuses every job. Nothing is moved between ROM: and WIFIROM:. SERVER ONLY.
import { listRoms } from '@/lib/rom/library';
import { createRomJob } from '@/lib/rom/jobs';
import { romImageName } from '@/lib/rom/card-look';
import { romBoardOnline } from '@/lib/rom/board';
import { formatPath, parsePath, type FsPath } from './path';
import {
  refuse, Refused, type FileBytes, type FsCtx, type IncomingItem, type IncomingTop, type OnClash, type OpCtx, type OpItem, type Outcome,
  type VolumeDriver,
} from './driver';
import { BOARD_WIDE, JOB_WORDS, boardMarks, findRomBoard, imageOf, keyMark, listRomBoards, refuseJob, startupKeyOf, type RomBoard } from './rom-files';
import type { Crumb, FsEntry, Listing } from './types';

const ROOT: Crumb = { label: 'WIFIROM:', path: 'WIFIROM:' };
const boardPath = (id: string) => formatPath({ device: 'WIFIROM', segments: [id] });
const imagePath = (id: string, crc: string, size: number) => formatPath({ device: 'WIFIROM', segments: [id, `${crc}-${size}`] });
const count = (n: number, word: string) => `${n} ${word}${n === 1 ? '' : 's'}`;

async function listBoards(ctx: FsCtx): Promise<Listing> {
  const boards = await listRomBoards(ctx.orgId);
  const entries = boards.map((b): FsEntry => ({
    name: b.name, kind: 'romboard', path: boardPath(b.id), size: null, date: null, protection: null, comment: null, marks: boardMarks(b),
    ...(b.romState ? { sizeText: count(b.romState.images.length, 'ROM') } : {}),
  }));
  return { path: 'WIFIROM:', crumbs: [ROOT], entries, writable: false, readOnlyReason: 'pick a board', disk: null,
    meta: boards.length ? count(boards.length, 'board') : 'No ROM board yet' };
}

async function listBoard(ctx: FsCtx, b: RomBoard): Promise<Listing> {
  const st = b.romState;
  const roms = await listRoms(ctx.orgId);
  const entries = (st?.images ?? []).map((im, i): FsEntry => {
    const known = roms.find((r) => r.crc32 === im.crc && r.size === im.size);
    // A once image (Boot once) is marked "once": gone at the next reset.
    const key = startupKeyOf(b, im);
    const marks = [...(i === st!.running ? ['running'] : []), ...(i === st!.default ? ['default'] : []), ...(im.once ? ['once'] : []),
      ...(key ? [keyMark(key)] : [])];
    return {
      // Named as the ROM card names it: ROM:'s name, a known Kickstart, its version, else its crc.
      name: romImageName(im, roms), kind: 'rom', path: imagePath(b.id, im.crc, im.size), size: im.size,
      date: null, protection: null, comment: null, marks,
      rom: { ver: im.ver, rev: im.rev, bus: st!.bus, running: i === st!.running, isDefault: i === st!.default, known: !!known, menu: i + 1, crc: im.crc,
        ...(im.once ? { once: true } : {}) },
    };
  });
  const online = romBoardOnline(b);
  const marks = boardMarks(b);
  const why = online.ok ? null : JOB_WORDS[online.reason];
  return {
    path: boardPath(b.id), crumbs: [ROOT, { label: b.name, path: boardPath(b.id) }], entries, writable: online.ok,
    readOnlyReason: why, disk: null,
    meta: `${count(entries.length, 'ROM')}${st ? ` · ${(st.free / 1024).toFixed(0)} KB free` : ''}${why ? ` · ${why}` : ''}`,
  };
}

async function list(ctx: FsCtx, p: FsPath): Promise<Listing | null> {
  if (p.segments.length === 0) return listBoards(ctx);
  if (p.segments.length > 1) return null;   // an image is a file
  const b = await findRomBoard(ctx.orgId, p.segments[0]);
  return b ? listBoard(ctx, b) : null;
}

/** A board image has no bytes here: a copy out of it is a fetch job the ROM: driver queues. */
async function collect(ctx: FsCtx, p: FsPath): Promise<IncomingItem[] | null> {
  const im = await imageOf(ctx.orgId, p);
  if (!im) return null;
  return [{ rel: [`${im.crc}-${im.size}`], kind: 'file', size: im.size, id: `${im.crc}-${im.size}`, date: null, protection: 0, comment: null }];
}

/** One job; a refusal that holds for the board throws, one for this ROM alone becomes its item (unless it is the only one). */
async function queue(ctx: OpCtx, source: string, deviceId: string, kind: 'add' | 'remove', args: unknown, only: boolean): Promise<{ item: OpItem; jobId?: string }> {
  const r = await createRomJob(ctx.orgId, ctx.userId, deviceId, kind, args);
  if (r.ok) return { item: { source, ok: true }, jobId: r.job.id };
  try { return refuseJob(r.reason); } catch (e) {
    if (!(e instanceof Refused)) throw e;
    if (only || BOARD_WIDE.has(r.reason)) throw e;
    return { item: { source, ok: false, refusal: e.refusal } };
  }
}

const jobOutcome = (items: OpItem[], jobId: string | undefined, jobs: number, written?: string[]): Outcome =>
  ({ kind: 'done', items, ...(written ? { written } : {}), ...(jobId ? { job: { id: jobId, files: jobs, writes: 0 } } : {}) });

async function write(ctx: OpCtx, dir: FsPath, tops: IncomingTop[], _onClash: OnClash, opts: { move?: boolean } = {}): Promise<Outcome> {
  if (dir.segments.length !== 1) refuse('unsupported', 400, 'copy onto a board, not into the board list');
  const board = await findRomBoard(ctx.orgId, dir.segments[0]);
  if (!board) refuse('not_found', 404);
  if (opts.move) refuse('unsupported', 400, 'ROMs are copied, not moved');
  const online = romBoardOnline(board);
  if (!online.ok) refuseJob(online.reason);
  const library = await listRoms(ctx.orgId);
  const items: OpItem[] = [];
  let jobId: string | undefined; let jobs = 0;
  for (const top of tops) {
    const p = parsePath(top.source);
    const rom = p && p.device === 'ROM' && p.segments.length === 1 ? library.find((r) => r.id === p.segments[0]) : null;
    if (!rom) { items.push({ source: top.source, ok: false, refusal: { code: 'unsupported', detail: 'Copy a ROM from ROM:' } }); continue; }
    if (board.romState?.images.some((i) => i.crc === rom.crc32 && i.size === rom.size)) { items.push({ source: top.source, ok: true, skipped: true }); continue; }
    // Only a ROM whose machine is set reaches a board (createRomJob refuses it too).
    if (!rom.busConfirmed) { items.push({ source: top.source, ok: false, refusal: { code: 'unsupported', detail: JOB_WORDS.bus_unconfirmed } }); continue; }
    const r = await queue(ctx, top.source, board.id, 'add', { sha256: rom.sha256, size: rom.size, bus: rom.bus }, tops.length === 1);
    items.push(r.item);
    if (r.jobId) { jobId ??= r.jobId; jobs++; }
  }
  return jobOutcome(items, jobId, jobs, items.filter((i) => i.ok && !i.skipped).map((i) => i.source));
}

async function remove(ctx: OpCtx, sources: string[]): Promise<Outcome> {
  const items: OpItem[] = [];
  let jobId: string | undefined; let jobs = 0;
  for (const source of sources) {
    const p = parsePath(source);
    const im = p ? await imageOf(ctx.orgId, p) : null;
    if (!im) {
      const board = p?.device === 'WIFIROM' && p.segments.length === 1;
      items.push({ source, ok: false, refusal: board ? { code: 'unsupported', detail: 'A board cannot be deleted here' } : { code: 'not_found' } });
      continue;
    }
    const r = await queue(ctx, source, im.board.id, 'remove', { crc: im.crc, size: im.size }, false);
    items.push(r.item);
    if (r.jobId) { jobId ??= r.jobId; jobs++; }
  }
  return jobOutcome(items, jobId, jobs);
}

export const wifiromDriver: VolumeDriver = {
  device: 'WIFIROM',
  list,
  read: async (): Promise<FileBytes | null> => null,
  collect,
  write,
  remove,
  // Nothing leaves a board by a move: its images are fetched (copied) to ROM:, never taken from it.
  mustRemove: async () => refuse('unsupported', 400, 'ROMs are copied, not moved'),
};
