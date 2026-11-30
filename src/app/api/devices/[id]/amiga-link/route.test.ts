import { describe, it, expect, vi, beforeEach } from 'vitest';

vi.mock('@/lib/session', () => ({ requireOrg: () => Promise.resolve({ orgId: 'org-1', userId: 'user-1', email: 'a@b.test' }) }));
vi.mock('@/db', () => ({ getDb: () => ({}) }));
const linkBoards = vi.fn<(db: unknown, o: string, r: string, f: string | null, p: string) => Promise<boolean>>();
vi.mock('@/lib/amiga-link', async () => ({
  ...(await vi.importActual<object>('@/lib/amiga-link-words')),
  linkBoards: (db: unknown, o: string, r: string, f: string | null, p: string) => linkBoards(db, o, r, f, p),
}));

const post = (body: unknown) => new Request('http://test/api/devices/rom-1/amiga-link', { method: 'POST', body: JSON.stringify(body) });
const ctx = { params: Promise.resolve({ id: 'rom-1' }) };
beforeEach(() => { vi.clearAllMocks(); });

// romnet spec phase 5, rule 2: the person links a wifirom and a WiFiFloppy on one Amiga.
describe('POST /api/devices/[id]/amiga-link', () => {
  it('links, in the session org, with the preference', async () => {
    const { POST } = await import('./route');
    linkBoards.mockResolvedValue(true);
    const res = await POST(post({ floppyId: 'flo-1', prefer: 'floppy' }), ctx);
    expect(res.status).toBe(200);
    expect(linkBoards).toHaveBeenCalledWith(expect.anything(), 'org-1', 'rom-1', 'flo-1', 'floppy');
  });
  it('unlinks with no floppy', async () => {
    const { POST } = await import('./route');
    linkBoards.mockResolvedValue(true);
    expect((await POST(post({ floppyId: null, prefer: 'auto' }), ctx)).status).toBe(200);
    expect(linkBoards).toHaveBeenCalledWith(expect.anything(), 'org-1', 'rom-1', null, 'auto');
  });
  it('refuses boards that are not this org\'s wifirom and floppy, and a bad body', async () => {
    const { POST } = await import('./route');
    linkBoards.mockResolvedValue(false);
    const res = await POST(post({ floppyId: 'x', prefer: 'auto' }), ctx);
    expect(res.status).toBe(409);
    expect(await res.json()).toEqual({ reason: 'not_linkable' });
    expect((await POST(post({ floppyId: 'x', prefer: 'fast' }), ctx)).status).toBe(400);
  });
});
