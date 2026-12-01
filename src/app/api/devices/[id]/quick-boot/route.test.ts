// POST / DELETE /api/devices/[id]/quick-boot (quick boot, spec 2026-12-01).
import { describe, it, expect, vi, beforeEach } from 'vitest';
import type { QuickBootOutcome } from '@/lib/quick-boot-store';

vi.mock('@/lib/session', () => ({ requireOrg: async () => ({ orgId: 'org-1' }) }));
const setQuickBoot = vi.fn<(o: string, d: string) => Promise<QuickBootOutcome>>();
const updateQuickBoot = vi.fn<(o: string, d: string) => Promise<QuickBootOutcome>>();
const removeQuickBoot = vi.fn<(o: string, d: string) => Promise<QuickBootOutcome>>();
vi.mock('@/lib/quick-boot-store', () => ({
  setQuickBoot: (o: string, d: string) => setQuickBoot(o, d),
  updateQuickBoot: (o: string, d: string) => updateQuickBoot(o, d),
  removeQuickBoot: (o: string, d: string) => removeQuickBoot(o, d),
}));

const req = (method: string, body?: unknown) => new Request('http://test/api/devices/dev-1/quick-boot', {
  method, headers: { 'content-type': 'application/json' }, body: body === undefined ? undefined : JSON.stringify(body),
});
const ctx = { params: Promise.resolve({ id: 'dev-1' }) };

beforeEach(() => {
  vi.clearAllMocks();
  setQuickBoot.mockResolvedValue({ ok: true, version: 1 });
  updateQuickBoot.mockResolvedValue({ ok: true, version: 2 });
  removeQuickBoot.mockResolvedValue({ ok: true, version: 3 });
});

describe('/api/devices/[id]/quick-boot', () => {
  it('sets, updates and removes for the session org', async () => {
    const { POST, DELETE } = await import('./route');
    expect(await (await POST(req('POST', { op: 'set' }), ctx)).json()).toEqual({ version: 1 });
    expect(setQuickBoot).toHaveBeenCalledWith('org-1', 'dev-1');
    expect(await (await POST(req('POST', { op: 'update' }), ctx)).json()).toEqual({ version: 2 });
    expect(updateQuickBoot).toHaveBeenCalledWith('org-1', 'dev-1');
    expect(await (await DELETE(req('DELETE'), ctx)).json()).toEqual({ version: 3 });
    expect(removeQuickBoot).toHaveBeenCalledWith('org-1', 'dev-1');
  });
  it('refuses in words with 409: an empty drive, the driver disk, a board that cannot', async () => {
    const { POST } = await import('./route');
    for (const reason of ['empty', 'driver_disk', 'not_capable'] as const) {
      setQuickBoot.mockResolvedValue({ ok: false, reason });
      const res = await POST(req('POST', { op: 'set' }), ctx);
      expect(res.status).toBe(409);
      const b = await res.json();
      expect(b.error).toBe(reason);
      expect(typeof b.reason).toBe('string');
    }
  });
  it('is 404 outside the org, 400 for a bad body', async () => {
    const { POST, DELETE } = await import('./route');
    setQuickBoot.mockResolvedValue({ ok: false, reason: 'not_found' });
    removeQuickBoot.mockResolvedValue({ ok: false, reason: 'not_found' });
    expect((await POST(req('POST', { op: 'set' }), ctx)).status).toBe(404);
    expect((await DELETE(req('DELETE'), ctx)).status).toBe(404);
    expect((await POST(req('POST', { op: 'remove' }), ctx)).status).toBe(400);
    expect((await POST(req('POST', {}), ctx)).status).toBe(400);
  });
});
