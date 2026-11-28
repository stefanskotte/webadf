import { describe, it, expect } from 'vitest';
import { DONE_KEEP_MS, pruneDone, romJobFailedWords, romJobRows, settle, type WatchedRomJob } from './job-rows';
import type { FsEntry, Listing } from '@/lib/files/types';
import type { RomJobView } from './types';

const NOW = Date.parse('2026-11-27T10:00:00Z');
const BOARD = 'dev1';

const entry = (name: string, crc: string, over: Partial<FsEntry> = {}): FsEntry => ({
  name, kind: 'rom', path: `WIFIROM:/${BOARD}/${crc}-262144`, size: 262144, date: null, protection: null, comment: null, marks: [],
  rom: { ver: 40, rev: 63, bus: 16, known: true, crc, menu: 1 }, ...over,
});
const listing = (path: string, entries: FsEntry[]): Listing => ({
  path, crumbs: [], entries, writable: true, readOnlyReason: null, disk: null, meta: '',
});
const boardListing = (entries: FsEntry[]) => listing(`WIFIROM:/${BOARD}`, entries);
const romListing = (entries: FsEntry[]) => listing('ROM:', entries.map((e) => ({ ...e, path: `ROM:/${e.name}`, rom: { ...e.rom!, menu: undefined } })));

const view = (kind: RomJobView['kind'], state: RomJobView['state'], over: Partial<RomJobView> = {}): RomJobView => ({
  id: 'j1', seq: 1, kind, args: {}, state, error: null, result: null,
  createdAt: new Date(NOW - 10_000).toISOString(), doneAt: null, ...over,
});
const watched = (kind: RomJobView['kind'], state: RomJobView['state'], over: Partial<WatchedRomJob> = {}, job: Partial<RomJobView> = {}): WatchedRomJob => ({
  job: view(kind, state, job), boardId: BOARD, boardName: 'A500 bench', name: 'Kickstart D', crc: 'dddddddd', size: 262144, bus: 16,
  settledSeenAt: null, ...over,
});

const A = entry('Kickstart A', 'aaaaaaaa');
const D = entry('Kickstart D', 'dddddddd', { rom: { ver: 47, rev: 111, bus: 16, known: true, crc: 'dddddddd', menu: 2 } });
const jobsOf = (l: Listing | null) => l!.entries.map((e) => (e.romJob ? { name: e.name, ...e.romJob } : null)).filter(Boolean);

describe('romJobRows: an add onto a board', () => {
  it('a pending add is a stand-in row "Waiting for the board", after the listed ones', () => {
    const out = romJobRows(boardListing([A]), [watched('add', 'pending')], 0, NOW)!;
    expect(out.entries).toHaveLength(2);
    expect(out.entries[1]).toMatchObject({ name: 'Kickstart D', kind: 'rom', size: 262144,
      romJob: { id: 'j1', state: 'waiting', words: 'Waiting for the board', placeholder: true } });
    expect(out.entries[1].path).toBe(`WIFIROM:/${BOARD}/job-j1`);
    // After the listed images in the menu order (sortFsEntries keeps it), never a place of its own yet.
    expect(out.entries[1].rom?.menu).toBe(2);
  });

  it('sent reads "Copying…"', () => {
    expect(jobsOf(romJobRows(boardListing([A]), [watched('add', 'sent')], 0, NOW))).toEqual([
      { name: 'Kickstart D', id: 'j1', state: 'copying', words: 'Copying…', placeholder: true },
    ]);
  });

  it('done: still "Copying…" until a listing read after it was seen settled; then the listed row alone', () => {
    const done = watched('add', 'done', { settledSeenAt: NOW - 1000 });
    expect(jobsOf(romJobRows(boardListing([A]), [done], NOW - 5000, NOW))).toHaveLength(1);
    const fresh = romJobRows(boardListing([A, D]), [done], NOW - 500, NOW)!;
    expect(jobsOf(fresh)).toEqual([]);
    expect(fresh.entries.map((e) => e.name)).toEqual(['Kickstart A', 'Kickstart D']);
    // A fresh listing without it (the board dropped it again): nothing is made up.
    expect(romJobRows(boardListing([A]), [done], NOW - 500, NOW)!.entries).toHaveLength(1);
  });

  it('once the board lists the image, a pending add adds no second row', () => {
    expect(romJobRows(boardListing([A, D]), [watched('add', 'pending')], 0, NOW)!.entries).toHaveLength(2);
  });

  it('failed says why in job words; expired says the board did not answer', () => {
    expect(jobsOf(romJobRows(boardListing([A]), [watched('add', 'failed', {}, { error: 'no_room' })], 0, NOW))).toEqual([
      { name: 'Kickstart D', id: 'j1', state: 'failed', words: 'Failed: Not enough room left on the board', placeholder: true },
    ]);
    expect(jobsOf(romJobRows(boardListing([A]), [watched('add', 'failed', {}, { error: 'flash write error' })], 0, NOW))[0])
      .toMatchObject({ words: 'Failed: flash write error' });
    // Still pending past the 5 minutes reads as expired, as the card reads it.
    const old = watched('add', 'pending', {}, { createdAt: new Date(NOW - 6 * 60_000).toISOString() });
    expect(jobsOf(romJobRows(boardListing([A]), [old], 0, NOW))[0])
      .toMatchObject({ state: 'failed', words: 'Failed: the board did not answer within 5 minutes' });
  });

  it("another board's jobs, and other places, are left alone", () => {
    const l = boardListing([A]);
    expect(romJobRows(l, [watched('add', 'pending', { boardId: 'other' })], 0, NOW)).toBe(l);
    const lib = romListing([A]);
    expect(romJobRows(lib, [watched('add', 'pending')], 0, NOW)).toBe(lib);
    const stash = listing('STASH:', []);
    expect(romJobRows(stash, [watched('fetch', 'pending')], 0, NOW)).toBe(stash);
    expect(romJobRows(null, [watched('add', 'pending')], 0, NOW)).toBeNull();
  });
});

describe('romJobRows: a remove on a board', () => {
  it('the listed row reads "Removing…" until a listing read after the board reported it', () => {
    const rm = (state: RomJobView['state'], over: Partial<WatchedRomJob> = {}) => watched('remove', state, over);
    for (const s of ['pending', 'sent'] as const) {
      expect(jobsOf(romJobRows(boardListing([A, D]), [rm(s)], 0, NOW))).toEqual([
        { name: 'Kickstart D', id: 'j1', state: 'removing', words: 'Removing…', placeholder: false },
      ]);
    }
    expect(jobsOf(romJobRows(boardListing([A, D]), [rm('done', { settledSeenAt: NOW - 1000 })], NOW - 2000, NOW))).toHaveLength(1);
    expect(jobsOf(romJobRows(boardListing([A]), [rm('done', { settledSeenAt: NOW - 1000 })], NOW - 500, NOW))).toEqual([]);
  });

  it('failed keeps the row with the reason', () => {
    expect(jobsOf(romJobRows(boardListing([A, D]), [watched('remove', 'failed', {}, { error: 'running' })], 0, NOW))).toEqual([
      { name: 'Kickstart D', id: 'j1', state: 'failed', words: 'Failed: That ROM is running now; restart into another one first', placeholder: false },
    ]);
  });

  it('a row that is gone has nothing to mark', () => {
    expect(jobsOf(romJobRows(boardListing([A]), [watched('remove', 'pending')], 0, NOW))).toEqual([]);
  });
});

describe('romJobRows: a fetch into ROM:', () => {
  it('a stand-in "Fetching from <board>…" until ROM: lists it', () => {
    const out = romJobRows(romListing([A]), [watched('fetch', 'sent')], 0, NOW)!;
    expect(jobsOf(out)).toEqual([{ name: 'Kickstart D', id: 'j1', state: 'fetching', words: 'Fetching from A500 bench…', placeholder: true }]);
    expect(out.entries[1].path).toBe('ROM:/job-j1');
    expect(out.entries[1].rom?.menu).toBeUndefined();
    expect(jobsOf(romJobRows(romListing([A, D]), [watched('fetch', 'pending')], 0, NOW))).toEqual([]);
  });

  it('failed: a stand-in with the reason; not on the board volume', () => {
    expect(jobsOf(romJobRows(romListing([A]), [watched('fetch', 'expired')], 0, NOW))[0])
      .toMatchObject({ state: 'failed', words: 'Failed: the board did not answer within 5 minutes', placeholder: true });
    const l = boardListing([A, D]);
    expect(romJobRows(l, [watched('fetch', 'pending')], 0, NOW)).toBe(l);
  });
});

describe('settle', () => {
  it('takes the newer views, stamps the moment a job is first seen settled, and says which settled now', () => {
    const before = [watched('add', 'sent'), watched('remove', 'done', { settledSeenAt: 5 }, { id: 'j2', seq: 2 })];
    const { next, settled } = settle(before, [view('add', 'done', { doneAt: new Date(NOW).toISOString() }), view('remove', 'done', { id: 'j2', seq: 2 })], NOW);
    expect(next[0]).toMatchObject({ job: { state: 'done' }, settledSeenAt: NOW });
    expect(next[1].settledSeenAt).toBe(5);
    expect(settled.map((w) => w.job.id)).toEqual(['j1']);
  });

  it('a job past the expiry settles as expired even when the list no longer holds it', () => {
    const old = watched('add', 'sent', {}, { createdAt: new Date(NOW - 6 * 60_000).toISOString() });
    const { next, settled } = settle([old], [], NOW);
    expect(next[0].settledSeenAt).toBe(NOW);
    expect(settled).toHaveLength(1);
  });

  it('nothing new: the same array back', () => {
    const before = [watched('add', 'sent')];
    expect(settle(before, [view('add', 'sent')], NOW).next).toBe(before);
  });
});

describe('romJobFailedWords', () => {
  it('words for a failed or expired job, null otherwise', () => {
    expect(romJobFailedWords(watched('fetch', 'failed', {}, { error: 'bad_args' }), NOW)).toBe('Failed: The board cannot take that');
    expect(romJobFailedWords(watched('add', 'expired'), NOW)).toBe('Failed: the board did not answer within 5 minutes');
    expect(romJobFailedWords(watched('add', 'done'), NOW)).toBeNull();
    expect(romJobFailedWords(watched('add', 'sent'), NOW)).toBeNull();
  });
});

describe('pruneDone', () => {
  it('lets go of done jobs a while after they settled; keeps running, failed and freshly done ones', () => {
    const old = watched('add', 'done', { settledSeenAt: NOW - DONE_KEEP_MS - 1 }, { id: 'old' });
    const fresh = watched('add', 'done', { settledSeenAt: NOW - 1000 }, { id: 'fresh' });
    const failed = watched('add', 'failed', { settledSeenAt: NOW - DONE_KEEP_MS * 10 }, { id: 'failed' });
    const running = watched('add', 'sent', {}, { id: 'running' });
    expect(pruneDone([old, fresh, failed, running], NOW).map((w) => w.job.id)).toEqual(['fresh', 'failed', 'running']);
    const none = [fresh, running];
    expect(pruneDone(none, NOW)).toBe(none);
  });
});

describe('romJobRows: a Boot once from ROM:', () => {
  const rom = romListing([A, D]);
  it('marks the ROM: row while it waits or is on its way: "Booting <name> once…"', () => {
    for (const state of ['pending', 'sent'] as const) {
      expect(jobsOf(romJobRows(rom, [watched('boot', state)], 0, NOW))).toEqual([
        { name: 'Kickstart D', id: 'j1', state: 'booting', words: 'Booting Kickstart D once…', placeholder: false },
      ]);
    }
    // The row is marked, never a stand-in: the ROM stays in ROM:.
    expect(romJobRows(rom, [watched('boot', 'pending')], 0, NOW)!.entries).toHaveLength(2);
  });
  it('done: "Booted <name> once", even after the pane read again (until it is pruned)', () => {
    const done = watched('boot', 'done', { settledSeenAt: NOW - 1000 });
    expect(jobsOf(romJobRows(rom, [done], NOW - 500, NOW))).toEqual([
      { name: 'Kickstart D', id: 'j1', state: 'booted', words: 'Booted Kickstart D once', placeholder: false },
    ]);
    expect(pruneDone([{ ...done, settledSeenAt: NOW - DONE_KEEP_MS - 1 }], NOW)).toEqual([]);
  });
  it('failed: the main board\'s words, to try again', () => {
    const failed = watched('boot', 'failed', {}, { error: "the adapter's firmware is too old for Boot once" });
    expect(jobsOf(romJobRows(rom, [failed], 0, NOW))).toEqual([{
      name: 'Kickstart D', id: 'j1', state: 'failed', placeholder: false,
      words: "Failed: The adapter's firmware is too old for Boot once: update the adapter",
    }]);
    const expired = watched('boot', 'sent', {}, { createdAt: new Date(NOW - 6 * 60_000).toISOString() });
    expect(jobsOf(romJobRows(rom, [expired], 0, NOW))[0]).toMatchObject({ state: 'failed', words: 'Failed: the board did not answer within 5 minutes' });
  });
  it('on two boards: each board\'s button waits for its own; a failure on one is not dropped for the other', () => {
    const one = watched('boot', 'pending', { boardId: 'b1' }, { id: 'j1' });
    const two = watched('boot', 'pending', { boardId: 'b2' }, { id: 'j2' });
    const both = romJobRows(rom, [one, two], 0, NOW)!.entries[1];
    expect(both.romBooting).toEqual(['b1', 'b2']);
    const failed = watched('boot', 'failed', { boardId: 'b1' }, { id: 'j1', error: 'no room' });
    const row = romJobRows(rom, [failed, two], 0, NOW)!.entries[1];
    expect(row.romJob).toMatchObject({ id: 'j1', state: 'failed' });
    expect(row.romBooting).toEqual(['b2']);
    expect(romJobRows(rom, [two, failed], 0, NOW)!.entries[1].romJob).toMatchObject({ id: 'j1', state: 'failed' });
  });
  it('says nothing on the board\'s own listing, nor when the ROM left ROM:', () => {
    expect(jobsOf(romJobRows(boardListing([A, D]), [watched('boot', 'pending')], 0, NOW))).toEqual([]);
    expect(romJobRows(romListing([A]), [watched('boot', 'pending')], 0, NOW)!.entries).toHaveLength(1);
  });
});
