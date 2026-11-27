// src/lib/files/driver.ts
// The seam between the Files engine and a device's storage (spec 2026-10-29 §3, increment 2): one VolumeDriver per
// device (LIBRARY:, STASH:, later NET:). ops.ts dispatches by the path's device; the routes list and read through the
// driver. A driver refuses by throwing Refused, so BlobUnavailableError never leaves LIBRARY's driver. SERVER ONLY.
import { amigaNameProblem, AMIGA_COMMENT_MAX, type Device, type FsPath } from './path';
import type { Listing, Refusal, RefusalCode } from './types';
import type { OpVersion } from './edit-rules';

export type FsCtx = { orgId: string; userId: string | null };
/** The caller's context while an op runs, collecting every history version its edits save. */
export type OpCtx = FsCtx & { versions: OpVersion[] };
export type OnClash = 'ask' | 'replace' | 'skip' | 'keep-both';
/**
 * `skipped`: a clash answered Skip left the item as it was (nothing written, a move's source kept). `name`: what to call
 * a failed item when its source's last segment is no name (a library disk's path ends in its id).
 */
/** `note`: what a done or skipped item adds for the person (a ROM's normaliser warnings, "already in ROM:"). */
export type OpItem = { source: string; ok: true; skipped?: true; note?: string } | { source: string; ok: false; refusal: Refusal; name?: string };
export type Clash = { source: string; name: string; dest: string };
/** A disk image Add to library placed (Task 5). */
export type Added = { source: string; gameId: string; diskId: string };
/**
 * `written`: the sources a write actually placed (not skipped, not refused). A move between devices removes only these
 * (ruling 1); runOp does not pass it on. `queued`: how many files a copy into NET:/<board> queued (increment 3, C3), a
 * folder being several, so the pane can say "Queued 3 files". `fetching`: a copy out of a NET: volume (spec 2026-10-30
 * §4.5): the fetch id its progress is read by, and how many files it asked the Amiga for. `job`: an operation that changes
 * the Amiga's own disks (NET: volumes phase 2, spec 2026-10-31 §4.1): its id (the progress of its requests and queue
 * rows, plus its gets when it fetches too), how many files it copies onto a volume and how many one-line writes it made.
 * A clashes answer's `sources`: every source the op acts on, when that is not what was asked (a title stands for its
 * disks, spec 2026-11-02): the clashes name those, so the answers must be kept against them, not against the title.
 */
export type Outcome =
  | { kind: 'done'; items: OpItem[]; added?: Added[]; written?: string[]; queued?: number; fetching?: { id: string; files: number };
    job?: { id: string; files: number; writes: number } }
  | { kind: 'clashes'; clashes: Clash[]; sources?: string[] };
export type FileBytes = { name: string; bytes: Uint8Array; date: Date | null; protection: string; comment: string | null };
/**
 * One entry of a copy, a folder before what it holds; rel[0] is the copied entry's own name. `sha256` when the bytes are
 * already in diskStore, then `size` says how many there are, so a writer can refuse what does not fit before reading
 * them (ruling 13). `id`: what the entry was on its own device when collected (a STASH: row id, a LIBRARY: header
 * block), so a move's remove can tell the original from something made in its place since.
 */
export type IncomingItem = {
  rel: string[]; kind: 'file' | 'dir'; bytes?: Uint8Array; sha256?: string; size?: number; id?: string;
  date: Date | null; protection: number; comment: string | null;
};
export type IncomingTop = { source: string; items: IncomingItem[] };
export type CopyMove = { op: 'copy' | 'move'; sources: string[]; dest: string; onClash: OnClash };

/** A refusal thrown from anywhere below runOp; runOp (or a per-item catch) turns it into a result. */
export class Refused extends Error {
  constructor(readonly refusal: Refusal, readonly status: number) { super(refusal.code); }
}
/**
 * NET: volumes (spec 2026-10-30 §4.4): a listing the board's Amiga has been asked for and not answered yet. The list
 * route answers it 202 with the label ("Reading Work:Programs from A500…"); the pane asks again.
 */
export class Pending extends Error {
  /**
   * `alive`: the request shows life the pane cannot see -- it waits behind a copy the board is moving, or its answer is
   * arriving in pieces (A500 bench 2026-10-31) -- so the pane does not give up on it.
   */
  constructor(readonly label: string, readonly alive = false) { super('pending'); }
}
export function refuse(code: RefusalCode, status: number, detail?: string): never {
  throw new Refused(detail ? { code, detail } : { code }, status);
}

export function checkName(name: string): void {
  const problem = amigaNameProblem(name);
  if (problem) refuse('bad_name', 400, problem);
}

/** adffs stores a comment's characters as bytes, so the engine is the one place that keeps them Latin-1. */
export function checkComment(comment: string): void {
  if (comment.length > AMIGA_COMMENT_MAX) refuse('comment_too_long', 400, `at most ${AMIGA_COMMENT_MAX} characters`);
  if (/[^\x20-\x7E\xA0-\xFF]/.test(comment)) refuse('bad_name', 400, 'comment');
}

export { keepBothName } from './stash-paths';

export const REMOVE_FAILED = 'copied, but the original could not be removed';

export function groupBy<T, K>(xs: T[], key: (x: T) => K): Map<K, T[]> {
  const m = new Map<K, T[]>();
  for (const x of xs) m.set(key(x), [...(m.get(key(x)) ?? []), x]);
  return m;
}

export const skippedItem = (source: string): OpItem => ({ source, ok: true, skipped: true });

/** Run `fn` for one item; a refusal becomes that item's result instead of the whole op's. */
export function itemResult(source: string, fn: () => void): OpItem {
  try { fn(); return { source, ok: true }; } catch (e) {
    if (e instanceof Refused) return { source, ok: false, refusal: e.refusal };
    throw e;
  }
}

export interface VolumeDriver {
  readonly device: Device;
  /**
   * null = not found (404). `fresh`: NET: volumes ask the Amiga again rather than reuse a remembered answer (Refresh).
   * `follow`: a pane watching a copy arrive: the newest answer however old, with today's rows on it, and no new ask.
   */
  list(ctx: FsCtx, p: FsPath, opts?: { fresh?: boolean; follow?: boolean }): Promise<Listing | null>;
  read(ctx: FsCtx, p: FsPath): Promise<FileBytes | null>;              // a file's bytes + meta; null for a folder or not found
  collect(ctx: FsCtx, p: FsPath): Promise<IncomingItem[] | null>;      // one entry walked, for a copy to another device
  within?(ctx: OpCtx, req: CopyMove): Promise<Outcome>;                // copy/move with every source and the dest on this device
  /** `move`: the write is a move's first half (NET: a copy onto a volume removes the sources itself once delivered). */
  write?(ctx: OpCtx, dir: FsPath, tops: IncomingTop[], onClash: OnClash, opts?: { move?: boolean }): Promise<Outcome>;   // absent = read-only device
  /** With `unchanged`, a source is removed only while it is still exactly what was collected (a move's second half). */
  remove?(ctx: OpCtx, sources: string[], unchanged?: ReadonlyMap<string, IncomingItem[]>): Promise<Outcome>;
  /** Refuses (throws) unless every source could be removed now: what a move between devices asks before it writes. */
  mustRemove?(ctx: FsCtx, sources: string[]): Promise<void>;
  makedir?(ctx: OpCtx, dir: FsPath, name: string): Promise<Outcome>;
  rename?(ctx: OpCtx, source: string, name: string): Promise<Outcome>;
  setMeta?(ctx: OpCtx, sources: string[], meta: { protection?: number; comment?: string }): Promise<Outcome>;
}
