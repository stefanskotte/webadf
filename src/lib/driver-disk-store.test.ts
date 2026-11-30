import { beforeEach, describe, expect, it } from 'vitest';
import { MISSING_TTL_MS, resetDriverDiskStoreCache, servedDriverDisk } from './driver-disk-store';
import { PAULANET_DISK_OLDER, PAULANET_DISK_SHA256 } from './paulanet-disk';

// The 2026-11-30 incident: the pinned disk never uploaded, /api/paulanet-disk 503, floppies stuck at "loading".
describe('servedDriverDisk', () => {
  beforeEach(() => resetDriverDiskStoreCache());
  const store = (have: string[]) => {
    const asked: string[] = [];
    return { asked, stat: async (sha: string) => { asked.push(sha); return have.includes(sha) ? { sizeBytes: 901_120 } : null; } };
  };
  it('the wanted disk when the store holds it, nothing logged', async () => {
    const s = store([PAULANET_DISK_SHA256]);
    const logs: string[] = [];
    expect(await servedDriverDisk(PAULANET_DISK_SHA256, s.stat, 0, (l) => logs.push(l))).toBe(PAULANET_DISK_SHA256);
    expect(logs).toEqual([]);
  });
  it('the newest stored one when the pinned disk was never uploaded, logged', async () => {
    const s = store([PAULANET_DISK_OLDER[1], PAULANET_DISK_OLDER[3]]);
    const logs: string[] = [];
    expect(await servedDriverDisk(PAULANET_DISK_SHA256, s.stat, 0, (l) => logs.push(l))).toBe(PAULANET_DISK_OLDER[1]);
    expect(logs[0]).toMatch(/not in the disk store: serving .*paulanet-disk-upload/);
  });
  it('a missing disk is asked again after a minute (an upload after the deploy takes effect), a found one never', async () => {
    const have: string[] = [PAULANET_DISK_OLDER[0]];
    const s = store(have);
    const quiet = () => {};
    expect(await servedDriverDisk(PAULANET_DISK_SHA256, s.stat, 0, quiet)).toBe(PAULANET_DISK_OLDER[0]);
    have.push(PAULANET_DISK_SHA256);
    expect(await servedDriverDisk(PAULANET_DISK_SHA256, s.stat, MISSING_TTL_MS - 1, quiet)).toBe(PAULANET_DISK_OLDER[0]);
    expect(await servedDriverDisk(PAULANET_DISK_SHA256, s.stat, MISSING_TTL_MS, quiet)).toBe(PAULANET_DISK_SHA256);
    const n = s.asked.length;
    expect(await servedDriverDisk(PAULANET_DISK_SHA256, s.stat, 10 * MISSING_TTL_MS, quiet)).toBe(PAULANET_DISK_SHA256);
    expect(s.asked.length).toBe(n);
  });
  it('the store unreachable: the wanted disk (the route says 503 itself); none stored at all: the wanted one, logged', async () => {
    expect(await servedDriverDisk(PAULANET_DISK_SHA256, async () => { throw new Error('down'); }, 0, () => {})).toBe(PAULANET_DISK_SHA256);
    resetDriverDiskStoreCache();
    const logs: string[] = [];
    expect(await servedDriverDisk(PAULANET_DISK_SHA256, store([]).stat, 0, (l) => logs.push(l))).toBe(PAULANET_DISK_SHA256);
    expect(logs[0]).toMatch(/no driver disk is/);
  });
});
