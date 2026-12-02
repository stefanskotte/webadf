import { beforeEach, describe, expect, it, vi } from 'vitest';

// The register route's kind (rom boards; combined board spec 2026-12-02 §6): what a board says it is, stored once.
// The fake db claims every pairing code and records the one insert.
let inserted: Record<string, unknown>[] = [];
const fakeDb = {
  update: () => ({ set: () => ({ where: () => ({ returning: async () => [{ orgId: 'org-1', name: null }] }) }) }),
  insert: () => ({ values: async (v: Record<string, unknown>) => { inserted.push(v); } }),
};
vi.mock('@/db', () => ({ getDb: () => fakeDb }));

const { POST } = await import('./route');

const post = (extra: Record<string, unknown>) => new Request('http://test/api/device/register', {
  method: 'POST', headers: { 'content-type': 'application/json' },
  body: JSON.stringify({ pairingCode: 'ABCD1234', firmwareVersion: '1.0.0+gabc', macAddress: '28:CD:C1:00:00:01', ...extra }),
});

beforeEach(() => { inserted = []; });

describe('POST /api/device/register -- kind', () => {
  it('absent means a floppy (the column default: no kind written)', async () => {
    expect((await POST(post({}))).status).toBe(200);
    expect(inserted).toHaveLength(1);
    expect(inserted[0].kind).toBeUndefined();
  });

  it.each(['floppy', 'rom', 'combo'])('stores kind %s', async (kind) => {
    expect((await POST(post({ kind }))).status).toBe(200);
    expect(inserted[0].kind).toBe(kind);
  });

  it('refuses a kind it does not know (registration is not telemetry)', async () => {
    const res = await POST(post({ kind: 'toaster' }));
    expect(res.status).toBe(400);
    expect((await res.json()).error).toBe('invalid_body');
    expect(inserted).toHaveLength(0);
  });
});
