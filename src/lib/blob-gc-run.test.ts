// runBlobGc end to end against a fake database and store (pre-flight I10): the PaulaNET driver disk is an
// object no row names -- no blobs row, no disk, no entitlement -- so only ALWAYS_REFERENCED_BLOBS keeps it.
import { describe, it, expect, vi, beforeEach } from 'vitest';
import { PAULANET_DISK_SHA256 } from '@/lib/paulanet-disk';
import { transfers } from '@/db/schema/transfers';
import { amigaUploads } from '@/db/schema/amiga-uploads';
import { devices } from '@/db/schema/devices';

const OLD = new Date('2026-01-01T00:00:00Z');   // far past the week's grace
const ORPHAN = 'e'.repeat(64);
const UPLOADED = 'd'.repeat(64);   // a file an Amiga sent up: only amiga_uploads names it
const LATE = 'c'.repeat(64);   // named by an upload only AFTER the GC's first reference read (a close that re-used an old object)
let uploadReads = 0;
const QUEUED = 'f'.repeat(64);   // a file waiting to be sent to an Amiga (PaulaNET Phase 4): only transfers names it
const QUICK = 'b'.repeat(64);   // a board's quick boot disk (spec 2026-12-01): only devices.quick_boot_sha256 names it
const QBOOT = 'a'.repeat(64);   // the slot's sha DF0 was loaded with this power-on: only quick_boot_boot_sha256 names it

// Every select resolves to no rows: `.from()` is awaitable and also offers `.where()` (the cover pass).
const rows = (table?: unknown) => {
  const found = table === devices ? [{ m: null, d: null, p: null, q: QUICK, b: QBOOT }]
    : table === transfers ? [{ s: QUEUED }] : table === amigaUploads ? (uploadReads++ === 0 ? [{ s: UPLOADED }] : [{ s: UPLOADED }, { s: LATE }]) : [];
  const p = Promise.resolve(found as unknown[]);
  return Object.assign(p, { where: () => Promise.resolve((table === amigaUploads ? found : []) as unknown[]) });
};
const db = {
  select: () => ({ from: rows }),
  selectDistinct: () => ({ from: rows }),
  delete: () => ({ where: async () => undefined }),
};
vi.mock('@/db', () => ({ getDb: () => db }));

const listAll = vi.fn<() => Promise<{ sha256: string; uploadedAt: Date }[]>>();
const remove = vi.fn<(sha: string) => Promise<void>>(async () => undefined);
vi.mock('@/lib/storage', () => ({
  diskStore: { listAll: () => listAll(), remove: (s: string) => remove(s) },
  coverStore: { listAll: async () => [], remove: async () => undefined },
}));

beforeEach(() => {
  vi.clearAllMocks();
  uploadReads = 0;
  listAll.mockResolvedValue([
    { sha256: PAULANET_DISK_SHA256, uploadedAt: OLD },
    { sha256: ORPHAN, uploadedAt: OLD },
    { sha256: QUEUED, uploadedAt: OLD },
    { sha256: UPLOADED, uploadedAt: OLD },
    { sha256: LATE, uploadedAt: OLD },
    { sha256: QUICK, uploadedAt: OLD },
    { sha256: QBOOT, uploadedAt: OLD },
  ]);
});

describe('runBlobGc keeps the PaulaNET driver disk', () => {
  it('deletes an unnamed old object but never the driver disk, which no row names either', async () => {
    const { runBlobGc } = await import('./blob-gc-run');
    const result = await runBlobGc({ dryRun: false });
    expect(result.refused).toBeNull();
    expect(remove).toHaveBeenCalledWith(ORPHAN);              // the GC really ran and deleted something
    expect(remove).not.toHaveBeenCalledWith(PAULANET_DISK_SHA256);
    expect(result.objects).toBe(1);
  });
  it('keeps a file a transfers row names (queued for an Amiga), however old', async () => {
    const { runBlobGc } = await import('./blob-gc-run');
    await runBlobGc({ dryRun: false });
    expect(remove).not.toHaveBeenCalledWith(QUEUED);
  });
  it('keeps a file an amiga_uploads row names (sent up from an Amiga), however old', async () => {
    const { runBlobGc } = await import('./blob-gc-run');
    await runBlobGc({ dryRun: false });
    expect(remove).not.toHaveBeenCalledWith(UPLOADED);
  });
  it('keeps a board\'s quick boot disk, which only devices.quick_boot_sha256 names, however old', async () => {
    const { runBlobGc } = await import('./blob-gc-run');
    await runBlobGc({ dryRun: false });
    expect(remove).not.toHaveBeenCalledWith(QUICK);
    expect(remove).not.toHaveBeenCalledWith(QBOOT);
    expect(remove).toHaveBeenCalledWith(ORPHAN);
  });
  it('spares an object a reference names only after the first read (the re-check before deleting)', async () => {
    const { runBlobGc } = await import('./blob-gc-run');
    await runBlobGc({ dryRun: false });
    expect(remove).not.toHaveBeenCalledWith(LATE);
    expect(remove).toHaveBeenCalledWith(ORPHAN);
  });
});
