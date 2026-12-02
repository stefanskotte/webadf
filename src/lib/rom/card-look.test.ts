import { describe, it, expect } from 'vitest';
import {
  activeJobs, bootDone, bootFits, bootOnceBoards, describeDraft, freeWords, jobDoing, jobProblem, jobState, ONCE_TAG, pickerEmptyWords,
  pickerRoms, PICKER_UNSET_WORDS, romBoardStatus, romHeaderLine, romImageName, restartOffer,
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
  id, name: `Lib ${id}`, detectedName: null, kind: 'kickstart', ver: 40, rev: 63, size: 524288, bus: 16, busConfirmed: true, crc32: crc,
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
    // an adapter taking new firmware over the link answers the watch late: its update, not a fault
    expect(romBoardStatus(new Date(NOW), state({ adapters: ['error'], adapterFwState: ['updating 40%'] }), NOW)).toEqual({ ok: true });
    expect(romBoardStatus(new Date(NOW), state({ adapters: ['error'], adapterFwState: ['failed'] }), NOW)).toMatchObject({ reason: 'adapter_error' });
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
    expect(jobDoing(job(1, 'rescue', { port: 'b' }), LIB)).toBe('Rescuing adapter B…');
    // the board's image buffer busy for now (review 2026-12-02 item 19): that job says it waits, no other does
    const add = job(1, 'add', { sha256: LIB[1].sha256, size: 524288, bus: 16 });
    expect(jobDoing(add, LIB, { seq: 1, why: 'memory' }))
      .toBe("Adding Lib d: waiting for the board's memory (a firmware update or quick boot has it)…");
    expect(jobDoing(add, LIB, { seq: 2, why: 'memory' })).toBe('Adding Lib d…');
    expect(jobDoing(add, LIB, null)).toBe('Adding Lib d…');
  });
  it('a failed rescue says which adapter and why', () => {
    const failed = job(5, 'rescue', { port: 'a' }, { state: 'failed', error: 'adapter not powered' });
    expect(jobProblem([failed], LIB, NOW)?.words)
      .toBe('Rescuing adapter A did not work: That adapter has no power: switch the Amiga on and try again.');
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

describe('describeDraft and the picker', () => {
  it('names the moved ROM and a new default', () => {
    const d = draftFrom(state());
    expect(describeDraft(moveTo(d, 2, 1), state(), LIB)).toBe('Kickstart 47.102 moved to 2');
    expect(describeDraft(makeDefault(d, 1), state(), LIB)).toBe('★ Kickstart 3.1 (A500/A600/A2000) becomes the default');
    expect(describeDraft(makeDefault(moveTo(d, 2, 0), 0), state(), LIB)).toBe('Kickstart 47.102 moved to 1 · ★ Kickstart 47.102 becomes the default');
  });
  it('lists the ROM: entries of the board bus only, whether each is on the board, and whether an Add fits', () => {
    expect(pickerRoms(state(), LIB).map((x) => [x.rom.id, x.onBoard])).toEqual([['a', true], ['d', false]]);
    const tight = pickerRoms(state({ free: 1000 }), LIB);
    expect(tight.find((x) => x.rom.id === 'd')?.fits).toBe(false);
    expect(tight.find((x) => x.rom.id === 'a')?.fits).toBe(true);   // on the board: nothing to fit
    // A 32-bit board sees only the 32-bit ROM; the 16-bit ones are not shown at all.
    expect(pickerRoms(state({ bus: 32, images: [] }), LIB).map((x) => x.rom.id)).toEqual(['e']);
  });
  it('lists a ROM whose machine is not set greyed (unset), whatever its guessed bus, never addable or bootable', () => {
    const lib = [...LIB, rom('u', 'uuuuuuuu', { busConfirmed: false }), rom('v', 'vvvvvvvv', { bus: 32, busConfirmed: false })];
    const p = pickerRoms(state(), lib);
    expect(p.map((x) => [x.rom.id, x.unset])).toEqual([['a', false], ['d', false], ['u', true], ['v', true]]);
    for (const x of p.filter((y) => y.unset)) expect(x).toMatchObject({ fits: false, bootFits: false });
    // A 32-bit board too: the guess says nothing.
    expect(pickerRoms(state({ bus: 32, images: [] }), lib).map((x) => [x.rom.id, x.unset])).toEqual([['e', false], ['u', true], ['v', true]]);
    // A confirmed-looking bus that is not confirmed is still unset (an A1200 ROM guessed 16 never reaches an A500).
    expect(pickerRoms(state(), [rom('g', 'gggggggg', { bus: 16, busConfirmed: false })])[0]).toMatchObject({ unset: true, fits: false });
    expect(PICKER_UNSET_WORDS).toBe('machine not set');
    expect(JOB_WORDS.bus_unconfirmed).toBe('Set which Amiga this ROM is for in ROM: first');
    expect(refusalWords('bus_unconfirmed')).toBe(JOB_WORDS.bus_unconfirmed);
  });
  it('says so when ROM: has nothing for the bus', () => {
    expect(pickerRoms(state({ bus: 32 }), LIB.slice(0, 2))).toEqual([]);
    expect(pickerEmptyWords(16)).toBe('No ROMs in ROM: for a 16-bit board');
    expect(pickerEmptyWords(32)).toBe('No ROMs in ROM: for a 32-bit board');
  });
});

describe('Boot once', () => {
  const boot = (over: Partial<RomJobView> = {}) => job(7, 'boot', { sha256: LIB[1].sha256, size: 524288, bus: 16, crc: 'dddddddd' }, over);
  it('in flight, done, and failed', () => {
    expect(jobDoing(boot(), LIB)).toBe('Booting Lib d once…');
    expect(jobDoing(boot({ state: 'sent' }), LIB)).toBe('Booting Lib d once…');
    const done = boot({ state: 'done', doneAt: new Date(NOW - 1000).toISOString() });
    expect(bootDone([done], LIB, NOW)?.words).toBe('Booted Lib d once');
    expect(bootDone([boot()], LIB, NOW)).toBeNull();
    expect(bootDone([done, job(8, 'remove', {})], LIB, NOW)).toBeNull();   // a newer job came
    expect(bootDone([{ ...done, doneAt: new Date(NOW - 61 * 60_000).toISOString() }], LIB, NOW)).toBeNull();
    // No restart offer after a boot: it restarted already.
    expect(restartOffer([done], state({ images: [img('aaaaaaaa'), { ...img('dddddddd'), once: true }] }), LIB, NOW)).toBeNull();
    const failed = boot({ state: 'failed', error: "the adapter's firmware is too old for Boot once", doneAt: new Date(NOW - 1000).toISOString() });
    expect(jobProblem([failed], LIB, NOW)?.words)
      .toBe("Booting Lib d once did not work: The adapter's firmware is too old for Boot once: update the adapter.");
  });
  it.each([
    ['restart on 32-bit boards comes later', JOB_WORDS.restart_32_later],
    ["the adapter's firmware is too old for Boot once", "The adapter's firmware is too old for Boot once: update the adapter"],
    ['crc mismatch', 'The ROM arrived damaged: try again'],
    ['no room', JOB_WORDS.no_room],
    ['wrong bus', 'The board is now a different bus width than this ROM'],
    ['busy: the adapter is busy, try again', 'The adapter is busy: try again in a moment'],
  ])('the main board says %s', (error, words) => {
    expect(refusalWords(error)).toBe(words);
  });
  it('a main board too old for Boot once answers "bad job": say to update it (other kinds keep the words)', () => {
    const failed = boot({ state: 'failed', error: 'bad job', doneAt: new Date(NOW - 1000).toISOString() });
    expect(jobProblem([failed], LIB, NOW)?.words).toBe("Booting Lib d once did not work: Update the main board's firmware to use Boot once.");
    const add = job(7, 'add', { sha256: LIB[1].sha256, size: 524288, bus: 16 }, { state: 'failed', error: 'bad job', doneAt: new Date(NOW - 1000).toISOString() });
    expect(jobProblem([add], LIB, NOW)?.words).toBe('Adding Lib d did not work: bad job.');
    expect(refusalWords('not found')).toBe('That ROM is no longer on the board');
  });
  it('bootFits: as the main board counts room (rom_jobs.c has_room)', () => {
    const once = (crc: string, size: 262144 | 524288 = 524288) => ({ ...img(crc, null, null, size), once: true as const });
    // Free room is enough.
    expect(bootFits(state({ free: 524288 }), 524288)).toBe(true);
    // Short, no once image to drop.
    expect(bootFits(state({ free: 1000 }), 524288)).toBe(false);
    // Short, but a once image (not the running one) is dropped first.
    expect(bootFits(state({ free: 1000, images: [img('aaaaaaaa'), once('eeeeeeee')] }), 524288)).toBe(true);
    expect(bootFits(state({ free: 1000, images: [img('aaaaaaaa'), once('eeeeeeee', 262144)] }), 524288)).toBe(false);
    // The running once image stays: no room from it.
    expect(bootFits(state({ free: 1000, running: 1, images: [img('aaaaaaaa'), once('eeeeeeee')] }), 524288)).toBe(false);
    // Table full (32 images) with a once image to drop: free says nothing, the board decides.
    const full = [...Array.from({ length: 31 }, (_, i) => img(i.toString(16).padStart(8, '0'), null, null, 262144)), once('eeeeeeee', 262144)];
    expect(bootFits(state({ free: 0, running: 0, images: full }), 524288)).toBe(true);
    expect(bootFits(state({ free: 0, running: 31, images: full }), 524288)).toBe(false);
  });
  it('the picker greys Boot once when it cannot fit, as Add; one on the board always boots', () => {
    const p = pickerRoms(state({ free: 1000 }), LIB);
    expect(p.map((x) => [x.rom.id, x.fits, x.bootFits])).toEqual([['a', true, true], ['d', false, false]]);
    const withOnce = pickerRoms(state({ free: 1000, images: [img('aaaaaaaa'), { ...img('eeeeeeee'), once: true }] }), LIB);
    expect(withOnce.find((x) => x.rom.id === 'd')).toMatchObject({ fits: false, bootFits: true });
  });
  it('the once tag', () => {
    expect(ONCE_TAG).toBe('once · gone at next reset');
  });
  it('the boards a ROM: entry can Boot once on: its bus, 16-bit, able to take jobs', () => {
    const b = (id: string, over: Partial<{ lastSeenAt: Date | null; romState: RomState | null }> = {}) =>
      ({ id, name: `Board ${id}`, lastSeenAt: new Date(NOW - 5000), romState: state(), ...over });
    const boards = [
      b('ok'), b('b32', { romState: state({ bus: 32 }) }), b('off', { lastSeenAt: new Date(NOW - 120_000) }),
      b('amiga', { romState: state({ adapters: ['unpowered'] }) }), b('none', { romState: null }), b('ok2'),
    ];
    expect(bootOnceBoards({ bus: 16, busConfirmed: true }, boards, NOW)).toEqual([{ id: 'ok', name: 'Board ok' }, { id: 'ok2', name: 'Board ok2' }]);
    // A 32-bit ROM: no 16-bit board matches, and a 32-bit board cannot restart yet.
    expect(bootOnceBoards({ bus: 32, busConfirmed: true }, boards, NOW)).toEqual([]);
    // A ROM whose machine is not set boots nowhere, even with the right guess.
    expect(bootOnceBoards({ bus: 16, busConfirmed: false }, boards, NOW)).toEqual([]);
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
  it('a failed re-send gives the restart offer and no problem of its own', () => {
    const jobs = [addDone, auto('failed', { error: 'busy: the adapter is busy, try again' })];
    expect(restartOffer(jobs, st2, LIB, NOW)?.job.id).toBe('j1');
    expect(jobProblem(jobs, LIB, NOW)).toBeNull();
  });
  // A ROM: add, rename or delete re-sends the menu to every board of the org (boot menu fetch, 2026-11-28).
  it('a library re-send after a failed job does not hide it', () => {
    const failed = job(1, 'remove', { crc: 'aaaaaaaa', size: 524288 }, { state: 'failed', error: 'nope', doneAt: new Date(NOW - 60_000).toISOString() });
    for (const s of ['pending', 'sent', 'done'] as const) {
      expect(jobProblem([failed, auto(s)], LIB, NOW)?.job.id).toBe('j1');
    }
  });
  it('a library re-send that failed or expired shows no problem on a board nobody touched', () => {
    const ok = job(1, 'arrange', {}, { state: 'done', doneAt: new Date(NOW - 60_000).toISOString() });
    expect(jobProblem([ok, auto('failed', { error: 'busy: the adapter is busy, try again' })], LIB, NOW)).toBeNull();
    expect(jobProblem([ok, auto('expired')], LIB, NOW)).toBeNull();
    expect(jobProblem([auto('failed', { error: 'x' })], LIB, NOW)).toBeNull();
    expect(jobProblem([ok, auto('pending', { createdAt: new Date(NOW - 6 * 60_000).toISOString() })], LIB, NOW)).toBeNull();
  });
  it('a menu save a person asked for that failed is still shown', () => {
    expect(jobProblem([auto('failed', { auto: false, error: 'nope' })], LIB, NOW)?.words).toBe('Saving the boot menu did not work: nope.');
  });
  it('a menu job a person asked for still counts as the newest job', () => {
    expect(restartOffer([addDone, auto('done', { auto: false })], st2, LIB, NOW)).toBeNull();
  });
});
