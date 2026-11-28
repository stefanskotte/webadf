// Live ROM job state on Files rows (rom boards, Task 10): the ROM jobs this tab started -- an add onto a board, a remove
// from it, a fetch of a board image into ROM:, a Boot once of a ROM: entry -- drawn on the pane's rows from the board's job list, as NET: draws a
// copy's queue rows on the drawer it is bound for. An add or a fetch is a stand-in row until the board reports the image
// (and the pane has read that); a remove marks the listed row; a Boot once marks its ROM: row ("Booting <name> once…",
// then "Booted <name> once" until it is pruned). A job that failed keeps its row, with why, to try again.
// Pure and client-safe (no @/db).
import { formatPath, parsePath } from '@/lib/files/path';
import type { FsEntry, Listing, RomRowJob } from '@/lib/files/types';
import { jobState } from './card-look';
import { bootedWords, bootingWords, failedWords, fetchingWords, jobFailure, ROW_WORDS } from './job-words';
import type { RomJobView } from './types';

/** A job Files follows: its newest view, the board, and the image it is about as the pane named it. */
export type WatchedRomJob = {
  job: RomJobView;
  boardId: string;
  boardName: string;
  /** The ROM's name as the pane showed it when the job was started. */
  name: string;
  crc: string;
  size: number;
  bus: 16 | 32;
  /** When this tab first saw the job done, failed or expired (its own clock): a listing read after that is up to date. */
  settledSeenAt: number | null;
};

const SETTLED = new Set(['done', 'failed', 'expired']);
/** Which of several Boot onces of one ROM: row (on different boards) its row says: a failure first, then one on its way. */
const BOOT_RANK: Partial<Record<RomRowJob['state'], number>> = { failed: 3, booting: 2, booted: 1 };
const isSettled = (w: WatchedRomJob, now: number) => SETTLED.has(jobState(w.job, now));

/** The boards with a watched job still waiting or on its way: the ones to keep asking (every 3 s, as the card does). */
export function boardsToFollow(watched: WatchedRomJob[], now: number): string[] {
  return [...new Set(watched.filter((w) => !isSettled(w, now)).map((w) => w.boardId))];
}

/**
 * The watched jobs after a read of their boards' job lists (`views`, of any of those boards): each takes its newer view,
 * and one seen settled for the first time gets its moment (`now`); `settled` lists those. A job past the 5-minute expiry
 * settles as expired even when the list no longer holds it. Nothing new: the same array.
 */
export function settle(watched: WatchedRomJob[], views: RomJobView[], now: number): { next: WatchedRomJob[]; settled: WatchedRomJob[] } {
  const byId = new Map(views.map((v) => [v.id, v]));
  const settled: WatchedRomJob[] = [];
  let changed = false;
  const next = watched.map((w) => {
    const v = byId.get(w.job.id);
    const job = v && (v.state !== w.job.state || v.doneAt !== w.job.doneAt || v.error !== w.job.error) ? v : w.job;
    let out = job === w.job ? w : { ...w, job };
    if (out.settledSeenAt === null && isSettled(out, now)) { out = { ...out, settledSeenAt: now }; settled.push(out); }
    if (out !== w) changed = true;
    return out;
  });
  return { next: changed ? next : watched, settled };
}

/** "Failed: <why>" for a watched job that failed or expired; null for one that did not (yet). */
export function romJobFailedWords(w: WatchedRomJob, now: number): string | null {
  const s = jobState(w.job, now);
  return s === 'failed' || s === 'expired' ? failedWords(jobFailure(s, w.job.error, w.job.kind)) : null;
}

/** How long a done job is kept after it settled: the panes have read its place again by then. */
export const DONE_KEEP_MS = 60_000;

/** The watched jobs without the done ones settled over DONE_KEEP_MS ago (failed ones stay until Try again or Dismiss). */
export function pruneDone(watched: WatchedRomJob[], now: number): WatchedRomJob[] {
  const keep = watched.filter((w) => !(w.job.state === 'done' && w.settledSeenAt !== null && now - w.settledSeenAt > DONE_KEEP_MS));
  return keep.length === watched.length ? watched : keep;
}

const keyOf = (crc: string, size: number) => `${crc}-${size}`;
const entryKey = (e: FsEntry) => (e.kind === 'rom' && e.rom?.crc && e.size !== null ? keyOf(e.rom.crc, e.size) : null);

/** What a watched job's row says now in a place; null when it says nothing there (any more). */
function rowJob(w: WatchedRomJob, listed: boolean, upToDate: boolean, now: number): RomRowJob | null {
  const s = jobState(w.job, now);
  const id = w.job.id;
  // A Boot once marks the ROM: row it was started from (no stand-in: the ROM stays in ROM:), done too until pruned.
  if (w.job.kind === 'boot') {
    if (!listed) return null;
    if (s === 'failed' || s === 'expired') return { id, state: 'failed', words: romJobFailedWords(w, now)!, placeholder: false };
    return s === 'done' ? { id, state: 'booted', words: bootedWords(w.name), placeholder: false }
      : { id, state: 'booting', words: bootingWords(w.name), placeholder: false };
  }
  if (s === 'failed' || s === 'expired') {
    // An add or a fetch that failed but whose image is there anyway (the board had it): nothing to say.
    if (w.job.kind !== 'remove' && listed) return null;
    if (w.job.kind === 'remove' && !listed) return null;
    return { id, state: 'failed', words: romJobFailedWords(w, now)!, placeholder: w.job.kind !== 'remove' };
  }
  // Done, and the pane has read its place since: the listing says how it went.
  if (s === 'done' && upToDate) return null;
  if (w.job.kind === 'remove') return listed ? { id, state: 'removing', words: ROW_WORDS.removing, placeholder: false } : null;
  if (listed) return null;
  if (w.job.kind === 'fetch') return { id, state: 'fetching', words: fetchingWords(w.boardName), placeholder: true };
  return s === 'pending'
    ? { id, state: 'waiting', words: ROW_WORDS.waiting, placeholder: true }
    : { id, state: 'copying', words: ROW_WORDS.copying, placeholder: true };
}

/**
 * The listing as a pane draws it with the watched jobs on its rows: on a board (WIFIROM:/<board>) its adds and removes,
 * on ROM: the fetches and the Boot onces. `listedAt`: when this tab read the listing (undefined: the server's first, older than any job).
 * A stand-in row goes after the listed images (an added image lands at the end of the Amiga's menu). Nothing to draw:
 * the same listing.
 */
export function romJobRows(l: Listing | null, watched: WatchedRomJob[], listedAt: number | undefined, now: number): Listing | null {
  if (!l || watched.length === 0) return l;
  const p = parsePath(l.path);
  if (!p) return l;
  const onBoard = p.device === 'WIFIROM' && p.segments.length === 1 ? p.segments[0] : null;
  const inRom = p.device === 'ROM' && p.segments.length === 0;
  const toRom = (w: WatchedRomJob) => w.job.kind === 'fetch' || w.job.kind === 'boot';
  const here = watched.filter((w) => (onBoard !== null ? w.boardId === onBoard && !toRom(w) : inRom ? toRom(w) : false));
  if (here.length === 0) return l;

  const entries = [...l.entries];
  let changed = false;
  let menu = Math.max(0, ...entries.map((e) => e.rom?.menu ?? 0));
  const marked = new Set<number>();   // rows a watched job marked in this pass
  for (const w of here) {
    const k = entries.findIndex((e) => entryKey(e) === keyOf(w.crc, w.size));
    const upToDate = listedAt !== undefined && w.settledSeenAt !== null && listedAt >= w.settledSeenAt;
    const job = rowJob(w, k >= 0, upToDate, now);
    if (!job) continue;
    changed = true;
    if (w.job.kind === 'boot') {
      // Boot onces of one ROM on several boards: each board's button waits while its own is on its way; the row says
      // the one that matters most (a failure, to try again), never dropping it for a later one.
      const e = entries[k];
      const booting = job.state === 'booting' ? [...(e.romBooting ?? []), w.boardId] : e.romBooting;
      const keep = marked.has(k) && e.romJob && (BOOT_RANK[e.romJob.state] ?? 0) >= (BOOT_RANK[job.state] ?? 0);
      entries[k] = { ...e, ...(keep ? {} : { romJob: job }), ...(booting ? { romBooting: booting } : {}) };
      marked.add(k);
      continue;
    }
    if (!job.placeholder) { entries[k] = { ...entries[k], romJob: job }; continue; }
    entries.push({
      name: w.name, kind: 'rom', path: formatPath({ device: p.device, segments: [...p.segments, `job-${w.job.id}`] }),
      size: w.size, date: null, protection: null, comment: null, marks: [],
      rom: { ver: null, rev: null, bus: w.bus, known: false, crc: w.crc, ...(onBoard !== null ? { menu: ++menu } : {}) },
      romJob: job,
    });
  }
  return changed ? { ...l, entries } : l;
}
