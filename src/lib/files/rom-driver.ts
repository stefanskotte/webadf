// src/lib/files/rom-driver.ts
// The ROM: driver (rom boards, Task 7): the org's ROM library, ROM:/<romId>. It lists with where each ROM sits on the
// org's boards, serves the canonical image, takes ROMs from other devices (normalised here, so every layout of one ROM
// is one sha256), renames and deletes. A copy from WIFIROM:/<board>/<crc>-<size> queues a fetch job instead: the
// board sends the image back and it arrives in the library later. Per organisation: nothing of another's is found.
// SERVER ONLY.
import { createHash } from 'node:crypto';
import { diskStore } from '@/lib/storage';
import { deleteRom, listRoms, registerRom, renameRom, RomRegisterError } from '@/lib/rom/library';
import { normaliseRom, RomLayoutError } from '@/lib/rom/layout';
import { createRomJob } from '@/lib/rom/jobs';
import type { RomRow } from '@/lib/rom/types';
import { formatPath, parsePath, type FsPath } from './path';
import {
  refuse, Refused, type FileBytes, type FsCtx, type IncomingItem, type IncomingTop, type OnClash, type OpCtx, type OpItem,
  type Outcome, type VolumeDriver,
} from './driver';
import { BOARD_WIDE, imageOf, listRomBoards, refuseJob } from './rom-files';
import type { Crumb, FsEntry, Listing, Refusal } from './types';

const ROOT: Crumb = { label: 'ROM:', path: 'ROM:' };
const romPath = (id: string) => formatPath({ device: 'ROM', segments: [id] });
const count = (n: number, word: string) => `${n} ${word}${n === 1 ? '' : 's'}`;
export const downloadName = (r: RomRow) => `${r.name}.rom`;

async function list(ctx: FsCtx, p: FsPath): Promise<Listing | null> {
  if (p.segments.length) return null;   // a ROM is a file
  const [rows, boards] = await Promise.all([listRoms(ctx.orgId), listRomBoards(ctx.orgId)]);
  const entries = rows.map((r): FsEntry => ({
    name: r.name, kind: 'rom', path: romPath(r.id), size: r.size, date: r.createdAt, protection: null, comment: null, marks: [],
    rom: { ver: r.ver, rev: r.rev, bus: r.bus, known: true,
      onBoards: boards.filter((b) => b.romState?.images.some((i) => i.crc === r.crc32 && i.size === r.size)).map((b) => b.name) },
  }));
  return { path: 'ROM:', crumbs: [ROOT], entries, writable: true, readOnlyReason: null, disk: null, meta: count(rows.length, 'ROM') };
}

async function romOf(ctx: FsCtx, p: FsPath): Promise<RomRow | null> {
  if (p.device !== 'ROM' || p.segments.length !== 1) return null;
  return (await listRoms(ctx.orgId)).find((r) => r.id === p.segments[0]) ?? null;
}

async function read(ctx: FsCtx, p: FsPath): Promise<FileBytes | null> {
  const r = await romOf(ctx, p);
  if (!r) return null;
  const bytes = await diskStore.read(r.sha256).catch((): never => refuse('blob_unavailable', 503));
  return { name: downloadName(r), bytes, date: new Date(r.createdAt), protection: '', comment: null };
}

async function collect(ctx: FsCtx, p: FsPath): Promise<IncomingItem[] | null> {
  const r = await romOf(ctx, p);
  if (!r) return null;
  return [{ rel: [downloadName(r)], kind: 'file', sha256: r.sha256, size: r.size, id: r.id, date: new Date(r.createdAt), protection: 0, comment: null }];
}

/** What a failed ROM says: a layout nobody recognises, or a library refusal; null for anything else (a bug, rethrown). */
function refusalOf(e: unknown): Refusal | null {
  if (e instanceof RomLayoutError) return { code: 'not_a_disk_image', detail: e.message };
  if (e instanceof RomRegisterError) {
    const words = e.code === 'size_not_rom' ? 'Not a Kickstart ROM size (256 KB or 512 KB)' : 'The ROM could not be stored; try again';
    return { code: 'not_a_disk_image', detail: words };
  }
  return null;
}

/** One file brought into the library: normalised, stored by its canonical hash, registered. `skipped`: already there. */
async function addFile(ctx: FsCtx, top: IncomingTop): Promise<OpItem> {
  const files = top.items.filter((i) => i.kind === 'file');
  if (top.items.some((i) => i.kind === 'dir') || files.length !== 1) {
    return { source: top.source, ok: false, refusal: { code: 'unsupported', detail: 'One ROM file at a time; drop a pair of halves in the ROM: pane' } };
  }
  const f = files[0];
  try {
    const bytes = f.bytes ?? await diskStore.read(f.sha256!).catch((): never => refuse('blob_unavailable', 503));
    const name = f.rel[f.rel.length - 1];
    const { image } = normaliseRom([{ name, bytes }]);
    const sha256 = sha256Hex(image);
    await diskStore.put(sha256, image);
    const { existed } = await registerRom(ctx.orgId, ctx.userId, { sha256, size: image.length, sourceName: name });
    return existed ? { source: top.source, ok: true, skipped: true } : { source: top.source, ok: true };
  } catch (e) {
    if (e instanceof Refused) return { source: top.source, ok: false, refusal: e.refusal };
    const refusal = refusalOf(e);
    if (!refusal) throw e;
    return { source: top.source, ok: false, refusal };
  }
}

const sha256Hex = (bytes: Uint8Array) => createHash('sha256').update(bytes).digest('hex');

/** A copy out of a board image: a fetch job; the image reaches the library when the board sends it. */
async function fetchFrom(ctx: OpCtx, top: IncomingTop): Promise<{ item: OpItem; jobId?: string }> {
  const p = parsePath(top.source);
  const im = p ? await imageOf(ctx.orgId, p) : null;
  if (!im) return { item: { source: top.source, ok: false, refusal: { code: 'not_found' } } };
  const r = await createRomJob(ctx.orgId, ctx.userId, im.board.id, 'fetch', { crc: im.crc, size: im.size });
  if (r.ok) return { item: { source: top.source, ok: true }, jobId: r.job.id };
  try { return refuseJob(r.reason); } catch (e) {
    if (e instanceof Refused) { if (BOARD_WIDE.has(r.reason)) throw e; return { item: { source: top.source, ok: false, refusal: e.refusal } }; }
    throw e;
  }
}

async function write(ctx: OpCtx, dir: FsPath, tops: IncomingTop[], _onClash: OnClash, opts: { move?: boolean } = {}): Promise<Outcome> {
  if (dir.segments.length) refuse('not_found', 404);
  if (opts.move) refuse('unsupported', 400, 'ROMs are copied, not moved');
  const items: OpItem[] = [];
  let jobId: string | undefined; let jobs = 0;
  for (const top of tops) {
    if (parsePath(top.source)?.device === 'WIFIROM') {
      const r = await fetchFrom(ctx, top);
      items.push(r.item);
      if (r.jobId) { jobId ??= r.jobId; jobs++; }
    } else items.push(await addFile(ctx, top));
  }
  const written = items.filter((i) => i.ok && !('skipped' in i && i.skipped)).map((i) => i.source);
  return { kind: 'done', items, written, ...(jobId ? { job: { id: jobId, files: jobs, writes: 0 } } : {}) };
}

async function remove(ctx: OpCtx, sources: string[]): Promise<Outcome> {
  const items: OpItem[] = [];
  for (const source of sources) {
    const p = parsePath(source);
    const rom = p ? await romOf(ctx, p) : null;
    if (!rom) { items.push({ source, ok: false, refusal: { code: 'not_found' } }); continue; }
    items.push(await deleteRom(ctx.orgId, rom.id) ? { source, ok: true } : { source, ok: false, refusal: { code: 'not_found' } });
  }
  return { kind: 'done', items };
}

async function rename(ctx: OpCtx, source: string, name: string): Promise<Outcome> {
  const p = parsePath(source);
  const rom = p ? await romOf(ctx, p) : null;
  if (!rom) refuse('not_found', 404);
  const n = name.trim();
  if (!n) refuse('bad_name', 400, 'a name is needed');
  if (n.length > 64) refuse('bad_name', 400, 'at most 64 characters');
  if (/[\u0000-\u001f\u007f/]/.test(n)) refuse('bad_name', 400, 'no slashes or control characters');
  if (!await renameRom(ctx.orgId, rom.id, n)) refuse('not_found', 404);
  return { kind: 'done', items: [{ source, ok: true }] };
}

export const romDriver: VolumeDriver = {
  device: 'ROM',
  list, read, collect, write, remove, rename,
  mustRemove: async (ctx, sources) => {
    for (const s of sources) { const p = parsePath(s); if (!p || !await romOf(ctx, p)) refuse('not_found', 404); }
  },
};
