// Route tests for GET /api/device/poll, for the parts the long-hold loop
// still lets a unit test reach: nfcAck parsing (task 4, spec §5.3) and
// whether nfcWrite is included. Every case below resolves on the FIRST
// tick -- either nfcMoved or firmwareMoved is engineered to be true, so the
// route returns immediately and the test never has to wait through the
// route's real setTimeout hold. The "nothing moved, hold to 204" path is
// NOT covered here: that needs the loop to actually sleep for up to 25 s,
// which is what src/app/api/device/poll's e2e coverage (task 8) exercises
// end to end instead.

import { describe, it, expect, vi, beforeEach } from 'vitest';
import type { PollTick, DesiredState } from '@/lib/mount';
import { DC_TITLE_MAX } from '@/lib/device-limits';
import { PAULANET_DISK_PREVIOUS, PAULANET_DISK_SHA256 } from '@/lib/paulanet-disk';

const requireDevice = vi.fn<(r: Request) => Promise<{ deviceId: string; orgId: string }>>(
  async () => ({ deviceId: 'dev-1', orgId: 'org-1' }),
);
const touchLastSeen = vi.fn<(...a: unknown[]) => Promise<void>>(async () => undefined);
const readPollTick = vi.fn<() => Promise<PollTick | null>>();
const readDesired = vi.fn<() => Promise<DesiredState | null>>(
  async () => ({ version: 1, desired: null }),
);
const readFirmwareInstruction = vi.fn(async () => null);
const markNetNextSent = vi.fn<(deviceId: string, v: number, opts?: { bumpDf1?: boolean }) => Promise<void>>(
  async () => undefined,
);

vi.mock('@/lib/device-auth', () => ({
  requireDevice: (r: Request) => requireDevice(r),
  deviceAuthResponse: () => null,
}));
vi.mock('@/lib/mount', () => ({
  touchLastSeen: (...a: unknown[]) => touchLastSeen(...a),
  readPollTick: () => readPollTick(),
  readDesired: () => readDesired(),
  readFirmwareInstruction: () => readFirmwareInstruction(),
  markNetNextSent: (deviceId: string, v: number, opts?: { bumpDf1?: boolean }) =>
    opts === undefined ? markNetNextSent(deviceId, v) : markNetNextSent(deviceId, v, opts),
}));

type NfcRow = {
  nfcWriteSeq: number; nfcWriteDiskId: string | null;
  nfcWriteExpiresAt: Date | null; nfcWriteResultSeq: number | null; title: string | null;
};
const readNfcWriteRow = vi.fn<() => Promise<NfcRow | null>>();
vi.mock('@/lib/nfc/store', () => ({ readNfcWriteRow: () => readNfcWriteRow() }));

const readNextForPoll = vi.fn<(deviceId: string, orgId: string) => Promise<{ diskId: string; sha256: string; diskNo: number } | null>>();
vi.mock('@/lib/next-disk', () => ({
  readNextForPoll: (deviceId: string, orgId: string) => readNextForPoll(deviceId, orgId),
}));
const readDf1ForPoll = vi.fn<(deviceId: string) => Promise<{ v: number; sha256: string | null }>>();
vi.mock('@/lib/df1-store', () => ({ readDf1ForPoll: (deviceId: string) => readDf1ForPoll(deviceId) }));

const recordSendRx = vi.fn(async () => undefined);
const failWritesWhenOff = vi.fn(async () => ({ rows: 0, requests: 0 }));
vi.mock('@/lib/transfers', () => ({
  recordSendRx: (...a: unknown[]) => recordSendRx(...(a as [])),
  failWritesWhenOff: (...a: unknown[]) => failWritesWhenOff(...(a as [])),
}));
const nextRomJob = vi.fn<(deviceId: string, romAck: number, now: Date, romBoot: string | null) => Promise<{ seq: number; kind: string; args: object } | null>>(async () => null);
vi.mock('@/lib/rom/jobs', () => ({
  nextRomJob: (d: string, a: number, n: Date, b: string | null) => nextRomJob(d, a, n, b),
  ROM_BOOT_RE: /^[0-9a-f]{8}$/,
}));
vi.mock('@/db', () => ({ getDb: () => ({}) }));
type QbWire = { version: number; sha256: string | null; diskId: string; title: string; label: string };
const readQuickBootForPoll = vi.fn<(deviceId: string) => Promise<QbWire | null>>(
  async () => ({ version: 0, sha256: null, diskId: '', title: '', label: '' }),
);
vi.mock('@/lib/quick-boot-store', () => ({ readQuickBootForPoll: (id: string) => readQuickBootForPoll(id) }));
const standbyOf = vi.fn(async (_db: unknown, _id: string) => ({ standby: false, other: null }));
vi.mock('@/lib/amiga-link', () => ({ standbyOf: (db: unknown, id: string) => standbyOf(db, id) }));

const get = (qs = '') => new Request(`http://test/api/device/poll${qs}`);

const baseTick = (over: Partial<PollTick> = {}): PollTick => ({
  version: 1, instructionVersion: 0, instructionAck: 0, nfcWriteSeq: 0, displayVersion: 0, secondDriveVersion: 0, secondDrive: 'off',
  secondDriveReported: null, secondDriveAppliedVersion: null, netNextSentVersion: null,
  df1Version: 0, sendVersion: 0, reqVersion: 0, wifiSeq: 0, romJobVersion: 0, quickBootVersion: 0, romNetVersion: 0, romNet: false, romNetPort: 'A', origDriveVersion: 0, origDrive: 'auto', df1Sha256: null, netDriverSeenAt: null, netAmigaIpLast: null, sameAmigaAs: null, ...over,
});

beforeEach(() => {
  vi.clearAllMocks();
  requireDevice.mockResolvedValue({ deviceId: 'dev-1', orgId: 'org-1' });
  readDesired.mockResolvedValue({ version: 1, desired: null });
  readFirmwareInstruction.mockResolvedValue(null);
  readNextForPoll.mockResolvedValue(null);
  readDf1ForPoll.mockResolvedValue({ v: 0, sha256: null });
});

describe('GET /api/device/poll -- nfcAck and nfcWrite', () => {
  it('wakes on the first tick when nfcWriteSeq has moved past nfcAck=0', async () => {
    readPollTick.mockResolvedValue(baseTick({ nfcWriteSeq: 1 }));
    readNfcWriteRow.mockResolvedValue({
      nfcWriteSeq: 1, nfcWriteDiskId: 'disk-1',
      nfcWriteExpiresAt: new Date(Date.now() + 60_000), nfcWriteResultSeq: null,
      title: 'Turrican II',
    });
    const { GET } = await import('./route');
    // since=1 matches the tick's version, so ONLY the nfcWriteSeq cursor
    // (never acknowledged: nfcAck=0) can be what wakes this.
    const res = await GET(get('?since=1&nfcAck=0'));
    expect(res.status).toBe(200);
    expect(await res.json()).toMatchObject({
      nfcWrite: { seq: 1, diskId: 'disk-1', title: 'Turrican II' },
    });
  });

  it('parses a PRESENT nfcAck exactly like since: a garbled value falls back to 0', async () => {
    readPollTick.mockResolvedValue(baseTick({ nfcWriteSeq: 1 }));
    readNfcWriteRow.mockResolvedValue({
      nfcWriteSeq: 1, nfcWriteDiskId: 'disk-1',
      nfcWriteExpiresAt: new Date(Date.now() + 60_000), nfcWriteResultSeq: null,
      title: 'Turrican II',
    });
    const { GET } = await import('./route');
    const res = await GET(get('?since=1&nfcAck=1abc'));
    expect(res.status).toBe(200);
    expect(await res.json()).toMatchObject({
      nfcWrite: { seq: 1, diskId: 'disk-1', title: 'Turrican II' },
    });
  });

  it('omits nfcWrite once nfcAck has caught up to nfcWriteSeq, even on a response woken by something else', async () => {
    // firmwareMoved forces the immediate return here; nfcAck=1 == nfcWriteSeq
    // means nfcMoved is false, so readNfcWriteRow must not even be consulted.
    readPollTick.mockResolvedValue(baseTick({ nfcWriteSeq: 1, instructionVersion: 1, instructionAck: 0 }));
    const { GET } = await import('./route');
    const res = await GET(get('?since=1&nfcAck=1'));
    expect(res.status).toBe(200);
    const body = await res.json();
    expect(body).not.toHaveProperty('nfcWrite');
    expect(readNfcWriteRow).not.toHaveBeenCalled();
  });

  it('bounds a long title to DC_TITLE_MAX before it goes on the wire (review round 1 finding)', async () => {
    // readNfcWriteRow can hand back games.title raw -- an unbounded `text`
    // column -- so the route itself must be what enforces the bound, the
    // same way readDesired bounds `game`. Mocking store.ts here means this
    // test only proves anything if the ROUTE does the slicing; a title this
    // long sailing through unbounded is exactly what review round 1 flagged
    // (a body over DC_POLL_BODY_BYTES the firmware can never parse at all).
    const longTitle = 'x'.repeat(1000);
    readPollTick.mockResolvedValue(baseTick({ nfcWriteSeq: 1 }));
    readNfcWriteRow.mockResolvedValue({
      nfcWriteSeq: 1, nfcWriteDiskId: 'disk-1',
      nfcWriteExpiresAt: new Date(Date.now() + 60_000), nfcWriteResultSeq: null,
      title: longTitle,
    });
    const { GET } = await import('./route');
    const res = await GET(get('?since=1&nfcAck=0'));
    expect(res.status).toBe(200);
    const body = await res.json();
    expect(body.nfcWrite.title.length).toBeLessThanOrEqual(DC_TITLE_MAX);
    expect(body.nfcWrite.title).toBe(longTitle.slice(0, DC_TITLE_MAX));
  });

  it('delivers a disarm (diskId and title both null) for an expired request, so the board can catch up', async () => {
    readPollTick.mockResolvedValue(baseTick({ nfcWriteSeq: 2 }));
    readNfcWriteRow.mockResolvedValue({
      nfcWriteSeq: 2, nfcWriteDiskId: 'disk-1',
      nfcWriteExpiresAt: new Date(Date.now() - 1000), // expired
      nfcWriteResultSeq: null, title: 'Turrican II',
    });
    const { GET } = await import('./route');
    const res = await GET(get('?since=1&nfcAck=0'));
    expect(res.status).toBe(200);
    expect(await res.json()).toMatchObject({
      nfcWrite: { seq: 2, diskId: null, title: null },
    });
  });

  it('a MISSING nfcAck means firmware that does not speak NFC: the hold holds (no wake, no nfcWrite)', async () => {
    // Firmware before 1.3.0 sends ?since= alone. Read as nfcAck=0, any
    // nfc_write_seq > 0 would wake every poll at once, forever -- that board
    // re-polls immediately and can never acknowledge. Absent must mean "not
    // an NFC board", so the only way out of this poll is the 25 s hold.
    vi.useFakeTimers();
    try {
      readPollTick.mockResolvedValue(baseTick({ nfcWriteSeq: 3 }));
      readNfcWriteRow.mockResolvedValue({
        nfcWriteSeq: 3, nfcWriteDiskId: 'disk-1',
        nfcWriteExpiresAt: new Date(Date.now() + 60_000), nfcWriteResultSeq: null,
        title: 'Turrican II',
      });
      const { GET } = await import('./route');
      let settled = false;
      const pending = GET(get('?since=1')).then((r) => { settled = true; return r; });
      await vi.advanceTimersByTimeAsync(5_000);
      expect(settled).toBe(false);
      await vi.advanceTimersByTimeAsync(25_000);
      const res = await pending;
      expect(res.status).toBe(204);
      expect(readNfcWriteRow).not.toHaveBeenCalled();
    } finally {
      vi.useRealTimers();
    }
  });
});

const desiredDisk = {
  sha256: 'a'.repeat(64), diskId: 'd1', gameId: 'g1', game: 'Game',
  diskNo: 1, diskCount: 2, label: 'L', writeProtected: false,
};

// Every case here wakes on the FIRST tick via firmwareMoved (instructionVersion
// ahead of instructionAck), same technique as the nfcWrite tests above -- `next`
// does not depend on nfc at all, so there is no need to touch nfcAck/nfcMoved.
describe('GET /api/device/poll -- next (multi-disk plan R1)', () => {
  const wake = () => baseTick({ instructionVersion: 1, instructionAck: 0 });

  it('carries next (minimal shape) when desired is present and a next disk exists', async () => {
    readPollTick.mockResolvedValue(wake());
    readDesired.mockResolvedValue({ version: 1, desired: desiredDisk });
    readNextForPoll.mockResolvedValue({ diskId: 'd2', sha256: 'b'.repeat(64), diskNo: 2 });
    const { GET } = await import('./route');
    const res = await GET(get('?since=1'));
    expect(res.status).toBe(200);
    const body = await res.json();
    expect(body.next).toEqual({ diskId: 'd2', sha256: 'b'.repeat(64), diskNo: 2 });
  });

  it('carries next: null when desired is present but there is no next disk (e.g. a single-disk title)', async () => {
    readPollTick.mockResolvedValue(wake());
    readDesired.mockResolvedValue({ version: 1, desired: desiredDisk });
    readNextForPoll.mockResolvedValue(null);
    const { GET } = await import('./route');
    const res = await GET(get('?since=1'));
    expect(res.status).toBe(200);
    const body = await res.json();
    expect(body).toHaveProperty('next', null);
  });

  it('omits next entirely (not even null) when nothing is desired, and never calls readNextForPoll', async () => {
    readPollTick.mockResolvedValue(wake());
    readDesired.mockResolvedValue({ version: 1, desired: null });
    const { GET } = await import('./route');
    const res = await GET(get('?since=1'));
    expect(res.status).toBe(200);
    const body = await res.json();
    expect(body).not.toHaveProperty('next');
    expect(readNextForPoll).not.toHaveBeenCalled();
  });

  // Network mode (spec 2026-10-12 §2, pre-flight I2). `applied`: the board has reported running Network for
  // the current setting version; `chosen`: the user picked Network, the board has not reported it yet.
  const applied = { secondDrive: 'net' as const, secondDriveVersion: 3, secondDriveReported: 'net' as const,
    secondDriveAppliedVersion: 3 };
  const chosen = { secondDrive: 'net' as const, secondDriveVersion: 3, secondDriveReported: 'df1' as const,
    secondDriveAppliedVersion: 2 };

  it('Network mode, applied: next is the PaulaNET driver disk, not the next disk of the set', async () => {
    readPollTick.mockResolvedValue(baseTick({ instructionVersion: 1, instructionAck: 0, ...applied,
      netNextSentVersion: 3 }));
    readDesired.mockResolvedValue({ version: 1, desired: desiredDisk });
    readNextForPoll.mockResolvedValue({ diskId: 'd2', sha256: 'b'.repeat(64), diskNo: 2 });
    const { GET } = await import('./route');
    const body = await (await GET(get('?since=1&driveAck=3'))).json();
    expect(body.next).toEqual({ diskId: 'paulanet', sha256: PAULANET_DISK_SHA256, diskNo: 1 });
    expect(readNextForPoll).not.toHaveBeenCalled();
    expect(markNetNextSent).not.toHaveBeenCalled();   // already sent at this version
  });

  it('Network mode, applied, with nothing desired: next is still the driver disk (ruling 6)', async () => {
    readPollTick.mockResolvedValue(baseTick({ instructionVersion: 1, instructionAck: 0, ...applied }));
    readDesired.mockResolvedValue({ version: 1, desired: null });
    const { GET } = await import('./route');
    const body = await (await GET(get('?since=1&driveAck=3'))).json();
    expect(body.next).toEqual({ diskId: 'paulanet', sha256: PAULANET_DISK_SHA256, diskNo: 1 });
    expect(readNextForPoll).not.toHaveBeenCalled();
  });

  it('Network mode chosen but not yet reported by the board: next is as in Next disk mode (I2)', async () => {
    readPollTick.mockResolvedValue(baseTick({ instructionVersion: 1, instructionAck: 0, ...chosen }));
    readDesired.mockResolvedValue({ version: 1, desired: desiredDisk });
    readNextForPoll.mockResolvedValue({ diskId: 'd2', sha256: 'b'.repeat(64), diskNo: 2 });
    const { GET } = await import('./route');
    const body = await (await GET(get('?since=1&driveAck=2'))).json();
    expect(body.next).toEqual({ diskId: 'd2', sha256: 'b'.repeat(64), diskNo: 2 });
    expect(body.secondDrive).toEqual({ seq: 3, mode: 'net' });
    expect(markNetNextSent).not.toHaveBeenCalled();
  });

  it('Network mode chosen but not yet reported, nothing desired: no next at all (I2)', async () => {
    readPollTick.mockResolvedValue(baseTick({ instructionVersion: 1, instructionAck: 0, ...chosen }));
    readDesired.mockResolvedValue({ version: 1, desired: null });
    const { GET } = await import('./route');
    expect(await (await GET(get('?since=1&driveAck=2'))).json()).not.toHaveProperty('next');
  });

  // Final review m1: a second save of 'net' while the board already runs Network bumps the version. Until the
  // board reports the new one, the poll used the non-Network rule and sent next: null (or the set's next),
  // ejecting the driver disk. The board is in Network either way, so the driver disk stays `next`; the wake
  // cursor is still keyed on the applied version.
  it('Network saved again while the board already reports Network at an older version: still the driver disk (m1)',
    async () => {
      readPollTick.mockResolvedValue(baseTick({ instructionVersion: 1, instructionAck: 0, ...applied,
        secondDriveVersion: 4, secondDriveAppliedVersion: 3, netNextSentVersion: 3 }));
      readDesired.mockResolvedValue({ version: 1, desired: desiredDisk });
      readNextForPoll.mockResolvedValue({ diskId: 'd2', sha256: 'b'.repeat(64), diskNo: 2 });
      const { GET } = await import('./route');
      const body = await (await GET(get('?since=1&driveAck=3'))).json();
      expect(body.secondDrive).toEqual({ seq: 4, mode: 'net' });
      expect(body.next).toEqual({ diskId: 'paulanet', sha256: PAULANET_DISK_SHA256, diskNo: 1 });
      expect(readNextForPoll).not.toHaveBeenCalled();
      expect(markNetNextSent).not.toHaveBeenCalled();   // the cursor waits for the applied version
    });

  it('...and with nothing desired: the driver disk, never next: null (m1)', async () => {
    readPollTick.mockResolvedValue(baseTick({ instructionVersion: 1, instructionAck: 0, ...applied,
      secondDriveVersion: 4, secondDriveAppliedVersion: 3 }));
    readDesired.mockResolvedValue({ version: 1, desired: null });
    const { GET } = await import('./route');
    const body = await (await GET(get('?since=1&driveAck=3'))).json();
    expect(body.next).toEqual({ diskId: 'paulanet', sha256: PAULANET_DISK_SHA256, diskNo: 1 });
  });

  it('Network saved again, board on the older version: no driver-disk wake of its own (holds)', async () => {
    vi.useFakeTimers();
    try {
      readPollTick.mockResolvedValue(baseTick({ ...applied, secondDriveVersion: 4, secondDriveAppliedVersion: 3,
        netNextSentVersion: 3 }));
      const { GET } = await import('./route');
      const p = GET(get('?since=1&driveAck=4'));
      await vi.advanceTimersByTimeAsync(26_000);
      expect((await p).status).toBe(204);
      expect(markNetNextSent).not.toHaveBeenCalled();
    } finally {
      vi.useRealTimers();
    }
  });

  it('Network applied and never sent: wakes on its own once, carries the driver disk, records the cursor', async () => {
    // since and driveAck are both caught up: only the driver disk's cursor can wake this poll.
    readPollTick.mockResolvedValue(baseTick({ ...applied, netNextSentVersion: 2 }));
    readDesired.mockResolvedValue({ version: 1, desired: null });
    const { GET } = await import('./route');
    const res = await GET(get('?since=1&driveAck=3'));
    expect(res.status).toBe(200);
    expect((await res.json()).next).toEqual({ diskId: 'paulanet', sha256: PAULANET_DISK_SHA256, diskNo: 1 });
    expect(markNetNextSent).toHaveBeenCalledWith('dev-1', 3);
  });

  it('after a status report re-armed the cursor (null): the next poll wakes and sends the driver disk again', async () => {
    readPollTick.mockResolvedValue(baseTick({ ...applied, netNextSentVersion: null }));
    readDesired.mockResolvedValue({ version: 1, desired: null });
    const { GET } = await import('./route');
    const res = await GET(get('?since=1&driveAck=3'));
    expect(res.status).toBe(200);
    expect((await res.json()).next).toEqual({ diskId: 'paulanet', sha256: PAULANET_DISK_SHA256, diskNo: 1 });
    expect(markNetNextSent).toHaveBeenCalledWith('dev-1', 3);
  });

  it('Network applied and already sent at this version: holds (a cursor, not a flag)', async () => {
    vi.useFakeTimers();
    try {
      readPollTick.mockResolvedValue(baseTick({ ...applied, netNextSentVersion: 3 }));
      const { GET } = await import('./route');
      const p = GET(get('?since=1&driveAck=3'));
      await vi.advanceTimersByTimeAsync(26_000);
      expect((await p).status).toBe(204);
      expect(markNetNextSent).not.toHaveBeenCalled();
    } finally {
      vi.useRealTimers();
    }
  });

  it('Network chosen, not yet applied: no wake for the driver disk (holds)', async () => {
    vi.useFakeTimers();
    try {
      readPollTick.mockResolvedValue(baseTick({ ...chosen, secondDriveAppliedVersion: 3 }));   // acked, still df1
      const { GET } = await import('./route');
      const p = GET(get('?since=1&driveAck=3'));
      await vi.advanceTimersByTimeAsync(26_000);
      expect((await p).status).toBe(204);
    } finally {
      vi.useRealTimers();
    }
  });

  it('Next disk mode with nothing desired: still no next (unchanged)', async () => {
    readPollTick.mockResolvedValue(baseTick({ instructionVersion: 1, instructionAck: 0, secondDrive: 'df1',
      secondDriveReported: 'df1', secondDriveAppliedVersion: 0 }));
    readDesired.mockResolvedValue({ version: 1, desired: null });
    const { GET } = await import('./route');
    expect(await (await GET(get('?since=1&driveAck=0'))).json()).not.toHaveProperty('next');
  });

  it('places next after desired in the JSON body', async () => {
    readPollTick.mockResolvedValue(wake());
    readDesired.mockResolvedValue({ version: 1, desired: desiredDisk });
    readNextForPoll.mockResolvedValue({ diskId: 'd2', sha256: 'b'.repeat(64), diskNo: 2 });
    const { GET } = await import('./route');
    const res = await GET(get('?since=1'));
    const body = await res.json();
    const text = JSON.stringify(body);
    expect(text.indexOf('"next"')).toBeGreaterThan(text.indexOf('"desired"'));
  });
});

// OLED layouts (plan Global Constraints, "the display cursor"): the board sends
// &displayAck=<n>, the highest display version it has HANDLED (applied or
// rejected). The server wakes while display_version !== displayAck and ALWAYS
// carries displayVersion in a body answering a poll that sent displayAck --
// the board reads displayVersion < its ack as a server-side reset (re-pair).
describe('GET /api/device/poll -- displayAck and displayVersion', () => {
  it('wakes on the first tick when displayVersion has moved past displayAck, and carries it', async () => {
    readPollTick.mockResolvedValue(baseTick({ displayVersion: 3 }));
    const { GET } = await import('./route');
    // since=1 matches the tick's version: only the display cursor can wake this.
    const res = await GET(get('?since=1&nfcAck=0&displayAck=2'));
    expect(res.status).toBe(200);
    expect(await res.json()).toMatchObject({ displayVersion: 3 });
  });

  it('carries displayVersion on a body woken by something else, even when the board is caught up', async () => {
    readPollTick.mockResolvedValue(baseTick({ displayVersion: 5, instructionVersion: 1, instructionAck: 0 }));
    const { GET } = await import('./route');
    const res = await GET(get('?since=1&displayAck=5'));
    expect(res.status).toBe(200);
    expect(await res.json()).toMatchObject({ displayVersion: 5 });
  });

  it('carries a displayVersion BELOW the ack (a reset server row) on whatever wakes the poll', async () => {
    readPollTick.mockResolvedValue(baseTick({ displayVersion: 0, version: 2 }));
    const { GET } = await import('./route');
    const res = await GET(get('?since=1&displayAck=7'));
    expect(res.status).toBe(200);
    expect(await res.json()).toMatchObject({ displayVersion: 0 });
  });

  it('wakes when displayAck is ABOVE displayVersion (cross-boot re-pair: stale higher ack), and carries the lower version', async () => {
    // since=1 matches the tick's version and nothing else moved: only the
    // display mismatch can wake this. Before the fix (`>`), this held 30 s.
    readPollTick.mockResolvedValue(baseTick({ displayVersion: 2 }));
    const { GET } = await import('./route');
    const res = await GET(get('?since=1&nfcAck=0&displayAck=5'));
    expect(res.status).toBe(200);
    expect(await res.json()).toMatchObject({ displayVersion: 2 });
  });

  it('wakes when displayAck is above a row reset to displayVersion 0', async () => {
    readPollTick.mockResolvedValue(baseTick({ displayVersion: 0 }));
    const { GET } = await import('./route');
    const res = await GET(get('?since=1&displayAck=5'));
    expect(res.status).toBe(200);
    expect(await res.json()).toMatchObject({ displayVersion: 0 });
  });

  it('parses a garbled displayAck as 0 (never "caught up"), so a positive version wakes', async () => {
    readPollTick.mockResolvedValue(baseTick({ displayVersion: 1 }));
    const { GET } = await import('./route');
    const res = await GET(get('?since=1&displayAck=1abc'));
    expect(res.status).toBe(200);
    expect(await res.json()).toMatchObject({ displayVersion: 1 });
  });

  it('a MISSING displayAck (a board before 1.7.0) is never woken for display and gets no displayVersion', async () => {
    vi.useFakeTimers();
    try {
      readPollTick.mockResolvedValue(baseTick({ displayVersion: 4 }));
      const { GET } = await import('./route');
      let settled = false;
      const pending = GET(get('?since=1&nfcAck=0')).then((r) => { settled = true; return r; });
      await vi.advanceTimersByTimeAsync(5_000);
      expect(settled).toBe(false);
      await vi.advanceTimersByTimeAsync(25_000);
      expect((await pending).status).toBe(204);
    } finally {
      vi.useRealTimers();
    }
  });

  it('leaves displayVersion out of a woken body when the board sent no displayAck', async () => {
    readPollTick.mockResolvedValue(baseTick({ displayVersion: 4, instructionVersion: 1, instructionAck: 0 }));
    const { GET } = await import('./route');
    const res = await GET(get('?since=1'));
    expect(res.status).toBe(200);
    expect(await res.json()).not.toHaveProperty('displayVersion');
  });

  it('a caught-up board (displayAck = displayVersion) is not woken by the display', async () => {
    vi.useFakeTimers();
    try {
      readPollTick.mockResolvedValue(baseTick({ displayVersion: 4 }));
      const { GET } = await import('./route');
      let settled = false;
      const pending = GET(get('?since=1&displayAck=4')).then((r) => { settled = true; return r; });
      await vi.advanceTimersByTimeAsync(5_000);
      expect(settled).toBe(false);
      await vi.advanceTimersByTimeAsync(25_000);
      expect((await pending).status).toBe(204);
    } finally {
      vi.useRealTimers();
    }
  });
});

describe('GET /api/device/poll -- driveAck and secondDrive', () => {
  it('wakes on a driveAck mismatch and carries secondDrive inline', async () => {
    readPollTick.mockResolvedValue(baseTick({ secondDriveVersion: 2, secondDrive: 'df1' }));
    const { GET } = await import('./route');
    const res = await GET(get('?since=1&driveAck=1'));
    expect(res.status).toBe(200);
    expect((await res.json()).secondDrive).toEqual({ seq: 2, mode: 'df1' });
  });
  it('never wakes or sends secondDrive to a board without driveAck', async () => {
    readPollTick.mockResolvedValue(baseTick({ version: 2, secondDriveVersion: 5, secondDrive: 'df1' }));
    const { GET } = await import('./route');
    const body = await (await GET(get('?since=1'))).json();
    expect(body.secondDrive).toBeUndefined();
  });
  it('does not wake when driveAck matches, and a lone since-caught-up poll holds (204)', async () => {
    vi.useFakeTimers();
    try {
      readPollTick.mockResolvedValue(baseTick({ secondDriveVersion: 2, secondDrive: 'df1' }));
      const { GET } = await import('./route');
      const p = GET(get('?since=1&driveAck=2'));
      await vi.advanceTimersByTimeAsync(26_000);
      expect((await p).status).toBe(204);
    } finally {
      vi.useRealTimers();
    }
  });
});

// Original drive (rev C, 2026-11-19, src/lib/orig-drive.ts): the driveAck rule, for ?origAck= and `origDrive`.
describe('GET /api/device/poll -- origAck and origDrive', () => {
  it('wakes on an origAck mismatch and carries origDrive inline', async () => {
    readPollTick.mockResolvedValue(baseTick({ origDriveVersion: 2, origDrive: 'off' }));
    const { GET } = await import('./route');
    const res = await GET(get('?since=1&origAck=1'));
    expect(res.status).toBe(200);
    expect((await res.json()).origDrive).toEqual({ seq: 2, mode: 'off' });
  });
  it('wakes when origAck is ABOVE the version (a re-paired board) and carries the lower one', async () => {
    readPollTick.mockResolvedValue(baseTick({ origDriveVersion: 0, origDrive: 'auto' }));
    const { GET } = await import('./route');
    const res = await GET(get('?since=1&origAck=5'));
    expect(res.status).toBe(200);
    expect((await res.json()).origDrive).toEqual({ seq: 0, mode: 'auto' });
  });
  it('rides every body to a board that sent origAck, even when something else woke it', async () => {
    readPollTick.mockResolvedValue(baseTick({ version: 2, origDriveVersion: 3, origDrive: 'auto' }));
    const { GET } = await import('./route');
    const body = await (await GET(get('?since=1&origAck=3'))).json();
    expect(body.origDrive).toEqual({ seq: 3, mode: 'auto' });
  });
  it('never wakes or sends origDrive to a board without origAck', async () => {
    readPollTick.mockResolvedValue(baseTick({ version: 2, origDriveVersion: 5, origDrive: 'off' }));
    const { GET } = await import('./route');
    const body = await (await GET(get('?since=1&driveAck=0'))).json();
    expect(body.origDrive).toBeUndefined();
  });
  it('does not wake when origAck matches, and a lone since-caught-up poll holds (204)', async () => {
    vi.useFakeTimers();
    try {
      readPollTick.mockResolvedValue(baseTick({ origDriveVersion: 2, origDrive: 'auto' }));
      const { GET } = await import('./route');
      const p = GET(get('?since=1&origAck=2'));
      await vi.advanceTimersByTimeAsync(26_000);
      expect((await p).status).toBe(204);
    } finally {
      vi.useRealTimers();
    }
  });
});

describe('GET /api/device/poll -- df1Ack and df1 (spec 2026-10-14 §4.2)', () => {
  const P = 'e'.repeat(64);

  it('wakes on a df1Ack mismatch and carries the pick', async () => {
    readPollTick.mockResolvedValue(baseTick({ df1Version: 3 }));
    readDf1ForPoll.mockResolvedValue({ v: 3, sha256: P });
    const { GET } = await import('./route');
    const res = await GET(get('?since=1&driveAck=0&df1Ack=2'));
    expect(res.status).toBe(200);
    expect((await res.json()).df1).toEqual({ v: 3, sha256: P });
    expect(readDf1ForPoll).toHaveBeenCalledWith('dev-1');
  });

  it('wakes when df1Ack is ABOVE the version (a re-paired board) and carries the lower one', async () => {
    readPollTick.mockResolvedValue(baseTick({ df1Version: 0 }));
    readDf1ForPoll.mockResolvedValue({ v: 0, sha256: null });
    const { GET } = await import('./route');
    const res = await GET(get('?since=1&driveAck=0&df1Ack=7'));
    expect(res.status).toBe(200);
    expect((await res.json()).df1).toEqual({ v: 0, sha256: null });
  });

  it('rides every body to a board that sends df1Ack, also one woken by something else', async () => {
    readPollTick.mockResolvedValue(baseTick({ version: 2, df1Version: 4 }));
    readDf1ForPoll.mockResolvedValue({ v: 4, sha256: null });
    const { GET } = await import('./route');
    const body = await (await GET(get('?since=1&driveAck=0&df1Ack=4'))).json();
    expect(body.df1).toEqual({ v: 4, sha256: null });
  });

  it('a MISSING df1Ack (a board before 1.12.0) is never woken for a pick and never sent df1 (Review Focus 4)', async () => {
    readPollTick.mockResolvedValue(baseTick({ version: 2, df1Version: 5 }));
    const { GET } = await import('./route');
    const body = await (await GET(get('?since=1&driveAck=0'))).json();
    expect(body.df1).toBeUndefined();
    expect(readDf1ForPoll).not.toHaveBeenCalled();
  });

  it('parses a garbled df1Ack as 0 (never "caught up"), so a positive version wakes', async () => {
    readPollTick.mockResolvedValue(baseTick({ df1Version: 1 }));
    readDf1ForPoll.mockResolvedValue({ v: 1, sha256: P });
    const { GET } = await import('./route');
    const res = await GET(get('?since=1&driveAck=0&df1Ack=1x'));
    expect(res.status).toBe(200);
    expect((await res.json()).df1).toEqual({ v: 1, sha256: P });
  });

  it('places df1 after secondDrive in the JSON body', async () => {
    readPollTick.mockResolvedValue(baseTick({ df1Version: 1, secondDriveVersion: 1, secondDrive: 'df1' }));
    readDf1ForPoll.mockResolvedValue({ v: 1, sha256: P });
    const { GET } = await import('./route');
    const text = await (await GET(get('?since=1&driveAck=0&df1Ack=0'))).text();
    expect(text.indexOf('"df1":')).toBeGreaterThan(text.indexOf('"secondDrive":'));
  });

  it('does not wake when df1Ack matches, and a lone caught-up poll holds (204)', async () => {
    vi.useFakeTimers();
    try {
      readPollTick.mockResolvedValue(baseTick({ df1Version: 2 }));
      const { GET } = await import('./route');
      const p = GET(get('?since=1&driveAck=0&df1Ack=2'));
      await vi.advanceTimersByTimeAsync(26_000);
      expect((await p).status).toBe(204);
    } finally {
      vi.useRealTimers();
    }
  });
});

// fw 1.12.1 (&netPick=1): in Network mode the driver disk goes out as DF1's pick (`df1`), and `next` is DF0's next
// disk of the set again -- so Next stays instant in Network mode. A board without netPick keeps the 1.11 rules above.
describe('GET /api/device/poll -- netPick: the driver disk as DF1\'s pick (fw 1.12.1)', () => {
  const desiredDisk = { diskId: 'd1', sha256: 'a'.repeat(64), title: 'T', diskNo: 1, diskCount: 2 } as unknown as DesiredState['desired'];
  const applied = { secondDrive: 'net' as const, secondDriveVersion: 3, secondDriveReported: 'net' as const,
    secondDriveAppliedVersion: 3 };
  const chosen = { secondDrive: 'net' as const, secondDriveVersion: 3, secondDriveReported: 'df1' as const,
    secondDriveAppliedVersion: 2 };
  const NET = '?since=1&driveAck=3&df1Ack=5&netPick=1';

  it('Network applied: df1 names the driver disk, next is DF0\'s next disk of the set', async () => {
    readPollTick.mockResolvedValue(baseTick({ instructionVersion: 1, instructionAck: 0, ...applied,
      netNextSentVersion: 3, df1Version: 5 }));
    readDesired.mockResolvedValue({ version: 1, desired: desiredDisk });
    readNextForPoll.mockResolvedValue({ diskId: 'd2', sha256: 'b'.repeat(64), diskNo: 2 });
    readDf1ForPoll.mockResolvedValue({ v: 5, sha256: null });
    const { GET } = await import('./route');
    const body = await (await GET(get(NET))).json();
    expect(body.df1).toEqual({ v: 5, sha256: PAULANET_DISK_SHA256 });
    expect(body.next).toEqual({ diskId: 'd2', sha256: 'b'.repeat(64), diskNo: 2 });
  });

  it('Network applied, nothing desired: df1 names the driver disk, and there is no next', async () => {
    readPollTick.mockResolvedValue(baseTick({ instructionVersion: 1, instructionAck: 0, ...applied,
      netNextSentVersion: 3, df1Version: 5 }));
    readDf1ForPoll.mockResolvedValue({ v: 5, sha256: null });
    const { GET } = await import('./route');
    const body = await (await GET(get(NET))).json();
    expect(body.df1).toEqual({ v: 5, sha256: PAULANET_DISK_SHA256 });
    expect(body).not.toHaveProperty('next');
  });

  it('Network applied, never sent: the one-shot wake moves the DF1 cursor too, before df1 is read', async () => {
    readPollTick.mockResolvedValue(baseTick({ ...applied, netNextSentVersion: 2, df1Version: 5 }));
    const order: string[] = [];
    markNetNextSent.mockImplementation(async () => { order.push('mark'); });
    readDf1ForPoll.mockImplementation(async () => { order.push('read'); return { v: 6, sha256: null }; });
    const { GET } = await import('./route');
    const res = await GET(get(NET));
    expect(res.status).toBe(200);
    expect(markNetNextSent).toHaveBeenCalledWith('dev-1', 3, { bumpDf1: true });
    expect(order).toEqual(['mark', 'read']);
    expect((await res.json()).df1).toEqual({ v: 6, sha256: PAULANET_DISK_SHA256 });
  });

  it('Network saved again while the board still reports Network: keeps the driver disk in df1 (m1)', async () => {
    readPollTick.mockResolvedValue(baseTick({ instructionVersion: 1, instructionAck: 0, ...applied,
      secondDriveVersion: 4, secondDriveAppliedVersion: 3, netNextSentVersion: 3, df1Version: 6 }));
    readDf1ForPoll.mockResolvedValue({ v: 6, sha256: null });
    const { GET } = await import('./route');
    const body = await (await GET(get(NET))).json();
    expect(body.df1).toEqual({ v: 6, sha256: PAULANET_DISK_SHA256 });
    expect(markNetNextSent).not.toHaveBeenCalled();
  });

  it('Network chosen, not yet reported: df1 is the stored pick (none), next as in On (I2)', async () => {
    readPollTick.mockResolvedValue(baseTick({ instructionVersion: 1, instructionAck: 0, ...chosen, df1Version: 5 }));
    readDesired.mockResolvedValue({ version: 1, desired: desiredDisk });
    readNextForPoll.mockResolvedValue({ diskId: 'd2', sha256: 'b'.repeat(64), diskNo: 2 });
    readDf1ForPoll.mockResolvedValue({ v: 5, sha256: null });
    const { GET } = await import('./route');
    const body = await (await GET(get('?since=1&driveAck=2&df1Ack=5&netPick=1'))).json();
    expect(body.df1).toEqual({ v: 5, sha256: null });
    expect(body.next).toEqual({ diskId: 'd2', sha256: 'b'.repeat(64), diskNo: 2 });
  });

  it('netPick without df1Ack is ignored: the 1.11 rule (driver disk as next)', async () => {
    readPollTick.mockResolvedValue(baseTick({ instructionVersion: 1, instructionAck: 0, ...applied,
      netNextSentVersion: 3 }));
    const { GET } = await import('./route');
    const body = await (await GET(get('?since=1&driveAck=3&netPick=1'))).json();
    expect(body.next).toEqual({ diskId: 'paulanet', sha256: PAULANET_DISK_SHA256, diskNo: 1 });
    expect(body).not.toHaveProperty('df1');
  });

  it('a 1.12.0 board (df1Ack, no netPick) keeps the 1.11 rule: driver disk as next, df1 the stored pick', async () => {
    readPollTick.mockResolvedValue(baseTick({ ...applied, netNextSentVersion: 2, df1Version: 5 }));
    readDf1ForPoll.mockResolvedValue({ v: 5, sha256: null });
    const { GET } = await import('./route');
    const body = await (await GET(get('?since=1&driveAck=3&df1Ack=5'))).json();
    expect(body.next).toEqual({ diskId: 'paulanet', sha256: PAULANET_DISK_SHA256, diskNo: 1 });
    expect(body.df1).toEqual({ v: 5, sha256: null });
    expect(markNetNextSent).toHaveBeenCalledWith('dev-1', 3);
  });

  it('a netPick board holding the older driver disk keeps it while its driver talks, and gets the new one after (R16)', async () => {
    const { GET } = await import('./route');
    readDf1ForPoll.mockResolvedValue({ v: 6, sha256: null });
    readPollTick.mockResolvedValue(baseTick({ instructionVersion: 1, instructionAck: 0, ...applied, netNextSentVersion: 3,
      df1Version: 6, df1Sha256: PAULANET_DISK_PREVIOUS, netDriverSeenAt: new Date(Date.now() - 10_000) }));
    expect((await (await GET(get('?since=1&driveAck=3&df1Ack=6&netPick=1'))).json()).df1).toEqual({ v: 6, sha256: PAULANET_DISK_PREVIOUS });
    readPollTick.mockResolvedValue(baseTick({ instructionVersion: 1, instructionAck: 0, ...applied, netNextSentVersion: 3,
      df1Version: 6, df1Sha256: PAULANET_DISK_PREVIOUS, netDriverSeenAt: new Date(Date.now() - 5 * 60_000) }));
    expect((await (await GET(get('?since=1&driveAck=3&df1Ack=6&netPick=1'))).json()).df1).toEqual({ v: 6, sha256: PAULANET_DISK_PREVIOUS });
    readPollTick.mockResolvedValue(baseTick({ instructionVersion: 1, instructionAck: 0, ...applied, netNextSentVersion: 3,
      df1Version: 6, df1Sha256: PAULANET_DISK_PREVIOUS, netDriverSeenAt: new Date(Date.now() - 11 * 60_000) }));
    expect((await (await GET(get('?since=1&driveAck=3&df1Ack=6&netPick=1'))).json()).df1).toEqual({ v: 6, sha256: PAULANET_DISK_SHA256 });
  });
  it('delivery after the Amiga is off: the re-arm cleared the cursor, so the wake moves df1 and names the new disk (R16)', async () => {
    readPollTick.mockResolvedValue(baseTick({ ...applied, netNextSentVersion: null, df1Version: 6,
      df1Sha256: PAULANET_DISK_PREVIOUS, netDriverSeenAt: new Date(Date.now() - 11 * 60_000) }));
    readDf1ForPoll.mockResolvedValue({ v: 7, sha256: null });
    const { GET } = await import('./route');
    const res = await GET(get('?since=1&driveAck=3&df1Ack=6&netPick=1'));
    expect(res.status).toBe(200);
    expect(markNetNextSent).toHaveBeenCalledWith('dev-1', 3, { bumpDf1: true });
    expect((await res.json()).df1).toEqual({ v: 7, sha256: PAULANET_DISK_SHA256 });
  });
  it('a board without netPick gets the same choice in next', async () => {
    const { GET } = await import('./route');
    readPollTick.mockResolvedValue(baseTick({ instructionVersion: 1, instructionAck: 0, ...applied, netNextSentVersion: 3,
      df1Sha256: PAULANET_DISK_PREVIOUS, netDriverSeenAt: new Date(Date.now() - 10_000) }));
    expect((await (await GET(get('?since=1&driveAck=3'))).json()).next).toEqual({ diskId: 'paulanet', sha256: PAULANET_DISK_PREVIOUS, diskNo: 1 });
  });
});

describe('GET /api/device/poll -- xfer (PaulaNET Phase 4: files sent to the Amiga)', () => {
  it('leaves a board that sends no xferAck exactly as before: no xfer key, no rx write', async () => {
    readPollTick.mockResolvedValue(baseTick({ instructionVersion: 1, instructionAck: 0, sendVersion: 5 }));
    const { GET } = await import('./route');
    const res = await GET(get('?since=1&rx=c'));
    const body = await res.json();
    expect(body).not.toHaveProperty('xfer');
    expect(recordSendRx).not.toHaveBeenCalled();
  });
  it('wakes on a queue change and carries xfer.v', async () => {
    readPollTick.mockResolvedValue(baseTick({ sendVersion: 3 }));
    const { GET } = await import('./route');
    const res = await GET(get('?since=1&xferAck=0'));
    expect(res.status).toBe(200);
    expect(await res.json()).toMatchObject({ xfer: { v: 3 } });
  });
  it('carries the Amiga\'s last address in xfer.ip, so a rebooted board can reach an idle Amiga (R17)', async () => {
    readPollTick.mockResolvedValue(baseTick({ sendVersion: 3, netAmigaIpLast: '172.16.10.237' }));
    const { GET } = await import('./route');
    expect((await (await GET(get('?since=1&xferAck=0'))).json()).xfer).toEqual({ v: 3, ip: '172.16.10.237' });
  });
  it('sends no ip when none was ever heard, and never to a board without xferAck', async () => {
    const { GET } = await import('./route');
    readPollTick.mockResolvedValue(baseTick({ sendVersion: 3 }));
    expect((await (await GET(get('?since=1&xferAck=0'))).json()).xfer).toEqual({ v: 3 });
    readPollTick.mockResolvedValue(baseTick({ instructionVersion: 1, instructionAck: 0, netAmigaIpLast: '172.16.10.237' }));
    expect(await (await GET(get('?since=1'))).json()).not.toHaveProperty('xfer');
  });
  it('one Amiga, two boards: a linked board standing back hears xfer.standby; its own standing echoed back is news only when it differs', async () => {
    const { GET } = await import('./route');
    readPollTick.mockResolvedValue(baseTick({ sendVersion: 3, sameAmigaAs: 'dev-2' }));
    standbyOf.mockResolvedValueOnce({ standby: true, other: null });
    expect((await (await GET(get('?since=1&xferAck=0&xferStandby=0'))).json()).xfer).toEqual({ v: 3, standby: 1 });
    expect(standbyOf).toHaveBeenCalledWith(expect.anything(), 'dev-1');
    // a board that doesn't echo xferStandby (an older floppy: a 48-byte xfer buffer) is never sent it, nor looked up
    standbyOf.mockClear();
    expect((await (await GET(get('?since=1&xferAck=0'))).json()).xfer).toEqual({ v: 3 });
    expect(standbyOf).not.toHaveBeenCalled();
    // the cursor caught up but the standing changed (the other board went offline): a body says so at once
    readPollTick.mockResolvedValue(baseTick({ sendVersion: 3, sameAmigaAs: 'dev-2' }));
    standbyOf.mockResolvedValueOnce({ standby: false, other: null });
    const moved = await GET(get('?since=1&xferAck=3&xferStandby=1'));
    expect(moved.status).toBe(200);
    expect((await moved.json()).xfer).toEqual({ v: 3 });
    // an unlinked board: no lookup, no standby
    standbyOf.mockClear();
    readPollTick.mockResolvedValue(baseTick({ sendVersion: 3 }));
    expect((await (await GET(get('?since=1&xferAck=0'))).json()).xfer).toEqual({ v: 3 });
    expect(standbyOf).not.toHaveBeenCalled();
  });
  it('a board standing by is never woken by the send cursor: it fetches no queue then, so its xferAck cannot catch up (bench 2026-12-02: 3 polls a second)', async () => {
    vi.useFakeTimers();
    try {
      readPollTick.mockResolvedValue(baseTick({ sendVersion: 7, sameAmigaAs: 'dev-2' }));
      standbyOf.mockResolvedValue({ standby: true, other: null });
      const { GET } = await import('./route');
      const p = GET(get('?since=1&xferAck=0&xferStandby=1'));
      await vi.advanceTimersByTimeAsync(26_000);
      expect((await p).status).toBe(204);
      // standing by ends: the standing differs, so a body says so at once (and the cursor rides it)
      standbyOf.mockResolvedValue({ standby: false, other: null });
      const q = await GET(get('?since=1&xferAck=0&xferStandby=1'));
      expect(q.status).toBe(200);
      expect((await q.json()).xfer).toEqual({ v: 7 });
    } finally {
      vi.useRealTimers();
      standbyOf.mockReset();
    }
  });
  it('carries xfer.v on a body woken by something else', async () => {
    readPollTick.mockResolvedValue(baseTick({ sendVersion: 3, instructionVersion: 1, instructionAck: 0 }));
    const { GET } = await import('./route');
    const res = await GET(get('?since=1&xferAck=3'));
    expect(await res.json()).toMatchObject({ xfer: { v: 3 } });
  });
  it('records a valid rx once, and ignores a garbled one', async () => {
    readPollTick.mockResolvedValue(baseTick({ sendVersion: 1 }));
    const { GET } = await import('./route');
    await GET(get('?since=1&xferAck=0&rx=c'));
    expect(recordSendRx).toHaveBeenCalledTimes(1);
    expect(recordSendRx).toHaveBeenCalledWith(expect.anything(), 'dev-1', 'c', expect.any(Date), undefined, { poll: true });
    recordSendRx.mockClear();
    await GET(get('?since=1&xferAck=0&rx=zz'));
    expect(recordSendRx).not.toHaveBeenCalled();
  });
});

describe('GET /api/device/poll -- req (NET: volumes, spec 2026-10-30 §3)', () => {
  it('wakes a board that sent reqAck=0 while requests wait, and carries req.v', async () => {
    readPollTick.mockResolvedValue(baseTick({ reqVersion: 2 }));
    const { GET } = await import('./route');
    const res = await GET(get('?since=1&reqAck=0'));
    expect(res.status).toBe(200);
    expect(await res.json()).toMatchObject({ req: { v: 2 } });
  });
  it('holds a board whose reqAck matches while nothing else moved', async () => {
    vi.useFakeTimers();
    try {
      readPollTick.mockResolvedValue(baseTick({ reqVersion: 2 }));
      const { GET } = await import('./route');
      const p = GET(get('?since=1&reqAck=2'));
      await vi.advanceTimersByTimeAsync(26_000);
      expect((await p).status).toBe(204);
    } finally { vi.useRealTimers(); }
  });
  it('never sends req, nor wakes, a board that sent no reqAck', async () => {
    readPollTick.mockResolvedValue(baseTick({ reqVersion: 2, instructionVersion: 1, instructionAck: 0 }));
    const { GET } = await import('./route');
    expect(await (await GET(get('?since=1'))).json()).not.toHaveProperty('req');
  });
  it('carries req.v on a body woken by something else', async () => {
    readPollTick.mockResolvedValue(baseTick({ reqVersion: 2, instructionVersion: 1, instructionAck: 0 }));
    const { GET } = await import('./route');
    expect(await (await GET(get('?since=1&reqAck=2'))).json()).toMatchObject({ req: { v: 2 } });
  });
  it('records Transfer\'s protocol and browse flag with rx, only when xferAck and a valid rx are present', async () => {
    readPollTick.mockResolvedValue(baseTick({ sendVersion: 1 }));
    const { GET } = await import('./route');
    await GET(get('?since=1&xferAck=0&rx=c&rxv=3&browse=1'));
    expect(recordSendRx).toHaveBeenLastCalledWith(expect.anything(), 'dev-1', 'c', expect.any(Date), { proto: 3, browse: true, write: false }, { poll: true });
    await GET(get('?since=1&xferAck=0&rx=c&rxv=2&browse=0'));
    expect(recordSendRx).toHaveBeenLastCalledWith(expect.anything(), 'dev-1', 'c', expect.any(Date), { proto: 2, browse: false, write: false }, { poll: true });
    recordSendRx.mockClear();
    readPollTick.mockResolvedValue(baseTick({ instructionVersion: 1, instructionAck: 0 }));   // wakes at once, so no hold
    await GET(get('?since=1&rx=c&rxv=3&browse=1'));
    expect(recordSendRx).not.toHaveBeenCalled();
  });
  // NET: volumes phase 2 (spec 2026-10-31 §3, plan W2/W3): firmware 1.23 adds rxv=4 and write=.
  it('records protocol 4 and the write flag; a connected Transfer that cannot write fails what waits to be written', async () => {
    readPollTick.mockResolvedValue(baseTick({ sendVersion: 1 }));
    const { GET } = await import('./route');
    await GET(get('?since=1&xferAck=0&rx=c&rxv=4&browse=1&write=1'));
    expect(recordSendRx).toHaveBeenLastCalledWith(expect.anything(), 'dev-1', 'c', expect.any(Date), { proto: 4, browse: true, write: true }, { poll: true });
    expect(failWritesWhenOff).not.toHaveBeenCalled();
    await GET(get('?since=1&xferAck=0&rx=c&rxv=4&browse=1&write=0'));
    expect(failWritesWhenOff).toHaveBeenCalledTimes(1);
    expect(failWritesWhenOff).toHaveBeenLastCalledWith(expect.anything(), 'dev-1');
    await GET(get('?since=1&xferAck=0&rx=c&rxv=3&browse=1'));
    expect(failWritesWhenOff).toHaveBeenCalledTimes(2);
    // Transfer merely gone: what waits keeps waiting (W3).
    await GET(get('?since=1&xferAck=0&rx=u'));
    expect(failWritesWhenOff).toHaveBeenCalledTimes(2);
    await GET(get('?since=1&xferAck=0&rx=c&rxv=6&browse=1&write=1'));
    expect(recordSendRx).toHaveBeenLastCalledWith(expect.anything(), 'dev-1', 'c', expect.any(Date), { proto: 6, browse: true, write: true }, { poll: true });
  });
  // Spec 2026-10-31 §9: firmware 1.23.1 with Transfer 2.6 says rxv=5 (everything protocol 4 does, plus DELETE ... one).
  it('records protocol 5 with its write flag', async () => {
    readPollTick.mockResolvedValue(baseTick({ sendVersion: 1 }));
    const { GET } = await import('./route');
    failWritesWhenOff.mockClear();
    await GET(get('?since=1&xferAck=0&rx=c&rxv=5&browse=1&write=1'));
    expect(recordSendRx).toHaveBeenLastCalledWith(expect.anything(), 'dev-1', 'c', expect.any(Date), { proto: 5, browse: true, write: true }, { poll: true });
    expect(failWritesWhenOff).not.toHaveBeenCalled();
  });
  // Final review (plan 2026-11-01-net-consistency): a protocol newer than this server knows is still a protocol -- a
  // missing rxv now clears both switches, so a future rxv must not read as missing.
  it('records a newer protocol (rxv=6) as it is, and fails nothing', async () => {
    readPollTick.mockResolvedValue(baseTick({ sendVersion: 1 }));
    const { GET } = await import('./route');
    failWritesWhenOff.mockClear();
    await GET(get('?since=1&xferAck=0&rx=c&rxv=6&browse=1&write=1'));
    expect(recordSendRx).toHaveBeenLastCalledWith(expect.anything(), 'dev-1', 'c', expect.any(Date), { proto: 6, browse: true, write: true }, { poll: true });
    expect(failWritesWhenOff).not.toHaveBeenCalled();
  });
});

describe('GET /api/device/poll -- wifi (Wi-Fi networks, 2026-11-15)', () => {
  it('wakes a board whose wifiAck is behind the cursor, and carries wifi.v', async () => {
    readPollTick.mockResolvedValue(baseTick({ wifiSeq: 4 }));
    const { GET } = await import('./route');
    const res = await GET(get('?since=1&wifiAck=3'));
    expect(res.status).toBe(200);
    expect(await res.json()).toMatchObject({ wifi: { v: 4 } });
  });
  it('wakes on an ack ABOVE the cursor too (a re-paired board), so it resets', async () => {
    readPollTick.mockResolvedValue(baseTick({ wifiSeq: 0 }));
    const { GET } = await import('./route');
    expect(await (await GET(get('?since=1&wifiAck=7'))).json()).toMatchObject({ wifi: { v: 0 } });
  });
  it('holds a board whose wifiAck matches while nothing else moved', async () => {
    vi.useFakeTimers();
    try {
      readPollTick.mockResolvedValue(baseTick({ wifiSeq: 4 }));
      const { GET } = await import('./route');
      const p = GET(get('?since=1&wifiAck=4'));
      await vi.advanceTimersByTimeAsync(26_000);
      expect((await p).status).toBe(204);
    } finally { vi.useRealTimers(); }
  });
  it('never sends wifi, nor wakes for it, a board that sent no wifiAck (older firmware)', async () => {
    readPollTick.mockResolvedValue(baseTick({ wifiSeq: 4, instructionVersion: 1, instructionAck: 0 }));
    const { GET } = await import('./route');
    expect(await (await GET(get('?since=1'))).json()).not.toHaveProperty('wifi');
  });
  it('reads a garbled wifiAck as 0, never as caught up', async () => {
    readPollTick.mockResolvedValue(baseTick({ wifiSeq: 4 }));
    const { GET } = await import('./route');
    expect(await (await GET(get('?since=1&wifiAck=4abc'))).json()).toMatchObject({ wifi: { v: 4 } });
  });
});

// Disk at startup (2026-10-19): the boot rides the poll's own last_seen write, BEFORE the first tick reads the
// desired disk -- so a board on "No disk" is never handed the old disk at its boot's first poll.
describe('GET /api/device/poll -- the boot', () => {
  it('hands the boot to the last-seen write before anything is read', async () => {
    const order: string[] = [];
    touchLastSeen.mockImplementation(async () => { order.push('touch'); });
    readPollTick.mockImplementation(async () => { order.push('tick'); return baseTick({ version: 2 }); });
    const { GET } = await import('./route');
    const res = await GET(get('?since=0&boot=1a2b3c4d'));
    expect(res.status).toBe(200);
    expect(touchLastSeen).toHaveBeenCalledWith('dev-1', { id: '1a2b3c4d', ota: false }, undefined);
    expect(order).toEqual(['touch', 'tick']);
  });
  it('an update boot says so; a poll without a boot passes none', async () => {
    readPollTick.mockResolvedValue(baseTick({ version: 2 }));
    const { GET } = await import('./route');
    await GET(get('?since=0&boot=deadbeef&ota=1'));
    expect(touchLastSeen).toHaveBeenLastCalledWith('dev-1', { id: 'deadbeef', ota: true }, undefined);
    await GET(get('?since=0'));
    expect(touchLastSeen).toHaveBeenLastCalledWith('dev-1', null, undefined);
  });

  describe('ROM jobs (romAck)', () => {
    const job = { seq: 3, kind: 'restart', args: { menu: true } };

    it('delivers a waiting job at once, and acks the cursor it was sent for', async () => {
      const { GET } = await import('./route');
      readPollTick.mockResolvedValue(baseTick({ version: 1, romJobVersion: 5 }));
      nextRomJob.mockResolvedValue(job);
      const res = await GET(get('?since=1&romAck=2'));
      expect(res.status).toBe(200);
      expect((await res.json()).romJob).toEqual(job);
      expect(nextRomJob).toHaveBeenCalledWith('dev-1', 2, expect.any(Date), null);
    });

    it('passes the board\'s boot id (romBoot) on; a garbled one reads as none', async () => {
      const { GET } = await import('./route');
      readPollTick.mockResolvedValue(baseTick({ version: 1, romJobVersion: 5 }));
      nextRomJob.mockResolvedValue(job);
      expect((await GET(get('?since=1&romAck=2&romBoot=0a1b2c3d'))).status).toBe(200);
      expect(nextRomJob).toHaveBeenLastCalledWith('dev-1', 2, expect.any(Date), '0a1b2c3d');
      for (const bad of ['0A1B2C3D', '0a1b2c3', '0a1b2c3d0', 'zzzzzzzz', '']) {
        expect((await GET(get(`?since=1&romAck=2&romBoot=${bad}`))).status).toBe(200);
        expect(nextRomJob).toHaveBeenLastCalledWith('dev-1', 2, expect.any(Date), null);
      }
    });

    it('never looks for a job or sends romJob without romAck', async () => {
      const { GET } = await import('./route');
      readPollTick.mockResolvedValue(baseTick({ version: 2, romJobVersion: 5 }));
      nextRomJob.mockResolvedValue(job);
      const res = await GET(get('?since=1'));
      expect(res.status).toBe(200);
      expect('romJob' in (await res.json())).toBe(false);
      expect(nextRomJob).not.toHaveBeenCalled();
    });

    it('holds when no job waits (no spurious wake from the version alone)', async () => {
      const { GET } = await import('./route');
      vi.useFakeTimers();
      try {
        readPollTick.mockResolvedValue(baseTick({ version: 1, romJobVersion: 5 }));
        nextRomJob.mockResolvedValue(null);
        const p = GET(get('?since=1&romAck=2'));
        await vi.advanceTimersByTimeAsync(26_000);
        expect((await p).status).toBe(204);
        expect(nextRomJob).toHaveBeenCalledTimes(1);
      } finally { vi.useRealTimers(); }
    });

    it('wakes when the job version moves during the hold', async () => {
      const { GET } = await import('./route');
      vi.useFakeTimers();
      try {
        readPollTick.mockResolvedValueOnce(baseTick({ version: 1, romJobVersion: 5 }));
        readPollTick.mockResolvedValue(baseTick({ version: 1, romJobVersion: 6 }));
        nextRomJob.mockResolvedValueOnce(null).mockResolvedValue(job);
        const p = GET(get('?since=1&romAck=2'));
        await vi.advanceTimersByTimeAsync(1_500);
        const res = await p;
        expect(res.status).toBe(200);
        expect((await res.json()).romJob).toEqual(job);
      } finally { vi.useRealTimers(); }
    });
  });
});

// Quick boot (spec 2026-12-01, THE CONTRACT): ?qb= / ?qbAck= / ?qbOn= / ?qbT= and the `quickBoot` body object.
describe('GET /api/device/poll -- quick boot', () => {
  const Q = 'c'.repeat(64);
  const wire: QbWire = { version: 3, sha256: Q, diskId: 'disk-q', title: 'ATK', label: 'ATK disk' };

  it('records qb, qbOn and qbT in the last-seen write, with the boot', async () => {
    readPollTick.mockResolvedValue(baseTick({ version: 2, quickBootVersion: 3 }));
    readQuickBootForPoll.mockResolvedValue(wire);
    const { GET } = await import('./route');
    await GET(get(`?since=1&boot=1a2b3c4d&qb=${Q}&qbAck=3&qbOn=1&qbT=812.1430`));
    expect(touchLastSeen).toHaveBeenLastCalledWith('dev-1', { id: '1a2b3c4d', ota: false },
      { slot: Q, ack: 3, on: true, timing: '812.1430' });
  });
  it('qb=0 is an empty slot; qbT without qbOn is dropped', async () => {
    readPollTick.mockResolvedValue(baseTick({ version: 2 }));
    const { GET } = await import('./route');
    await GET(get('?since=1&qb=0&qbAck=0&qbT=1.2'));
    expect(touchLastSeen).toHaveBeenLastCalledWith('dev-1', null, { slot: '', ack: 0, on: false, timing: null });
  });
  it('a poll without qb says so (undefined: not capable); a malformed qb is ignored (null)', async () => {
    readPollTick.mockResolvedValue(baseTick({ version: 2 }));
    const { GET } = await import('./route');
    await GET(get('?since=1'));
    expect(touchLastSeen).toHaveBeenLastCalledWith('dev-1', null, undefined);
    for (const bad of ['C'.repeat(64), 'c'.repeat(63), '00', 'x', '']) {
      await GET(get(`?since=1&qb=${bad}&qbAck=0`));
      expect(touchLastSeen).toHaveBeenLastCalledWith('dev-1', null, null);
    }
  });
  it('wakes when quick_boot_version differs from qbAck and carries quickBoot', async () => {
    readPollTick.mockResolvedValue(baseTick({ quickBootVersion: 3 }));
    readQuickBootForPoll.mockResolvedValue(wire);
    const { GET } = await import('./route');
    const res = await GET(get('?since=1&qb=0&qbAck=2'));
    expect(res.status).toBe(200);
    expect((await res.json()).quickBoot).toEqual(wire);
  });
  it('wakes when qbAck is ABOVE the version (a re-paired board), and carries sha256 null', async () => {
    readPollTick.mockResolvedValue(baseTick({ quickBootVersion: 1 }));
    readQuickBootForPoll.mockResolvedValue({ version: 1, sha256: null, diskId: '', title: '', label: '' });
    const { GET } = await import('./route');
    const body = await (await GET(get(`?since=1&qb=${Q}&qbAck=7`))).json();
    expect(body.quickBoot).toEqual({ version: 1, sha256: null, diskId: '', title: '', label: '' });
  });
  it('rides every body to a board that sent qb, even when something else woke it', async () => {
    readPollTick.mockResolvedValue(baseTick({ version: 2, quickBootVersion: 3 }));
    readQuickBootForPoll.mockResolvedValue(wire);
    const { GET } = await import('./route');
    const body = await (await GET(get(`?since=1&qb=${Q}&qbAck=3`))).json();
    expect(body.quickBoot).toEqual(wire);
  });
  it('never sends quickBoot to a board without qb, nor reads it', async () => {
    readPollTick.mockResolvedValue(baseTick({ version: 2, quickBootVersion: 3 }));
    const { GET } = await import('./route');
    const body = await (await GET(get('?since=1&qbAck=0'))).json();
    expect(body.quickBoot).toBeUndefined();
    expect(readQuickBootForPoll).not.toHaveBeenCalled();
  });
  it('a malformed qbAck never wakes the hold (it could never be acknowledged)', async () => {
    vi.useFakeTimers();
    try {
      readPollTick.mockResolvedValue(baseTick({ quickBootVersion: 3 }));
      const { GET } = await import('./route');
      const p = GET(get(`?since=1&qb=${Q}&qbAck=2x`));
      await vi.advanceTimersByTimeAsync(26_000);
      expect((await p).status).toBe(204);
    } finally {
      vi.useRealTimers();
    }
  });
  it('does not wake when qbAck matches, even when qb differs from what is wanted (a board that cannot store would spin)', async () => {
    vi.useFakeTimers();
    try {
      readPollTick.mockResolvedValue(baseTick({ quickBootVersion: 3 }));
      const { GET } = await import('./route');
      const p = GET(get('?since=1&qb=0&qbAck=3'));
      await vi.advanceTimersByTimeAsync(26_000);
      expect((await p).status).toBe(204);
    } finally {
      vi.useRealTimers();
    }
  });
});

// romnet from the web app (2026-12-02, src/lib/rom/net.ts): ?romNetAck= and the `romNet` body object.
describe('GET /api/device/poll -- romnet switch', () => {
  it('wakes when rom_net_version differs from romNetAck and carries romNet', async () => {
    readPollTick.mockResolvedValue(baseTick({ romNetVersion: 4, romNet: true, romNetPort: 'B' }));
    const { GET } = await import('./route');
    const res = await GET(get('?since=1&romAck=0&romNetAck=3'));
    expect(res.status).toBe(200);
    expect((await res.json()).romNet).toEqual({ seq: 4, on: true, port: 'B' });
  });
  it('wakes a re-paired board whose ack is ABOVE the version, and sends seq 0 (its ack is reset, the switch kept)', async () => {
    readPollTick.mockResolvedValue(baseTick({ romNetVersion: 0, romNet: false }));
    const { GET } = await import('./route');
    const body = await (await GET(get('?since=1&romNetAck=9'))).json();
    expect(body.romNet).toEqual({ seq: 0, on: false, port: 'A' });
  });
  it('rides every body to a board that sent romNetAck, even when something else woke it', async () => {
    readPollTick.mockResolvedValue(baseTick({ version: 2, romNetVersion: 5, romNet: false }));
    const { GET } = await import('./route');
    const body = await (await GET(get('?since=1&romNetAck=5'))).json();
    expect(body.romNet).toEqual({ seq: 5, on: false, port: 'A' });
  });
  it('never sends romNet to a board without romNetAck', async () => {
    readPollTick.mockResolvedValue(baseTick({ version: 2, romNetVersion: 5, romNet: true }));
    const { GET } = await import('./route');
    const body = await (await GET(get('?since=1&romAck=0'))).json();
    expect(body.romNet).toBeUndefined();
  });
  it('does not wake when romNetAck matches; a malformed one never wakes either', async () => {
    vi.useFakeTimers();
    try {
      readPollTick.mockResolvedValue(baseTick({ romNetVersion: 3, romNet: true }));
      const { GET } = await import('./route');
      const p = GET(get('?since=1&romNetAck=3'));
      await vi.advanceTimersByTimeAsync(26_000);
      expect((await p).status).toBe(204);
      readPollTick.mockResolvedValue(baseTick({ romNetVersion: 0 }));
      const q = GET(get('?since=1&romNetAck=3x'));
      await vi.advanceTimersByTimeAsync(26_000);
      expect((await q).status).toBe(204);
    } finally {
      vi.useRealTimers();
    }
  });
});
