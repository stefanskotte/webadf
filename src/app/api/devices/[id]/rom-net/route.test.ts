import { describe, it, expect, vi, beforeEach } from 'vitest';

vi.mock('@/lib/session', () => ({
  requireOrg: () => Promise.resolve({ orgId: 'org-1', userId: 'user-1', email: 'a@b.test' }),
}));
type Saved = { version: number } | 'not_found' | 'not_capable';
const saveRomNet = vi.fn<(o: string, i: string, on: boolean, port?: string) => Promise<Saved>>();
vi.mock('@/lib/rom/net-store', () => ({
  saveRomNet: (...a: [string, string, boolean, string?]) => saveRomNet(...a),
}));

const req = (body: unknown) => new Request('http://test/api/devices/dev-1/rom-net', {
  method: 'PATCH', headers: { 'content-type': 'application/json' }, body: JSON.stringify(body),
});
const ctx = (id: string) => ({ params: Promise.resolve({ id }) });

beforeEach(() => { vi.clearAllMocks(); });

describe('PATCH /api/devices/[id]/rom-net', () => {
  it('saves on or off for this org', async () => {
    const { PATCH } = await import('./route');
    saveRomNet.mockResolvedValue({ version: 4 });
    const res = await PATCH(req({ on: false }), ctx('dev-1'));
    expect(res.status).toBe(200);
    expect(await res.json()).toEqual({ version: 4 });
    expect(saveRomNet).toHaveBeenCalledWith('org-1', 'dev-1', false);
  });
  it('takes a port with the switch, and refuses one that is not A or B', async () => {
    const { PATCH } = await import('./route');
    saveRomNet.mockResolvedValue({ version: 5 });
    expect((await PATCH(req({ on: true, port: 'B' }), ctx('dev-1'))).status).toBe(200);
    expect(saveRomNet).toHaveBeenCalledWith('org-1', 'dev-1', true, 'B');
    expect((await PATCH(req({ on: true, port: 'C' }), ctx('dev-1'))).status).toBe(400);
  });
  it('refuses a board without ROM adapters, and says why', async () => {
    const { PATCH } = await import('./route');
    saveRomNet.mockResolvedValue('not_capable');
    const res = await PATCH(req({ on: true }), ctx('dev-1'));
    expect(res.status).toBe(409);
    expect(await res.json()).toEqual({ error: 'not_capable', reason: 'This board hosts no ROM adapters' });
  });
  it('404s a board that is not this org\'s', async () => {
    const { PATCH } = await import('./route');
    saveRomNet.mockResolvedValue('not_found');
    expect((await PATCH(req({ on: true }), ctx('dev-x'))).status).toBe(404);
  });
  it('rejects anything but a boolean', async () => {
    const { PATCH } = await import('./route');
    for (const on of ['on', 1, null, undefined]) expect((await PATCH(req({ on }), ctx('dev-1'))).status).toBe(400);
    expect(saveRomNet).not.toHaveBeenCalled();
  });
});
