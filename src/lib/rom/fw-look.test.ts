import { describe, it, expect } from 'vitest';
import {
  adapterFirmwareLines, adapterFwUpdatable, adapterFwWords, adapterJobNews, romMainFirmwareText, romUpdateErrorWords,
  UPDATE_ADAPTERS_TITLE, UPDATE_ADAPTERS_WORDS, type RomMainFirmware,
} from './fw-look';
import { buildRegistry, firmwareState, type ReleaseRef } from '@/lib/firmware-state';
import { decideRomOffer } from './fw-offer-rules';
import type { RomState } from './state';
import type { RomJobView } from './types';

const rel = (version: string, sequence: number, notes: string | null = null): ReleaseRef => ({
  version, sequence, semver: version.split('+')[0], security: false, notes, signatureFormat: 2,
});
const R1 = rel('0.2.0+gaaa1111', 1);
const R2 = rel('0.2.1+gbbb2222', 2);
const reg = buildRegistry([R1, R2]);
const NOW = Date.parse('2026-11-29T12:00:00Z');
type Board = RomMainFirmware & { desiredFirmwareSetAt: Date | null };
const main = (over: Partial<Board> = {}): Board => ({
  updateProtocol: 1, firmwareVersion: R1.version, desiredFirmwareVersion: null, desiredFirmwareSetAt: null,
  firmwareUpdateState: null, firmwareUpdateError: null, ...over,
});
// The card's words from the same decision the server acts on (decideRomOffer), as the devices page computes them.
const text = (d: Board, r = reg) => romMainFirmwareText(d, firmwareState(d.firmwareVersion, r), decideRomOffer(d, r, NOW));

describe('the main board firmware line: it says what the automatic offer will do', () => {
  it('up to date', () => {
    expect(text(main({ firmwareVersion: R2.version }))).toEqual({ text: `fw ${R2.version} · up to date`, busy: false, warn: false });
  });
  it('behind, before the offer reaches it: it will update by itself', () => {
    expect(text(main())).toEqual({ text: 'fw 0.2.0 · will update to 0.2.1 by itself', busy: true, warn: false });
    // An older pre-release build the registry never saw is behind too.
    expect(text(main({ firmwareVersion: '0.1.0+g1234567' })).text).toBe('fw 0.1.0 · will update to 0.2.1 by itself');
  });
  it('the release failed on this board (its refusal outlived a cancel): it waits for the next one', () => {
    const t = text(main({ firmwareUpdateState: 'failed', firmwareUpdateError: `refused: release ${R2.version} failed on this board` }));
    expect(t.text).toBe('Update failed: 0.2.1 failed on this board before, so it is not tried again; the next release will be');
    expect(t.warn).toBe(true);
    // The same once the failure itself is gone from the row but the decision still says failed_here.
    expect(romMainFirmwareText(main(), firmwareState(R1.version, reg), { offer: null, why: 'failed_here', latest: R2 }).text)
      .toBe('fw 0.2.0 · 0.2.1 failed on this board: it waits for the next release');
  });
  it('an unpublished build of the same or a newer semver: it updates from the next release', () => {
    expect(text(main({ firmwareVersion: '0.2.1+g9999999-dirty' }))).toEqual({
      text: 'fw 0.2.1 · an unpublished build: it updates from the next release', busy: false, warn: false,
    });
    expect(text(main({ firmwareVersion: '0.3.0+gnew' })).text).toBe('fw 0.3.0 · an unpublished build: it updates from the next release');
    expect(text(main({ firmwareVersion: null })).text).toBe('fw unknown');
  });
  it('behind without OTA: one USB install', () => {
    const t = text(main({ updateProtocol: null }));
    expect(t.text).toMatch(/0\.2\.1 is out: this board needs one USB install \(wifirom-main-install\.uf2\)/);
    expect(t.warn).toBe(true);
    expect(text(main({ updateProtocol: null, firmwareVersion: R2.version })).text).toBe(`fw ${R2.version} · up to date`);
  });
  it('a release this board cannot verify is said so, not promised', () => {
    const r = buildRegistry([R1, { ...R2, signatureFormat: 1 }]);
    expect(text(main(), r).text).toBe('fw 0.2.0 · 0.2.1 cannot be verified by this board, so it is not offered');
  });
  it('"Updating to X…" while it runs, with the board\'s stage', () => {
    const at = new Date(NOW - 60_000);
    expect(text(main({ desiredFirmwareVersion: R2.version, desiredFirmwareSetAt: at })).text).toBe('Updating to 0.2.1…');
    expect(text(main({ desiredFirmwareVersion: R2.version, desiredFirmwareSetAt: at, firmwareUpdateState: 'queued' })).text).toBe('Updating to 0.2.1…');
    expect(text(main({ desiredFirmwareVersion: R2.version, desiredFirmwareSetAt: at, firmwareUpdateState: 'downloading' })).text)
      .toBe('Updating to 0.2.1… (downloading)');
    expect(text(main({ desiredFirmwareVersion: R2.version, desiredFirmwareSetAt: at, firmwareUpdateState: 'applying' })).text)
      .toBe('Updating to 0.2.1… (restarting into it: leave the power on)');
    // The trial: the new version runs, not kept yet.
    expect(text(main({ firmwareVersion: R2.version, desiredFirmwareVersion: R2.version, firmwareUpdateState: 'applying' })))
      .toEqual({ text: 'Updating to 0.2.1… (trying it out)', busy: true, warn: false });
  });
  it('a revert: why, and that it is not tried again', () => {
    const t = text(main({ desiredFirmwareVersion: R2.version, firmwareUpdateState: 'failed', firmwareUpdateError: 'reverted: no heartbeat' }));
    expect(t.text).toBe('Update to 0.2.1 failed: the new firmware did not keep running (no heartbeat), so the board went back to its old firmware; '
      + 'it is not tried again: the next release will be');
    expect(t.warn).toBe(true);
  });
  it('a download failure: why, and that it is tried again within the hour', () => {
    const d = main({ desiredFirmwareVersion: R2.version, desiredFirmwareSetAt: new Date(NOW - 60_000), firmwareUpdateState: 'failed', firmwareUpdateError: 'download failed: 503' });
    expect(text(d).text).toBe('Update to 0.2.1 failed: download failed: 503; it is tried again within the hour');
  });
  it('error words', () => {
    expect(romUpdateErrorWords(`refused: release ${R2.version} failed on this board`))
      .toBe('0.2.1 failed on this board before, so it is not tried again; the next release will be');
    expect(romUpdateErrorWords('download failed: 503')).toBe('download failed: 503');
    expect(romUpdateErrorWords(null)).toBe('the board did not say why');
  });
  it('a bench org sees a TEST build as available (its card has the Update button)', () => {
    const t = text(main({ firmwareVersion: R2.version }), buildRegistry([R1, R2, rel('0.2.2+gccc', 3, 'TEST build: x')]));
    expect(t).toEqual({ text: 'fw 0.2.1 · test build 0.2.2 available', busy: false, warn: false });
  });
  it("a build the wifirom line never saw is never looked up in the floppy's; no decision: the plain version", () => {
    expect(romMainFirmwareText(main({ firmwareVersion: '0.1.0' }), firmwareState('0.1.0', reg), null).text).toBe('fw 0.1.0 · unrecognised build');
  });
});

const rom = (over: Partial<RomState> = {}): RomState => ({
  bus: 16, adapters: ['ok'], free: 0, running: 0, default: 0, images: [], jobAck: 0, job: null, ...over,
});

describe('the adapters\' firmware lines', () => {
  it('each state in words', () => {
    expect(adapterFwWords('current')).toEqual({ words: 'up to date', tone: 'ok', updatable: false });
    expect(adapterFwWords('due').updatable).toBe(true);
    expect(adapterFwWords('updating 25%')).toEqual({ words: 'copying the new firmware… 25%', tone: 'busy', updatable: false });
    // the combined board's rescue over SWD (rom_host.h rom_host_rescue_progress): its progress where an update's shows
    expect(adapterFwWords('rescuing 50%')).toEqual({ words: 'rescuing over SWD… 50%', tone: 'busy', updatable: false });
    expect(adapterFwWords('staged 0.2.1+gbbb2222')).toEqual({
      words: '0.2.1 is ready and starts the next time the Amiga is switched on', tone: 'busy', updatable: true,
    });
    expect(adapterFwWords('failed: the new firmware did not start')).toEqual({
      words: 'update failed: the new firmware did not start', tone: 'warn', updatable: false,
    });
    expect(adapterFwWords('needs SWD install').words).toMatch(/one-time SWD install/);
    expect(adapterFwWords('something new')).toEqual({ words: 'something new', tone: 'plain', updatable: false });
    expect(adapterFwWords(null)).toEqual({ words: '', tone: 'plain', updatable: false });
  });
  it('one adapter: "Adapter", its version without the build suffix', () => {
    expect(adapterFirmwareLines(rom({ adapterFw: ['0.2.0+gaaa1111'], adapterFwState: ['current'] }))).toEqual([
      { label: 'Adapter', version: '0.2.0', words: 'up to date', tone: 'ok', updatable: false },
    ]);
  });
  it('a 32-bit pair: A and B, each with its own state', () => {
    const lines = adapterFirmwareLines(rom({
      bus: 32, adapters: ['ok', 'ok'], adapterFw: ['0.2.0+ga', '0.2.0+ga'], adapterFwState: ['staged 0.2.1+gb', 'updating 50%'],
    }));
    expect(lines.map((l) => [l.label, l.version, l.updatable])).toEqual([['Adapter A', '0.2.0', true], ['Adapter B', '0.2.0', false]]);
  });
  it('an older board (no adapterFw): the adapter with version unknown; an absent one with nothing known is left out', () => {
    expect(adapterFirmwareLines(rom())).toEqual([{ label: 'Adapter', version: null, words: '', tone: 'plain', updatable: false }]);
    expect(adapterFirmwareLines(rom({ adapters: ['absent'] }))).toEqual([]);
  });
});

describe('Update adapters now', () => {
  it('is offered only while an adapter is due or staged', () => {
    expect(adapterFwUpdatable(rom({ adapterFwState: ['due'] }))).toBe(true);
    expect(adapterFwUpdatable(rom({ adapterFwState: ['staged 0.2.1+gb'] }))).toBe(true);
    for (const s of ['current', 'updating 0%', 'failed: x', 'needs SWD install', null]) {
      expect(adapterFwUpdatable(rom({ adapterFwState: [s] })), String(s)).toBe(false);
    }
    expect(adapterFwUpdatable(rom())).toBe(false);
  });
  it('a port names one adapter of a pair (slot 0 is A)', () => {
    const st = rom({ bus: 32, adapters: ['ok', 'ok'], adapterFwState: ['current', 'due'] });
    expect(adapterFwUpdatable(st, 'a')).toBe(false);
    expect(adapterFwUpdatable(st, 'b')).toBe(true);
    expect(adapterFwUpdatable(st)).toBe(true);
  });
  it('asks first, in the user\'s words', () => {
    expect(UPDATE_ADAPTERS_TITLE).toBe('Update the adapters now?');
    expect(UPDATE_ADAPTERS_WORDS).toBe('The Amiga loses its ROM for a moment and needs a reset afterwards.');
  });
  it('the job: running while on its way, done within the hour, then history', () => {
    const now = Date.parse('2026-11-29T12:00:00Z');
    const job = (over: Partial<RomJobView>): RomJobView => ({
      id: 'j', seq: 3, kind: 'fwadapter', args: {}, state: 'pending', error: null, result: null,
      createdAt: new Date(now - 10_000).toISOString(), doneAt: null, ...over,
    });
    expect(adapterJobNews([], now)).toBeNull();
    expect(adapterJobNews([job({})], now)).toBe('running');
    expect(adapterJobNews([job({ state: 'sent' })], now)).toBe('running');
    expect(adapterJobNews([job({ state: 'done', doneAt: new Date(now - 60_000).toISOString() })], now)).toBe('done');
    expect(adapterJobNews([job({ state: 'done', doneAt: new Date(now - 2 * 3_600_000).toISOString() })], now)).toBeNull();
    expect(adapterJobNews([job({ state: 'failed' })], now)).toBeNull();   // the card's job problem strip says it
    // An old pending one past the expiry is no longer running.
    expect(adapterJobNews([job({ createdAt: new Date(now - 6 * 60_000).toISOString() })], now)).toBeNull();
    // Other kinds don't count.
    expect(adapterJobNews([job({ kind: 'add' })], now)).toBeNull();
  });
});

describe('the fwadapter job', () => {
  it('takes {} or one port, nothing else', async () => {
    const { romJobArgsSchemas } = await import('./job-wire');
    const s = romJobArgsSchemas.fwadapter;
    expect(s.safeParse({}).success).toBe(true);
    expect(s.safeParse({ port: 'a' }).success).toBe(true);
    expect(s.safeParse({ port: 'b' }).success).toBe(true);
    expect(s.safeParse({ port: 'c' }).success).toBe(false);
    expect(s.safeParse({ port: 'a', x: 1 }).success).toBe(false);
    expect(s.safeParse({ x: 1 }).success).toBe(false);
  });
  it('is said in words on the card, and its failures in the board\'s words', async () => {
    const { jobDoing, jobProblem } = await import('./card-look');
    const { refusalWords } = await import('./job-words');
    const now = Date.parse('2026-11-29T12:00:00Z');
    const j: RomJobView = {
      id: 'j', seq: 4, kind: 'fwadapter', args: {}, state: 'failed', error: 'needs SWD install', result: null,
      createdAt: new Date(now - 60_000).toISOString(), doneAt: new Date(now - 30_000).toISOString(),
    };
    expect(jobDoing({ ...j, state: 'pending' }, [])).toBe('Updating the adapters…');
    expect(jobProblem([j], [], now)?.words)
      .toBe('Updating the adapters did not work: This adapter needs a one-time SWD install before it can update over the link.');
    expect(refusalWords('fw_not_due')).toBe('The adapters have no firmware update waiting');
    expect(refusalWords('the new firmware did not start')).toMatch(/went back to its old one/);
  });
});
