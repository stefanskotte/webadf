// src/lib/files/rom-driver.ts
// The ROM: driver (rom boards, Task 7): the org's ROM library, ROM:/<romId>. It lists with where each ROM sits on the
// org's boards, serves the canonical image, takes ROMs from other devices (normalised here, so every layout of one ROM
// is one sha256), renames and deletes. A copy from WIFIROM:/<board>/<crc>-<size> queues a fetch job instead: the
// board sends the image back and it arrives in the library later. Per organisation: nothing of another's is found.
// SERVER ONLY.
import { diskStore } from '@/lib/storage';
import { deleteRom, libraryChanged, listRoms, registerRom, renameRom, RomRegisterError } from '@/lib/rom/library';
import { normaliseRom, RomLayoutError } from '@/lib/rom/layout';
import { createRomJob } from '@/lib/rom/jobs';
import { bootOnceBoards } from '@/lib/rom/card-look';
import type { RomRow } from '@/lib/rom/types';
import { formatPath, parsePath, type FsPath } from './path';
import {
  refuse, Refused, type FileBytes, type FsCtx, type IncomingItem, type IncomingTop, type OnClash, type OpCtx, type OpItem,
  type Outcome, type VolumeDriver,
} from './driver';
import { BOARD_WIDE, imageOf, keyMark, listRomBoards, refuseJob, startupKeyOf } from './rom-files';
import type { Crumb, FsEntry, Listing, Refusal } from './types';

const ROOT: Crumb = { label: 'ROM:', path: 'ROM:' };
const romPath = (id: string) => formatPath({ device: 'ROM', segments: [id] });
const count = (n: number, word: string) => `${n} ${word}${n === 1 ? '' : 's'}`;
export const downloadName = (r: RomRow) => `${r.name}.rom`;

async function list(ctx: FsCtx, p: FsPath): Promise<Listing | null> {
  if (p.segments.length) return null;   // a ROM is a file
  const [rows, boards] = await Promise.all([listRoms(ctx.orgId), listRomBoards(ctx.orgId)]);
  const now = Date.now();
  const entries = rows.map((r): FsEntry => ({
    name: r.name, kind: 'rom', path: romPath(r.id), size: r.size, date: r.createdAt, protection: null, comment: null, marks: [],
    rom: { ver: r.ver, rev: r.rev, bus: r.bus, busConfirmed: r.busConfirmed, known: true, crc: r.crc32, sha256: r.sha256,
      onBoards: boards.filter((b) => b.romState?.images.some((i) => i.crc === r.crc32 && i.size === r.size)).map((b) => {
        const key = startupKeyOf(b, { crc: r.crc32, size: r.size });
        return key ? `${b.name} (${keyMark(key)})` : b.name;   // "on wifirom (F3)": the key handed out there
      }),
      // Boot once on <board>: each board of its bus that can restart into it now (16-bit, taking jobs).
      bootOn: bootOnceBoards(r, boards, now) },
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

type RomFile = { name: string; bytes: Uint8Array };

/** One incoming top as a single file with its bytes, or the item that refuses it. */
async function fileOf(top: IncomingTop): Promise<RomFile | OpItem> {
  const files = top.items.filter((i) => i.kind === 'file');
  if (top.items.some((i) => i.kind === 'dir') || files.length !== 1) {
    return { source: top.source, ok: false, refusal: { code: 'unsupported', detail: 'One ROM file at a time, or the two halves of a split ROM' } };
  }
  const f = files[0];
  try {
    const bytes = f.bytes ?? await diskStore.read(f.sha256!).catch((): never => refuse('blob_unavailable', 503));
    return { name: f.rel[f.rel.length - 1], bytes };
  } catch (e) {
    if (e instanceof Refused) return { source: top.source, ok: false, refusal: e.refusal };
    throw e;
  }
}

/** What an added ROM's item says: skipped when ROM: had it already, the normaliser's warnings as its note. */
function added(source: string, existed: boolean, warnings: string[]): OpItem {
  const note = [...(existed ? ['already in ROM:'] : []), ...warnings].join('; ');
  return { source, ok: true, ...(existed ? { skipped: true as const } : {}), ...(note ? { note } : {}) };
}

/** Files brought into the library: normalised here (registerRom), stored by the canonical hash, registered. */
async function addFiles(ctx: FsCtx, sources: string[], files: RomFile[]): Promise<OpItem[]> {
  try {
    // notify: false -- write() sends the boot menus once for the whole operation.
    const { existed, warnings } = await registerRom(ctx.orgId, ctx.userId, { files, sourceName: files.map((f) => f.name).join(' + '), notify: false });
    return sources.map((s) => added(s, existed, warnings));
  } catch (e) {
    if (e instanceof Refused) return sources.map((source) => ({ source, ok: false, refusal: e.refusal }));
    const refusal = refusalOf(e);
    if (!refusal) throw e;
    return sources.map((source) => ({ source, ok: false, refusal }));
  }
}

/**
 * The incoming files (not board images): two single files of the same size are tried as a split pair first (each
 * half alone is no Kickstart); if they are not one, each goes on its own, as any other count does. A single file that
 * is no Kickstart in any layout is refused with the reason (normaliseRom strict), never kept as a junk ROM.
 */
async function addAll(ctx: FsCtx, tops: IncomingTop[]): Promise<Map<string, OpItem>> {
  const out = new Map<string, OpItem>();
  const got = await Promise.all(tops.map(fileOf));
  const ready: Array<{ source: string; file: RomFile }> = [];
  got.forEach((g, i) => { if ('bytes' in g) ready.push({ source: tops[i].source, file: g }); else out.set(tops[i].source, g); });
  if (tops.length === 2 && ready.length === 2 && ready[0].file.bytes.length === ready[1].file.bytes.length) {
    try {
      // A pair the normaliser cannot join throws before anything is stored: then each is tried alone below.
      normaliseRom(ready.map((r) => r.file), { strict: true });
      const items = await addFiles(ctx, ready.map((r) => r.source), ready.map((r) => r.file));
      items.forEach((it) => out.set(it.source, it));
      return out;
    } catch (e) {
      if (!(e instanceof RomLayoutError)) throw e;
    }
  }
  for (const r of ready) out.set(r.source, (await addFiles(ctx, [r.source], [r.file]))[0]);
  return out;
}

/**
 * A copy out of a board image: a fetch job; the image reaches the library when the board sends it. One ROM: has
 * already (same crc and size) is skipped, said as "already in ROM:" -- no pointless fetch.
 */
async function fetchFrom(ctx: OpCtx, top: IncomingTop, library: RomRow[]): Promise<{ item: OpItem; jobId?: string }> {
  const p = parsePath(top.source);
  const im = p ? await imageOf(ctx.orgId, p) : null;
  if (!im) return { item: { source: top.source, ok: false, refusal: { code: 'not_found' } } };
  if (library.some((r) => r.crc32 === im.crc && r.size === im.size)) {
    return { item: { source: top.source, ok: true, skipped: true, note: 'already in ROM:' } };
  }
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
  const fromBoard = (t: IncomingTop) => parsePath(t.source)?.device === 'WIFIROM';
  const byFile = await addAll(ctx, tops.filter((t) => !fromBoard(t)));
  const library = tops.some(fromBoard) ? await listRoms(ctx.orgId) : [];
  const items: OpItem[] = [];
  let jobId: string | undefined; let jobs = 0;
  for (const top of tops) {
    if (fromBoard(top)) {
      const r = await fetchFrom(ctx, top, library);
      items.push(r.item);
      if (r.jobId) { jobId ??= r.jobId; jobs++; }
    } else items.push(byFile.get(top.source)!);
  }
  const written = items.filter((i) => i.ok && !('skipped' in i && i.skipped)).map((i) => i.source);
  // ROMs new to the library (not board fetches: those arrive later, through the copy-back): one menu re-send per board.
  if (items.some((i, n) => !fromBoard(tops[n]) && i.ok && !('skipped' in i && i.skipped))) await libraryChanged(ctx.orgId);
  return { kind: 'done', items, written, ...(jobId ? { job: { id: jobId, files: jobs, writes: 0 } } : {}) };
}

async function remove(ctx: OpCtx, sources: string[]): Promise<Outcome> {
  const items: OpItem[] = [];
  for (const source of sources) {
    const p = parsePath(source);
    const rom = p ? await romOf(ctx, p) : null;
    if (!rom) { items.push({ source, ok: false, refusal: { code: 'not_found' } }); continue; }
    items.push(await deleteRom(ctx.orgId, rom.id, { notify: false }) ? { source, ok: true } : { source, ok: false, refusal: { code: 'not_found' } });
  }
  if (items.some((i) => i.ok)) await libraryChanged(ctx.orgId);   // once for the whole operation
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
