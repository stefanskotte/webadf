import { describe, it, expect, vi, beforeEach } from 'vitest';

const requireDevice = vi.fn<(r: Request) => Promise<{ deviceId: string; orgId: string }>>(
  async () => ({ deviceId: 'dev-1', orgId: 'org-1' }),
);
vi.mock('@/lib/device-auth', () => ({
  requireDevice: (r: Request) => requireDevice(r),
  deviceAuthResponse: () => null,
}));

type RecordStatusArg = {
  preload?: { sha256: string; state: 'loading' | 'ready' } | null;
  displayLayouts?: boolean; displayVersion?: number; displayError?: string | null;
  sel1Wired?: boolean; df1Seen?: boolean;
  server?: { custom: boolean; tls: 'verify' | 'noverify' };
  mountedSha256?: string | null;
  i2c?: number[];
  lastBoot?: unknown; nfcFail?: string; upKey?: string;
  wifi?: { nets: string[]; cur: number; ack: number; res: string | null; setup: number };
  origDrive?: { mode: string; version: number; present: boolean; active: boolean };
  kind?: 'floppy' | 'combo';
};
// recordStatus returns the device's kind from its own write (a floppy's report needs no further query).
const recordStatus = vi.fn<(deviceId: string, s: RecordStatusArg) => Promise<{ kind: string } | null>>(
  async () => ({ kind: 'rom' }),
);
vi.mock('@/lib/mount', () => ({
  recordStatus: (deviceId: string, s: RecordStatusArg) => recordStatus(deviceId, s),
}));

// The ROM board report (rom boards): the device's kind is read, then the parsed state stored.
const recordRomState = vi.fn<(deviceId: string, st: unknown) => Promise<{ addDone: boolean }>>(async () => ({ addDone: false }));
vi.mock('@/lib/rom/board', () => ({ recordRomState: (id: string, st: unknown) => recordRomState(id, st) }));
vi.mock('@/lib/rom/menu', () => ({ sendMenuAfterAdd: async () => undefined }));
// The automatic main board offer (fw-offer.ts): called after every ROM board report, best effort.
const offerRomFirmware = vi.fn<(deviceId: string) => Promise<unknown>>(async () => null);
vi.mock('@/lib/rom/fw-offer', () => ({ offerRomFirmware: (id: string) => offerRomFirmware(id) }));
// The route reads nothing of its own: any database call from it is a test failure.
const getDbCalls = vi.fn();
vi.mock('@/db', () => ({ getDb: () => { getDbCalls(); throw new Error('the status route must not query by itself'); } }));

const SHA = 'a'.repeat(64);
const post = (body: unknown) => new Request('http://test/api/device/status', {
  method: 'POST', headers: { 'content-type': 'application/json' }, body: JSON.stringify(body),
});

beforeEach(() => vi.clearAllMocks());

// Task 7 (multi-disk spec §3.5): the board's idle-slot preload is telemetry,
// like trackMaxBytes/playsHd -- dropped when malformed, never a 400 (the same
// rule the comment above updateProtocol in route.ts states for the other
// four fields).
describe('POST /api/device/status -- preload', () => {
  it('passes preload {sha256, state} through to recordStatus', async () => {
    const { POST } = await import('./route');
    const res = await POST(post({ mountedSha256: null, preload: { sha256: SHA, state: 'ready' } }));
    expect(res.status).toBe(204);
    expect(recordStatus).toHaveBeenCalledTimes(1);
    const call = recordStatus.mock.calls[0]!;
    expect(call[0]).toBe('dev-1');
    expect(call[1].preload).toEqual({ sha256: SHA, state: 'ready' });
  });

  it('passes preload: null through to recordStatus', async () => {
    const { POST } = await import('./route');
    const res = await POST(post({ mountedSha256: null, preload: null }));
    expect(res.status).toBe(204);
    expect(recordStatus.mock.calls[0]![1].preload).toBeNull();
  });

  it('drops a malformed preload silently -- never a 400 -- and reports preload: undefined', async () => {
    const { POST } = await import('./route');
    const res = await POST(post({ mountedSha256: null, preload: { sha256: 'x' } }));
    expect(res.status).toBe(204);
    expect(recordStatus).toHaveBeenCalledTimes(1);
    expect(recordStatus.mock.calls[0]![1].preload).toBeUndefined();
  });
});

// OLED layouts spec §7: capability, the board's ack, and its rejection reason.
describe('POST /api/device/status -- display', () => {
  it('passes displayLayouts, displayVersion and displayError through', async () => {
    const { POST } = await import('./route');
    const res = await POST(post({
      mountedSha256: null, displayLayouts: true, displayVersion: 4, displayError: 'title: w below 12',
    }));
    expect(res.status).toBe(204);
    const s = recordStatus.mock.calls[0]![1];
    expect(s).toMatchObject({ displayLayouts: true, displayVersion: 4, displayError: 'title: w below 12' });
  });

  it('passes displayError: null (applied) through as null', async () => {
    const { POST } = await import('./route');
    await POST(post({ mountedSha256: null, displayLayouts: true, displayVersion: 4, displayError: null }));
    expect(recordStatus.mock.calls[0]![1].displayError).toBeNull();
  });

  it('drops malformed display telemetry -- never a 400', async () => {
    const { POST } = await import('./route');
    const res = await POST(post({
      mountedSha256: null, displayLayouts: 'yes', displayVersion: 4294967295, displayError: 42,
    }));
    expect(res.status).toBe(204);
    const s = recordStatus.mock.calls[0]![1];
    expect(s.displayLayouts).toBeUndefined();
    expect(s.displayVersion).toBeUndefined();
    expect(s.displayError).toBeUndefined();
  });

  it('truncates a displayError over 80 characters (never drops it, or a rejection reads as applied)', async () => {
    const { POST } = await import('./route');
    const res = await POST(post({
      mountedSha256: null, displayLayouts: true, displayVersion: 5, displayError: 'y'.repeat(81) + 'z',
    }));
    expect(res.status).toBe(204);
    const s = recordStatus.mock.calls[0]![1];
    expect(s.displayError).toBe('y'.repeat(80));
    expect(s.displayVersion).toBe(5);
  });
});

describe('POST /api/device/status -- DF1 telemetry', () => {
  it('passes sel1Wired and df1Seen through, and drops malformed values instead of rejecting', async () => {
    const { POST } = await import('./route');
    let res = await POST(post({ mountedSha256: null, sel1Wired: true, df1Seen: false }));
    expect(res.status).toBe(204);
    expect(recordStatus).toHaveBeenLastCalledWith('dev-1', expect.objectContaining({ sel1Wired: true, df1Seen: false }));
    res = await POST(post({ mountedSha256: null, sel1Wired: 'yes', df1Seen: 3 }));
    expect(res.status).toBe(204);
    expect(recordStatus).toHaveBeenLastCalledWith('dev-1', expect.objectContaining({ sel1Wired: undefined, df1Seen: undefined }));
  });
});

describe('POST /api/device/status -- DF1 setting', () => {
  it('passes secondDrive, driveVersion and df1Sha256 through, and drops malformed values', async () => {
    const { POST } = await import('./route');
    const sha = 'a'.repeat(64);
    let res = await POST(post({ mountedSha256: null, secondDrive: 'df1', driveVersion: 3, df1Sha256: sha }));
    expect(res.status).toBe(204);
    expect(recordStatus).toHaveBeenLastCalledWith('dev-1', expect.objectContaining({ secondDrive: 'df1', driveVersion: 3, df1Sha256: sha }));
    res = await POST(post({ mountedSha256: null, secondDrive: 'df2', driveVersion: -1, df1Sha256: 'zz' }));
    expect(res.status).toBe(204);
    expect(recordStatus).toHaveBeenLastCalledWith('dev-1', expect.objectContaining({ secondDrive: undefined, driveVersion: undefined, df1Sha256: undefined }));
  });
});

describe('POST /api/device/status -- Network mode (Phase 3)', () => {
  it('passes secondDrive net and the net tail through', async () => {
    const { POST } = await import('./route');
    const net = { driver: 4, amigaIp: '172.16.10.231', framesIn: 12, framesOut: 30 };
    const res = await POST(post({ mountedSha256: null, secondDrive: 'net', driveVersion: 2, net }));
    expect(res.status).toBe(204);
    expect(recordStatus).toHaveBeenLastCalledWith('dev-1', expect.objectContaining({ secondDrive: 'net', net }));
  });
  it('drops a malformed net field by field, never the report', async () => {
    const { POST } = await import('./route');
    const res = await POST(post({ mountedSha256: null, secondDrive: 'net',
      net: { driver: -1, amigaIp: '999.1.1.1x', framesIn: 1.5, framesOut: 7 } }));
    expect(res.status).toBe(204);
    expect(recordStatus).toHaveBeenLastCalledWith('dev-1', expect.objectContaining({
      net: { driver: undefined, amigaIp: undefined, framesIn: undefined, framesOut: 7 } }));
    await POST(post({ mountedSha256: null, net: 'garbage' }));
    expect(recordStatus).toHaveBeenLastCalledWith('dev-1', expect.objectContaining({ net: undefined }));
  });
});

// Board server override (fw 1.13.0): telemetry, dropped when malformed, never a 400.
describe('POST /api/device/status -- server', () => {
  it('passes server {custom, tls} through to recordStatus', async () => {
    const { POST } = await import('./route');
    const res = await POST(post({ mountedSha256: null, server: { custom: true, tls: 'noverify' } }));
    expect(res.status).toBe(204);
    expect(recordStatus.mock.calls[0]![1].server).toEqual({ custom: true, tls: 'noverify' });
  });

  it('drops a malformed server but still records mountedSha256', async () => {
    const { POST } = await import('./route');
    const res = await POST(post({ mountedSha256: SHA, server: { custom: 'yes', tls: 'verify' } }));
    expect(res.status).toBe(204);
    const s = recordStatus.mock.calls[0]![1];
    expect(s.server).toBeUndefined();
    expect(s.mountedSha256).toBe(SHA);
  });

  it('drops a server whose tls is not verify/noverify', async () => {
    const { POST } = await import('./route');
    const res = await POST(post({ mountedSha256: null, server: { custom: true, tls: 'off' } }));
    expect(res.status).toBe(204);
    expect(recordStatus.mock.calls[0]![1].server).toBeUndefined();
  });
});

// The boot I2C scan (fw 1.17.0): telemetry, validated strictly and dropped -- never a 400 -- when malformed.
describe('POST /api/device/status -- i2c', () => {
  it('passes the scan through, the empty list included', async () => {
    const { POST } = await import('./route');
    expect((await POST(post({ mountedSha256: null, i2c: [40, 60] }))).status).toBe(204);
    expect(recordStatus.mock.calls[0]![1].i2c).toEqual([40, 60]);
    await POST(post({ mountedSha256: null, i2c: [] }));
    expect(recordStatus.mock.calls[1]![1].i2c).toEqual([]);
  });
  it('is undefined when absent (older firmware)', async () => {
    const { POST } = await import('./route');
    await POST(post({ mountedSha256: null }));
    expect(recordStatus.mock.calls[0]![1].i2c).toBeUndefined();
  });
  it('drops a malformed scan whole but still records mountedSha256', async () => {
    const { POST } = await import('./route');
    for (const bad of [[7], [0x78], [40.5], ['40'], [8, 9, 10, 11, 12, 13, 14, 15, 16], '40,60', null, { a: 1 }]) {
      recordStatus.mockClear();
      const res = await POST(post({ mountedSha256: SHA, i2c: bad }));
      expect(res.status).toBe(204);
      const s = recordStatus.mock.calls[0]![1];
      expect(s.i2c).toBeUndefined();
      expect(s.mountedSha256).toBe(SHA);
    }
  });
});

// The boot trail and the newest tag failure (fw 1.18.2): telemetry, dropped -- never a 400 -- when malformed.
describe('POST /api/device/status -- lastBoot and nfcFail', () => {
  it('passes them through', async () => {
    const { POST } = await import('./route');
    const lastBoot = { reset: 'watchdog', c0: 'i2c', up0: 0, c1: 'wifi', up1: 0, upd: 'i2c' };
    expect((await POST(post({ mountedSha256: null, lastBoot, nfcFail: 'locked:0x14@A2' }))).status).toBe(204);
    expect(recordStatus.mock.calls[0]![1].lastBoot).toEqual(lastBoot);
    expect(recordStatus.mock.calls[0]![1].nfcFail).toBe('locked:0x14@A2');
  });
  it('drops malformed ones whole but still records mountedSha256', async () => {
    const { POST } = await import('./route');
    for (const [lastBoot, nfcFail] of [[{ reset: 'meltdown' }, 'x'.repeat(40)], ['watchdog', 7], [null, null],
      [{ reset: 'glitch', c0: 'warp' }, 'locked\n[device x] forged log line'], [7, 'LOCKED:0x14@A2']]) {
      recordStatus.mockClear();
      expect((await POST(post({ mountedSha256: SHA, lastBoot, nfcFail }))).status).toBe(204);
      const s = recordStatus.mock.calls[0]![1];
      expect(s.lastBoot).toBeUndefined();
      expect(s.nfcFail).toBeUndefined();
      expect(s.mountedSha256).toBe(SHA);
    }
  });
});

describe('POST /api/device/status -- upKey (fw 1.19.0)', () => {
  it('passes 4 lower-case hex digits through, and drops anything else without a 400', async () => {
    const { POST } = await import('./route');
    expect((await POST(post({ mountedSha256: null, upKey: 'ab12' }))).status).toBe(204);
    expect(recordStatus.mock.calls[0]![1].upKey).toBe('ab12');
    for (const upKey of ['AB12', 'ab1', 'ab123', 'zz12', 12]) {
      recordStatus.mockClear();
      expect((await POST(post({ mountedSha256: null, upKey }))).status).toBe(204);
      expect(recordStatus.mock.calls[0]![1].upKey).toBeUndefined();
    }
  });
});

// Wi-Fi networks (2026-11-15, src/lib/wifi-networks.ts): telemetry, dropped whole when malformed -- never a 400.
describe('POST /api/device/status -- wifi', () => {
  const wifi = { nets: ['486f6d65', '70686f6e65'], cur: 0, ack: 3, res: 'ok', setup: 540 };
  it('passes the tail through as the board sent it', async () => {
    const { POST } = await import('./route');
    expect((await POST(post({ mountedSha256: null, wifi }))).status).toBe(204);
    expect(recordStatus.mock.calls[0]![1].wifi).toEqual(wifi);
    await POST(post({ mountedSha256: null, wifi: { ...wifi, cur: -1, res: null, setup: 0, nets: [] } }));
    expect(recordStatus.mock.calls[1]![1].wifi).toEqual({ nets: [], cur: -1, ack: 3, res: null, setup: 0 });
  });
  it('is undefined when absent (it rides only when it changed, and older firmware never sends it)', async () => {
    const { POST } = await import('./route');
    await POST(post({ mountedSha256: null }));
    expect(recordStatus.mock.calls[0]![1].wifi).toBeUndefined();
  });
  it('drops a malformed tail whole but still records mountedSha256', async () => {
    const { POST } = await import('./route');
    for (const bad of [
      { ...wifi, nets: ['Home'] }, { ...wifi, nets: ['41', '42', '43', '44', '45'] }, { ...wifi, cur: 4 },
      { ...wifi, ack: -1 }, { ...wifi, ack: 4294967295 }, { ...wifi, setup: 3601 }, { ...wifi, nets: ['4100'] },
      'wifi', null,
    ]) {
      recordStatus.mockClear();
      const res = await POST(post({ mountedSha256: SHA, wifi: bad }));
      expect(res.status).toBe(204);
      const s = recordStatus.mock.calls[0]![1];
      expect(s.wifi).toBeUndefined();
      expect(s.mountedSha256).toBe(SHA);
    }
  });
});

// Original drive (rev C, 2026-11-19, src/lib/orig-drive.ts): telemetry, dropped whole when malformed -- never a 400.
describe('POST /api/device/status -- origDrive', () => {
  const origDrive = { mode: 'auto', version: 2, present: true, active: true };
  it('passes origDrive through', async () => {
    const { POST } = await import('./route');
    expect((await POST(post({ mountedSha256: null, origDrive }))).status).toBe(204);
    expect(recordStatus.mock.calls[0]![1].origDrive).toEqual(origDrive);
    await POST(post({ mountedSha256: null, origDrive: { mode: 'off', version: 0, present: false, active: false } }));
    expect(recordStatus.mock.calls[1]![1].origDrive).toEqual({ mode: 'off', version: 0, present: false, active: false });
  });
  it('leaves it undefined when absent', async () => {
    const { POST } = await import('./route');
    await POST(post({ mountedSha256: null }));
    expect(recordStatus.mock.calls[0]![1].origDrive).toBeUndefined();
  });
  it('drops a malformed origDrive whole and still records the report', async () => {
    const { POST } = await import('./route');
    for (const bad of [
      { ...origDrive, mode: 'on' }, { ...origDrive, version: -1 }, { ...origDrive, version: 4294967295 },
      { ...origDrive, present: 'yes' }, { mode: 'auto', version: 1, present: true }, 'auto', null,
    ]) {
      recordStatus.mockClear();
      const res = await POST(post({ mountedSha256: SHA, origDrive: bad }));
      expect(res.status).toBe(204);
      const s = recordStatus.mock.calls[0]![1];
      expect(s.mountedSha256).toBe(SHA);
      expect(s.origDrive).toBeUndefined();
    }
  });
});

// Boot once (2026-11-28): the board marks a once image "o":1 (rom_report.c), only when set.
describe('POST /api/device/status -- rom once images', () => {
  const rom = (images: unknown[]) => ({
    bus: 16, adapters: ['ok'], free: 0, running: 0, default: 0, images, jobAck: 0, job: null,
  });
  it('stores a once image as once: true and a kept one without it', async () => {
    const { POST } = await import('./route');
    const res = await POST(post({ mountedSha256: null, rom: rom([
      { size: 524288, crc: 'aaaaaaaa', ver: 47, rev: 111 }, { size: 262144, crc: 'bbbbbbbb', ver: null, rev: null, o: 1 },
    ]) }));
    expect(res.status).toBe(204);
    const st = recordRomState.mock.calls[0]![1] as { images: Record<string, unknown>[] };
    expect(st.images[0]).toEqual({ size: 524288, crc: 'aaaaaaaa', ver: 47, rev: 111 });
    expect(st.images[1]).toEqual({ size: 262144, crc: 'bbbbbbbb', ver: null, rev: null, once: true });
  });
});

// wifirom OTA (Task 5): a ROM board's report is followed by the automatic offer, after the report is recorded.
describe('POST /api/device/status -- the automatic main board offer', () => {
  const rom = { bus: 16, adapters: ['ok'], free: 0, running: 0, default: 0, images: [], jobAck: 0, job: null };
  it('a ROM board report asks for the offer after recording it', async () => {
    const { POST } = await import('./route');
    const res = await POST(post({ mountedSha256: null, firmwareVersion: '0.2.0+gabc', updateProtocol: 1, rom }));
    expect(res.status).toBe(204);
    expect(offerRomFirmware).toHaveBeenCalledWith('dev-1');
    expect(recordStatus.mock.invocationCallOrder[0]).toBeLessThan(offerRomFirmware.mock.invocationCallOrder[0]);
  });
  it('a ROM board report without a rom object is offered too (the kind decides)', async () => {
    const { POST } = await import('./route');
    expect((await POST(post({ mountedSha256: null, updateProtocol: 1 }))).status).toBe(204);
    expect(offerRomFirmware).toHaveBeenCalledTimes(1);
  });
  it('an offer that throws never costs the report', async () => {
    offerRomFirmware.mockRejectedValueOnce(new Error('db down'));
    const { POST } = await import('./route');
    expect((await POST(post({ mountedSha256: null, updateProtocol: 1, rom }))).status).toBe(204);
  });
  it('a floppy report (updateProtocol and all) does no further query and no ROM follow-up', async () => {
    recordStatus.mockResolvedValueOnce({ kind: 'floppy' });
    const { POST } = await import('./route');
    expect((await POST(post({ mountedSha256: null, firmwareVersion: '1.2.0+g1', updateProtocol: 1 }))).status).toBe(204);
    expect(getDbCalls).not.toHaveBeenCalled();
    expect(offerRomFirmware).not.toHaveBeenCalled();
    expect(recordRomState).not.toHaveBeenCalled();
  });
  it('a floppy report carrying a rom object is still not a ROM board', async () => {
    recordStatus.mockResolvedValueOnce({ kind: 'floppy' });
    const { POST } = await import('./route');
    expect((await POST(post({ mountedSha256: null, rom }))).status).toBe(204);
    expect(recordRomState).not.toHaveBeenCalled();
    expect(offerRomFirmware).not.toHaveBeenCalled();
  });
  it('a row gone mid-report: nothing more', async () => {
    recordStatus.mockResolvedValueOnce(null);
    const { POST } = await import('./route');
    expect((await POST(post({ mountedSha256: null, rom }))).status).toBe(204);
    expect(offerRomFirmware).not.toHaveBeenCalled();
  });
});

// Combined board (spec 2026-12-02 §6, Ruling 3): the report's top-level kind goes to recordStatus (which moves the row
// floppy <-> combo); a combo board's rom object is kept like a ROM board's, but it is never offered wifirom firmware.
describe('POST /api/device/status -- combined board kind', () => {
  const rom = { bus: 16, adapters: ['ok'], free: 0, running: 0, default: 0, images: [], jobAck: 0, job: null };

  it('passes kind "combo" through to recordStatus', async () => {
    recordStatus.mockResolvedValueOnce({ kind: 'combo' });
    const { POST } = await import('./route');
    expect((await POST(post({ mountedSha256: null, firmwareVersion: '1.0.0+g1', kind: 'combo' }))).status).toBe(204);
    expect(recordStatus.mock.calls[0]![1].kind).toBe('combo');
  });

  it('passes kind "floppy" through too', async () => {
    recordStatus.mockResolvedValueOnce({ kind: 'floppy' });
    const { POST } = await import('./route');
    expect((await POST(post({ mountedSha256: null, kind: 'floppy' }))).status).toBe(204);
    expect(recordStatus.mock.calls[0]![1].kind).toBe('floppy');
  });

  it('an absent kind reaches recordStatus as undefined', async () => {
    recordStatus.mockResolvedValueOnce({ kind: 'floppy' });
    const { POST } = await import('./route');
    expect((await POST(post({ mountedSha256: null }))).status).toBe(204);
    expect(recordStatus.mock.calls[0]![1].kind).toBeUndefined();
  });

  it('drops kind "rom" (a board never claims to be a ROM main board here) or garbage, never a 400', async () => {
    const { POST } = await import('./route');
    for (const kind of ['rom', 'toaster', 7]) {
      recordStatus.mockResolvedValueOnce({ kind: 'floppy' });
      expect((await POST(post({ mountedSha256: null, kind }))).status).toBe(204);
    }
    expect(recordStatus).toHaveBeenCalledTimes(3);
    for (const c of recordStatus.mock.calls) expect(c[1].kind).toBeUndefined();
  });

  it('a combo board report keeps its rom object, and is not offered wifirom firmware', async () => {
    recordStatus.mockResolvedValueOnce({ kind: 'combo' });
    const { POST } = await import('./route');
    expect((await POST(post({ mountedSha256: null, firmwareVersion: '1.0.0+g1', updateProtocol: 1, kind: 'combo', rom }))).status).toBe(204);
    expect(recordRomState).toHaveBeenCalledTimes(1);
    expect(recordRomState.mock.calls[0]![0]).toBe('dev-1');
    expect(offerRomFirmware).not.toHaveBeenCalled();
    expect(getDbCalls).not.toHaveBeenCalled();
  });
});
