import { describe, it, expect } from 'vitest';
import {
  activeJobs, addable, describeDraft, freeWords, jobDoing, jobProblem, jobState, romBoardStatus, romHeaderLine, romImageName,
  restartOffer,
} from './card-look';
import { draftFrom, makeDefault, moveTo } from './arrange';
import { JOB_WORDS, refusalWords } from './job-words';
import type { RomState } from './state';
import type { RomJobView, RomRow } from './types';

const NOW = Date.parse('2026-11-27T10:00:00Z');
const img = (crc: string, ver: number | null = 40, rev: number | null = 63, size: 262144 | 524288 = 524288) => ({ crc, size, ver, rev });
const state = (over: Partial<RomState> = {}): RomState => ({
  bus: 16, adapters: ['ok'], free: 1_000_000, running: 0, default: 0,
  images: [img('aaaaaaaa'), img('fc24ae0d'), img('cccccccc', 47, 102)],
  jobAck: 0, job: null, ...over,
});
const rom = (id: string, crc: string, over: Partial<RomRow> = {}): RomRow => ({
  id, name: `Lib ${id}`, detectedName: null, kind: 'kickstart', ver: 40, rev: 63, size: 524288, bus: 16, crc32: crc,
  sha256: id.repeat(64).slice(0, 64), createdAt: '2026-11-01T00:00:00Z', ...over,
});
const LIB = [rom('a', 'aaaaaaaa'), rom('d', 'dddddddd'), rom('e', 'eeeeeeee', { bus: 32 })];
const job = (seq: number, kind: RomJobView['kind'], args: unknown, over: Partial<RomJobView> = {}): RomJobView => ({
  id: `j${seq}`, seq, kind, args, state: 'pending', error: null, result: null,
  createdAt: new Date(NOW - 10_000).toISOString(), doneAt: null, ...over,
});

describe('names', () => {
  it('ROM: name first, then a known Kickstart, then the version, then the crc', () => {
    expect(romImageName(img('aaaaaaaa'), LIB)).toBe('Lib a');
    expect(romImageName(img('fc24ae0d'), LIB)).toBe('Kickstart 3.1 (A500/A600/A2000)');
    expect(romImageName(img('cccccccc', 47, 102), LIB)).toBe('Kickstart 47.102');
    expect(romImageName(img('cccccccc', null, null), LIB)).toBe('Unknown ROM (cccccccc)');
  });
  it('the header line', () => {
    expect(romHeaderLine(state({ default: 2 }), LIB)).toBe('Running Lib a · ★ Kickstart 47.102 · 16-bit · 1 adapter');
    expect(romHeaderLine(state({ bus: 32, adapters: ['ok', 'ok'] }), LIB)).toBe('Running Lib a ★ · 32-bit · 2 adapters');
  });
  it('free space', () => {
    expect(freeWords(7.1 * 1024 * 1024)).toBe('7.1 MB free');
    expect(freeWords(300 * 1024)).toBe('300 KB free');
  });
});

describe('romBoardStatus', () => {
  it('online, offline, Amiga off', () => {
    expect(romBoardStatus(new Date(NOW - 5_000), state(), NOW)).toEqual({ ok: true });
    expect(romBoardStatus(new Date(NOW - 61_000), state(), NOW)).toMatchObject({ ok: false, words: 'Board is offline' });
    expect(romBoardStatus(null, null, NOW)).toMatchObject({ ok: false, reason: 'offline' });
    expect(romBoardStatus(new Date(NOW), state({ adapters: ['ok', 'unpowered'] }), NOW)).toMatchObject({ ok: false, words: 'Amiga is off' });
    expect(romBoardStatus(new Date(NOW), null, NOW)).toMatchObject({ ok: false, reason: 'no_report', words: "The board hasn't reported its ROMs yet" });
    expect(romBoardStatus(new Date(NOW), state({ adapters: ['ok', 'error'] }), NOW))
      .toMatchObject({ ok: false, reason: 'adapter_error', words: "An adapter isn't answering properly" });
    expect(romBoardStatus(new Date(NOW), state({ adapters: ['unpowered', 'error'] }), NOW)).toMatchObject({ reason: 'adapter_error' });
  });
  it('says the same words as the job refusals', () => {
    for (const reason of ['offline', 'no_report', 'amiga_off', 'adapter_error'] as const) {
      const s = reason === 'offline' ? romBoardStatus(null, null, NOW)
        : reason === 'no_report' ? romBoardStatus(new Date(NOW), null, NOW)
          : romBoardStatus(new Date(NOW), state({ adapters: [reason === 'amiga_off' ? 'unpowered' : 'error'] }), NOW);
      expect(s).toMatchObject({ ok: false, reason, words: JOB_WORDS[reason] });
    }
  });
});

describe('jobs', () => {
  it('a waiting job past five minutes reads as expired', () => {
    const old = job(1, 'remove', { crc: 'aaaaaaaa', size: 524288 }, { state: 'sent', createdAt: new Date(NOW - 6 * 60_000).toISOString() });
    expect(jobState(old, NOW)).toBe('expired');
    expect(jobState(job(2, 'remove', {}), NOW)).toBe('pending');
    expect(activeJobs([old, job(3, 'add', {}), job(2, 'remove', {})], NOW).map((j) => j.seq)).toEqual([2, 3]);
  });
  it('what a job in flight says', () => {
    expect(jobDoing(job(1, 'add', { sha256: LIB[1].sha256, size: 524288, bus: 16 }), LIB)).toBe('Adding Lib d…');
    expect(jobDoing(job(1, 'remove', { crc: 'aaaaaaaa', size: 524288 }), LIB)).toBe('Removing…');
    expect(jobDoing(job(1, 'restart', { menu: true }), LIB)).toBe('Opening the boot menu on the Amiga…');
    expect(jobDoing(job(1, 'menu', { t: 'x', c: 10, k: 1, i: [] }), LIB)).toBe('Saving the boot menu to the adapter…');
  });
  it('the newest job failed or expired is the problem; a newer good job clears it', () => {
    const failed = job(2, 'add', { sha256: LIB[1].sha256, size: 524288, bus: 16 }, { state: 'failed', error: 'flash write failed' });
    expect(jobProblem([job(1, 'remove', {}, { state: 'done' }), failed], LIB, NOW)?.words)
      .toBe('Adding Lib d did not work: flash write failed.');
    const expired = job(3, 'restart', { crc: 'aaaaaaaa', size: 524288 }, { createdAt: new Date(NOW - 6 * 60_000).toISOString() });
    expect(jobProblem([failed, expired], LIB, NOW)?.words).toBe('Restarting into Lib a did not work: the board did not answer within 5 minutes.');
    expect(jobProblem([failed, job(4, 'remove', {}, { state: 'done' })], LIB, NOW)).toBeNull();
    expect(jobProblem([], LIB, NOW)).toBeNull();
    // A failure from yesterday is history.
    expect(jobProblem([{ ...failed, doneAt: new Date(NOW - 2 * 60 * 60_000).toISOString() }], LIB, NOW)).toBeNull();
  });
});

describe('restartOffer', () => {
  const added = job(5, 'add', { sha256: LIB[1].sha256, size: 524288, bus: 16 }, { state: 'done' });
  const withD = state({ images: [img('aaaaaaaa'), img('dddddddd')] });
  it('offers the ROM a done add put on the board', () => {
    expect(restartOffer([added], withD, LIB, NOW)?.name).toBe('Lib d');
  });
  it('not on 32-bit, not when it runs already, not when it is gone, not when a newer job came', () => {
    expect(restartOffer([added], { ...withD, bus: 32 }, LIB, NOW)).toBeNull();
    expect(restartOffer([added], { ...withD, running: 1 }, LIB, NOW)).toBeNull();
    expect(restartOffer([added], state(), LIB, NOW)).toBeNull();
    expect(restartOffer([added, job(6, 'restart', { menu: true })], withD, LIB, NOW)).toBeNull();
  });
  it('an add done more than an hour ago is history', () => {
    const old = { ...added, doneAt: new Date(NOW - 61 * 60_000).toISOString() };
    expect(restartOffer([old], withD, LIB, NOW)).toBeNull();
    expect(restartOffer([{ ...added, doneAt: new Date(NOW - 60_000).toISOString() }], withD, LIB, NOW)?.name).toBe('Lib d');
  });
});

describe('describeDraft and addable', () => {
  it('names the moved ROM and a new default', () => {
    const d = draftFrom(state());
    expect(describeDraft(moveTo(d, 2, 1), state(), LIB)).toBe('Kickstart 47.102 moved to 2');
    expect(describeDraft(makeDefault(d, 1), state(), LIB)).toBe('★ Kickstart 3.1 (A500/A600/A2000) becomes the default');
    expect(describeDraft(makeDefault(moveTo(d, 2, 0), 0), state(), LIB)).toBe('Kickstart 47.102 moved to 1 · ★ Kickstart 47.102 becomes the default');
  });
  it('lists the ROM: entries of the board bus that are not on it, and whether they fit', () => {
    expect(addable(state(), LIB).map((x) => x.rom.id)).toEqual(['d']);
    expect(addable(state({ free: 1000 }), LIB)[0].fits).toBe(false);
  });
});

describe('the main board\'s menu errors in words', () => {
  const failed = (error: string) => jobProblem([job(3, 'menu', {}, { state: 'failed', error, doneAt: new Date(NOW - 1000).toISOString() })], LIB, NOW)!.words;
  it.each([
    ['busy: the Amiga is in the boot menu or ROM switch', 'Close the boot menu on the Amiga and try again'],
    ['busy: the boot menu is open on the Amiga', 'Close the boot menu on the Amiga and try again'],   // older main boards
    ['busy: the adapter is busy, try again', 'The adapter is busy: try again in a moment'],
    ["the adapter's firmware is too old for the boot menu", "The adapter's firmware is too old for the boot menu"],
    ["the menu settings don't fit", "The menu settings don't fit on the adapter"],
  ])('%s', (error, words) => {
    expect(failed(error)).toBe(`Saving the boot menu did not work: ${words}.`);
    expect(refusalWords(error)).toBe(words);
  });
  it('an unknown error is kept as it is', () => {
    expect(jobProblem([job(3, 'restart', { menu: true }, { state: 'failed', error: 'nope', doneAt: new Date(NOW - 1000).toISOString() })], LIB, NOW)!.words)
      .toBe('Opening the boot menu did not work: nope.');
  });
});

describe('the menu re-send after an add', () => {
  const addDone = job(1, 'add', { sha256: LIB[1].sha256, size: 524288, bus: 16 }, { state: 'done', doneAt: new Date(NOW - 5000).toISOString() });
  const auto = (state: RomJobView['state'], over: Partial<RomJobView> = {}) =>
    job(2, 'menu', {}, { state, auto: true, doneAt: state === 'pending' ? null : new Date(NOW - 1000).toISOString(), ...over });
  const st2 = state({ images: [img('aaaaaaaa'), img('dddddddd')] });
  it.each(['pending', 'done'] as const)('does not hide the restart offer (menu job %s)', (s) => {
    expect(restartOffer([addDone, auto(s)], st2, LIB, NOW)?.job.id).toBe('j1');
  });
  it('a failed re-send gives the restart offer and its own problem', () => {
    const jobs = [addDone, auto('failed', { error: 'busy: the adapter is busy, try again' })];
    expect(restartOffer(jobs, st2, LIB, NOW)?.job.id).toBe('j1');
    expect(jobProblem(jobs, LIB, NOW)?.words)
      .toBe("The new ROM's name didn't reach the Amiga's boot menu: The adapter is busy: try again in a moment.");
  });
  it('a menu job a person asked for still counts as the newest job', () => {
    expect(restartOffer([addDone, auto('done', { auto: false })], st2, LIB, NOW)).toBeNull();
  });
});
