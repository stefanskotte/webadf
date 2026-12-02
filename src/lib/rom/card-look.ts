// What the ROM board card says (rom-board-card.tsx): names, the header line, whether the board can take jobs, the
// jobs in flight, the restart offer and the Arrange bar's words. Pure and client-safe (no @/db).
import { KNOWN_ROMS } from './known-roms';
import type { ArrangeDraft, RomRef } from './arrange';
import type { RomImage, RomState } from './state';
import { ROM_JOB_EXPIRY_MS, type RomJobView, type RomRow } from './types';
import { JOB_WORDS, bootedWords, bootingWords, jobFailure } from './job-words';

/** How long after a job settled its problem strip or restart offer still shows (an old one is history, not news). */
export const SETTLED_NEWS_MS = 60 * 60_000;
const settledAt = (j: RomJobView) => Date.parse(j.doneAt ?? j.createdAt);

/** A board counts as online when it polled within this long (board.ts ROM_ONLINE_MS, which imports @/db). */
const ONLINE_MS = 60_000;

const key = (r: { crc: string; size: number }) => `${r.crc}-${r.size}`;

/** The ROM: row for an image on a board (crc + size), if the library has it. */
export function libraryRomOf(img: RomRef, library: RomRow[]): RomRow | null {
  return library.find((r) => r.crc32 === img.crc && r.size === img.size) ?? null;
}

/** An image's name: its ROM: name, else a known Kickstart, else its version, else its crc. */
export function romImageName(img: RomRef & { ver?: number | null; rev?: number | null }, library: RomRow[]): string {
  const lib = libraryRomOf(img, library);
  if (lib) return lib.name;
  const known = KNOWN_ROMS[img.crc];
  if (known) return known.name;
  if (img.ver != null && img.rev != null) return `Kickstart ${img.ver}.${img.rev}`;
  return `Unknown ROM (${img.crc})`;
}

export function romVersion(img: { ver: number | null; rev: number | null }): string {
  return img.ver != null && img.rev != null ? `${img.ver}.${img.rev}` : '—';
}

export type RomBoardStatus =
  | { ok: true }
  | { ok: false; reason: 'offline' | 'no_report' | 'amiga_off' | 'adapter_error'; words: string };

/**
 * The server's rule (board.ts romBoardOnline): polled within 60 s, a status report, and every adapter "ok"; an adapter
 * in "error" says so rather than "Amiga is off". The words are the job refusals' (JOB_WORDS).
 */
export function romBoardStatus(lastSeenAt: Date | null, state: RomState | null, now: number): RomBoardStatus {
  if (!lastSeenAt || now - lastSeenAt.getTime() > ONLINE_MS) return { ok: false, reason: 'offline', words: JOB_WORDS.offline };
  if (!state) return { ok: false, reason: 'no_report', words: JOB_WORDS.no_report };
  // An adapter taking new firmware ("updating NN%", staged over the link) answers the watch late or not at all: that is
  // its update, said by the firmware line, not a fault (bench 2026-11-30: the card said "isn't answering properly"
  // during a staging). Its port counts as ok here.
  const updating = (i: number) => /^updating\b/.test(state.adapterFwState?.[i] ?? '');
  const a = state.adapters.map((x, i) => (x === 'error' && updating(i) ? 'ok' : x));
  if (a.includes('error')) return { ok: false, reason: 'adapter_error', words: JOB_WORDS.adapter_error };
  if (a.length === 0 || a.some((x) => x !== 'ok')) return { ok: false, reason: 'amiga_off', words: JOB_WORDS.amiga_off };
  return { ok: true };
}

/** "Running Kickstart 3.1 · ★ Kickstart 3.2 · 16-bit · 1 adapter" ("Running Kickstart 3.1 ★ · …" when it is the default). */
export function romHeaderLine(state: RomState, library: RomRow[]): string {
  const run = state.images[state.running];
  const def = state.images[state.default];
  const n = state.adapters.length;
  // Running the default (the usual case): "Running Kickstart 3.1 ★", said once.
  const same = run && def && state.running === state.default;
  return [
    run ? `Running ${romImageName(run, library)}${same ? ' ★' : ''}` : 'Nothing running',
    def && !same ? `★ ${romImageName(def, library)}` : null,
    `${state.bus}-bit`,
    `${n} adapter${n === 1 ? '' : 's'}`,
  ].filter((x): x is string => x !== null).join(' · ');
}

/** "7.1 MB free", "512 KB free". */
export function freeWords(bytes: number): string {
  return bytes >= 1024 * 1024 ? `${(bytes / (1024 * 1024)).toFixed(1)} MB free` : `${Math.floor(bytes / 1024)} KB free`;
}

/** A job's state as the card shows it: one still waiting past the expiry is expired (as listRomJobs reads it). */
export function jobState(j: RomJobView, now: number): RomJobView['state'] {
  if ((j.state === 'pending' || j.state === 'sent') && now - Date.parse(j.createdAt) > ROM_JOB_EXPIRY_MS) return 'expired';
  return j.state;
}

/** The jobs still on their way, oldest first. */
export function activeJobs(jobs: RomJobView[], now: number): RomJobView[] {
  return jobs.filter((j) => { const s = jobState(j, now); return s === 'pending' || s === 'sent'; })
    .sort((a, b) => a.seq - b.seq);
}

/** The image a job is about (remove, restart, fetch carry crc + size; add a sha256 from ROM:). */
export function jobImage(j: RomJobView, library: RomRow[]): RomRef | null {
  const a = (j.args ?? {}) as Record<string, unknown>;
  if (typeof a.crc === 'string' && typeof a.size === 'number') return { crc: a.crc, size: a.size };
  if (typeof a.sha256 === 'string') {
    const r = library.find((x) => x.sha256 === a.sha256);
    return r ? { crc: r.crc32, size: r.size } : null;
  }
  return null;
}

function jobName(j: RomJobView, library: RomRow[]): string {
  const a = (j.args ?? {}) as Record<string, unknown>;
  if (typeof a.sha256 === 'string') return library.find((x) => x.sha256 === a.sha256)?.name ?? 'the ROM';
  const im = jobImage(j, library);
  return im ? romImageName(im, library) : 'the ROM';
}

/**
 * What a job in flight says: "Adding Kickstart 3.2…". `wait`: the board's jobWait (its image buffer busy for now: a
 * firmware update or a quick boot store has it), which says so for that job.
 */
export function jobDoing(j: RomJobView, library: RomRow[], wait?: { seq: number; why: string } | null): string {
  const doing = jobDoingWords(j, library);
  if (wait && wait.seq === j.seq && (j.state === 'pending' || j.state === 'sent')) {
    return `${doing.replace(/…$/, '')}: waiting for the board's memory (a firmware update or quick boot has it)…`;
  }
  return doing;
}

function jobDoingWords(j: RomJobView, library: RomRow[]): string {
  const a = (j.args ?? {}) as Record<string, unknown>;
  switch (j.kind) {
    case 'add': return `Adding ${jobName(j, library)}…`;
    case 'remove': return 'Removing…';
    case 'restart': return a.menu ? 'Opening the boot menu on the Amiga…' : 'Restarting…';
    case 'arrange': return 'Saving to adapter…';
    case 'fetch': return 'Copying to ROM:…';
    case 'menu': return 'Saving the boot menu to the adapter…';
    case 'boot': return bootingWords(jobName(j, library));
    case 'fwadapter': return 'Updating the adapters…';
    case 'rescue': return `Rescuing adapter ${String(a.port ?? '').toUpperCase()}…`;
  }
}

/** The newest job a person asked for: the system's own menu re-send after an add does not count (it must not bury the add). */
const newestAsked = (jobs: RomJobView[]) => [...jobs].filter((j) => !(j.kind === 'menu' && j.auto)).sort((a, b) => b.seq - a.seq)[0];

/**
 * The newest job a person asked for when it failed or expired within the hour (with what it says, to try again); else
 * null. The system's own menu re-sends (after an add, after a ROM: change) never count: one queued by a library change
 * elsewhere must neither hide a failed job nor show a problem of its own on a board nobody touched.
 */
export function jobProblem(jobs: RomJobView[], library: RomRow[], now: number): { job: RomJobView; words: string } | null {
  const newest = newestAsked(jobs);
  if (!newest) return null;
  const s = jobState(newest, now);
  if (s !== 'failed' && s !== 'expired') return null;
  // An expired job has no doneAt until the poll writes it: its expiry is createdAt + 5 min.
  const at = newest.doneAt ? Date.parse(newest.doneAt) : Date.parse(newest.createdAt) + ROM_JOB_EXPIRY_MS;
  if (now - at > SETTLED_NEWS_MS) return null;
  const a = (newest.args ?? {}) as Record<string, unknown>;
  const what = {
    add: `Adding ${jobName(newest, library)}`, remove: `Removing ${jobName(newest, library)}`,
    restart: a.menu ? 'Opening the boot menu' : `Restarting into ${jobName(newest, library)}`,
    arrange: 'Saving the order', menu: 'Saving the boot menu', fetch: `Copying ${jobName(newest, library)} to ROM:`,
    boot: `Booting ${jobName(newest, library)} once`,
    fwadapter: 'Updating the adapters',
    rescue: `Rescuing adapter ${String(a.port ?? '').toUpperCase()}`,
  }[newest.kind];
  const why = jobFailure(s, newest.error, newest.kind);
  return { job: newest, words: `${what} did not work: ${why}.` };
}

/**
 * After an add is done: the image to offer a restart into, while it is the newest job (done within the hour), the board
 * still has it and is not already running it, and it is not 32-bit (restart comes later there). Null otherwise.
 */
export function restartOffer(
  jobs: RomJobView[], state: RomState, library: RomRow[], now: number,
): { job: RomJobView; image: RomImage; name: string } | null {
  if (state.bus === 32) return null;
  const newest = newestAsked(jobs);
  if (!newest || newest.kind !== 'add' || newest.state !== 'done') return null;
  if (now - settledAt(newest) > SETTLED_NEWS_MS) return null;
  const ref = jobImage(newest, library);
  if (!ref) return null;
  const i = state.images.findIndex((im) => key(im) === key(ref));
  if (i < 0 || i === state.running) return null;
  return { job: newest, image: state.images[i], name: romImageName(state.images[i], library) };
}

/** After a Boot once is done: "Booted Kickstart 3.2 once", while it is the newest job asked for (done within the hour). */
export function bootDone(jobs: RomJobView[], library: RomRow[], now: number): { job: RomJobView; words: string } | null {
  const newest = newestAsked(jobs);
  if (!newest || newest.kind !== 'boot' || newest.state !== 'done') return null;
  if (now - settledAt(newest) > SETTLED_NEWS_MS) return null;
  return { job: newest, words: bootedWords(jobName(newest, library)) };
}

/** The Arrange bar's words: "Kickstart 3.2.1 moved to 2 · ★ Kickstart 3.2.1 becomes the default". */
export function describeDraft(d: ArrangeDraft, state: RomState, library: RomRow[]): string {
  const name = (r: RomRef) => romImageName(state.images.find((im) => key(im) === key(r)) ?? r, library);
  const parts: string[] = [];
  const base = d.base.order.map(key);
  const now = d.order.map(key);
  if (base.join() !== now.join()) {
    // One entry moved: the lists agree once it is taken out of both.
    const moved = d.order.find((r, i) => {
      const k = key(r);
      if (base.indexOf(k) === i) return false;
      return base.filter((x) => x !== k).join() === now.filter((x) => x !== k).join();
    });
    parts.push(moved ? `${name(moved)} moved to ${now.indexOf(key(moved)) + 1}` : 'Order changed');
  }
  const was = d.base.default ? key(d.base.default) : null;
  if (d.default && key(d.default) !== was) parts.push(`★ ${name(d.default)} becomes the default`);
  return parts.join(' · ');
}

/** The most images an adapter holds (adapter_link.h LINK_MAX_IMAGES). */
const MAX_IMAGES = 32;

/**
 * Whether a once image of `size` fits, as the main board decides it (rom_jobs.c has_room): free room first; else the
 * room of the once images the adapter deletes before a once upload (every one but the running one). With the table full
 * `free` says nothing about the space, so the board is left to decide (it answers "no room" if need be).
 */
export function bootFits(state: Pick<RomState, 'free' | 'images' | 'running'>, size: number): boolean {
  if (state.free >= size) return true;
  const dropped = state.images.filter((im, i) => im.once && i !== state.running);
  if (dropped.length === 0) return false;
  return state.images.length >= MAX_IMAGES || state.free + dropped.reduce((n, im) => n + im.size, 0) >= size;
}

export type PickerRom = { rom: RomRow; onBoard: boolean; fits: boolean; bootFits: boolean; unset: boolean };

/**
 * The Add from ROM: picker: every ROM: entry confirmed for this board's bus (a ROM for the other width is not shown),
 * whether the board holds it already (no Add then), whether an Add fits, and whether a Boot once fits (one the board
 * holds just restarts into it). Boot once is offered on each (16-bit boards). Then every ROM whose machine is not set
 * yet (`unset`: its bus only guessed, whatever the guess), never actionable: the card greys it and points to ROM:.
 */
export function pickerRoms(state: RomState, library: RomRow[]): PickerRom[] {
  const on = new Set(state.images.map(key));
  const ok = library.filter((r) => r.busConfirmed && r.bus === state.bus).map((rom) => {
    const onBoard = on.has(`${rom.crc32}-${rom.size}`);
    return { rom, onBoard, fits: onBoard || rom.size <= state.free, bootFits: onBoard || bootFits(state, rom.size), unset: false };
  });
  const unset = library.filter((r) => !r.busConfirmed)
    .map((rom) => ({ rom, onBoard: on.has(`${rom.crc32}-${rom.size}`), fits: false, bootFits: false, unset: true }));
  return [...ok, ...unset];
}

/** A picker row whose machine is not set (pickerRoms `unset`). */
export const PICKER_UNSET_WORDS = 'machine not set';

/** What the picker says when ROM: has nothing confirmed for this board's bus. */
export const pickerEmptyWords = (bus: 16 | 32) => `No ROMs in ROM: for a ${bus}-bit board`;

/** A once image's tag on the card (and WIFIROM:'s mark): Boot once put it there, the next reset takes it away. */
export const ONCE_TAG = 'once · gone at next reset';

/**
 * The boards a ROM: entry can Boot once on (Files): its bus, confirmed (a guessed bus offers none), 16-bit (restart on
 * 32-bit boards comes later), and able to take jobs now (romBoardStatus, the server's rule). In the order given.
 */
export function bootOnceBoards<B extends { id: string; name: string; lastSeenAt: Date | null; romState: RomState | null }>(
  rom: { bus: 16 | 32; busConfirmed: boolean }, boards: B[], now: number,
): { id: string; name: string }[] {
  if (!rom.busConfirmed) return [];
  return boards.filter((b) => b.romState?.bus === rom.bus && rom.bus === 16 && romBoardStatus(b.lastSeenAt, b.romState, now).ok)
    .map((b) => ({ id: b.id, name: b.name }));
}
