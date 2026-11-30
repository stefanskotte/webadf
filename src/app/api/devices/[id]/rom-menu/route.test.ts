import { describe, it, expect, vi, beforeEach } from 'vitest';

vi.mock('@/lib/session', () => ({
  requireOrg: () => Promise.resolve({ orgId: 'org-1', userId: 'user-1', email: 'a@b.test' }),
}));
const saveRomMenu = vi.fn();
const getRomMenu = vi.fn();
vi.mock('@/lib/rom/menu', () => ({
  saveRomMenu: (...a: unknown[]) => saveRomMenu(...a),
  getRomMenu: (...a: unknown[]) => getRomMenu(...a),
}));

const put = (body: unknown) => new Request('http://test/api/devices/dev-1/rom-menu', {
  method: 'PUT', headers: { 'content-type': 'application/json' }, body: JSON.stringify(body),
});
const ctx = { params: Promise.resolve({ id: 'dev-1' }) };
const ok = { title: 'My Amiga', countdown: 10, items: [{ crc: 'ABCDEF01', size: 524288, name: 'KS 3.2', note: 'A1200', hidden: true }] };

beforeEach(() => { vi.clearAllMocks(); });

describe('PUT /api/devices/[id]/rom-menu', () => {
  it('stores and sends: items keyed crc:size (lower case), answers {ok, job}', async () => {
    const { PUT } = await import('./route');
    saveRomMenu.mockResolvedValue({ ok: true, job: { id: 'j1', seq: 3 }, config: { title: 'My Amiga' } });
    const res = await PUT(put({ ...ok, startup: 2 }), ctx);
    expect(res.status).toBe(200);
    expect(await res.json()).toMatchObject({ ok: true, job: { id: 'j1', seq: 3 } });
    expect(saveRomMenu).toHaveBeenCalledWith('org-1', 'user-1', 'dev-1', {
      title: 'My Amiga', countdown: 10, startup: 2,
      items: { 'abcdef01:524288': { name: 'KS 3.2', note: 'A1200', hidden: true } },
    });
  });
  it('takes only the fields sent: an item alone, or the board settings alone (the server merges them)', async () => {
    const { PUT } = await import('./route');
    saveRomMenu.mockResolvedValue({ ok: true, job: { id: 'j1' }, config: {} });
    expect((await PUT(put({ items: [{ crc: 'ABCDEF01', size: 524288, name: 'X' }] }), ctx)).status).toBe(200);
    expect(saveRomMenu).toHaveBeenLastCalledWith('org-1', 'user-1', 'dev-1', {
      title: undefined, countdown: undefined, startup: undefined, items: { 'abcdef01:524288': { name: 'X', note: undefined, hidden: undefined } },
    });
    expect((await PUT(put({ title: 'T', countdown: 5, startup: 0 }), ctx)).status).toBe(200);
    expect(saveRomMenu).toHaveBeenLastCalledWith('org-1', 'user-1', 'dev-1', { title: 'T', countdown: 5, startup: 0, items: {} });
  });
  it('takes countdown 0 and 3..60 only', async () => {
    const { PUT } = await import('./route');
    saveRomMenu.mockResolvedValue({ ok: true, job: {}, config: {} });
    for (const c of [0, 3, 60]) expect((await PUT(put({ ...ok, countdown: c }), ctx)).status).toBe(200);
    for (const c of [1, 2, 61, 10.5, -3, '10']) expect((await PUT(put({ ...ok, countdown: c }), ctx)).status).toBe(400);
  });
  it('refuses bad items, start-up values, too many items and bad JSON', async () => {
    const { PUT } = await import('./route');
    expect((await PUT(put({ ...ok, startup: 32 }), ctx)).status).toBe(400);
    for (const resetHold of [9, 101, 1.5]) expect((await PUT(put({ ...ok, resetHold }), ctx)).status).toBe(400);
    expect((await PUT(put({ ...ok, startup: 1.5 }), ctx)).status).toBe(400);
    for (const key of [11, -1, 2.5, '3']) expect((await PUT(put({ items: [{ crc: 'abcdef01', size: 524288, key }] }), ctx)).status).toBe(400);
    expect((await PUT(put({ ...ok, items: [{ crc: 'xyz', size: 524288 }] }), ctx)).status).toBe(400);
    expect((await PUT(put({ ...ok, items: [{ crc: 'abcdef01', size: 1000 }] }), ctx)).status).toBe(400);
    expect((await PUT(put({ ...ok, items: Array.from({ length: 33 }, () => ({ crc: 'abcdef01', size: 524288 })) }), ctx)).status).toBe(400);
    expect((await PUT(new Request('http://test/x', { method: 'PUT', body: '{' }), ctx)).status).toBe(400);
    expect(saveRomMenu).not.toHaveBeenCalled();
  });
  it('takes the trigger bit sets 0-31 (16: the long reset) and a ROM\'s start-up key 0-10 (2026-11-28)', async () => {
    const { PUT } = await import('./route');
    saveRomMenu.mockResolvedValue({ ok: true, job: {}, config: {} });
    for (const startup of [0, 1, 2, 3, 4, 8, 15, 16, 17, 31]) {
      expect((await PUT(put({ startup }), ctx)).status).toBe(200);
      expect(saveRomMenu).toHaveBeenLastCalledWith('org-1', 'user-1', 'dev-1', expect.objectContaining({ startup }));
    }
    expect((await PUT(put({ startup: 16, resetHold: 30 }), ctx)).status).toBe(200);
    expect(saveRomMenu).toHaveBeenLastCalledWith('org-1', 'user-1', 'dev-1', expect.objectContaining({ resetHold: 30 }));
    for (const key of [0, 1, 10]) {
      expect((await PUT(put({ items: [{ crc: 'ABCDEF01', size: 524288, key }] }), ctx)).status).toBe(200);
      expect(saveRomMenu.mock.lastCall![3].items['abcdef01:524288'].key).toBe(key);
    }
  });
  it('takes the look whole: layout list or icons, both show flags, four 12-bit colours (2026-11-30)', async () => {
    const { PUT } = await import('./route');
    saveRomMenu.mockResolvedValue({ ok: true, job: {}, config: {} });
    const look = { layout: 'icons', show: { notes: false, hints: true }, colours: [0x222, 0xccc, 0xfff, 0x47c] };
    expect((await PUT(put({ look }), ctx)).status).toBe(200);
    expect(saveRomMenu).toHaveBeenLastCalledWith('org-1', 'user-1', 'dev-1', expect.objectContaining({ look }));
    for (const colours of [[0, 0, 0, 4095], [4095, 4095, 4095, 4095]]) expect((await PUT(put({ look: { ...look, colours } }), ctx)).status).toBe(200);
    const bad = [
      { ...look, layout: 'grid' }, { ...look, layout: 1 }, { ...look, show: { notes: true } }, { ...look, show: { notes: 1, hints: true } },
      { ...look, colours: [0, 0, 0] }, { ...look, colours: [0, 0, 0, 0, 0] }, { ...look, colours: [0, 0, 0, 4096] },
      { ...look, colours: [0, 0, -1, 0] }, { ...look, colours: [0, 0, 1.5, 0] }, { ...look, colours: ['#fff', 0, 0, 0] },
      { layout: 'list' }, 'icons',
    ];
    saveRomMenu.mockClear();
    for (const l of bad) expect((await PUT(put({ look: l }), ctx)).status).toBe(400);
    expect(saveRomMenu).not.toHaveBeenCalled();
  });
  it('answers a taken start-up key as 409 key_taken', async () => {
    const { PUT } = await import('./route');
    saveRomMenu.mockResolvedValueOnce({ ok: false, reason: 'key_taken' });
    const r = await PUT(put({ items: [{ crc: 'abcdef01', size: 524288, key: 3 }] }), ctx);
    expect(r.status).toBe(409);
    expect(await r.json()).toEqual({ reason: 'key_taken' });
  });
  it('answers a refusal as 409 {reason} (default hidden, offline) and an unknown board as 404', async () => {
    const { PUT } = await import('./route');
    saveRomMenu.mockResolvedValueOnce({ ok: false, reason: 'default_hidden' });
    const r = await PUT(put(ok), ctx);
    expect(r.status).toBe(409);
    expect(await r.json()).toEqual({ reason: 'default_hidden' });
    saveRomMenu.mockResolvedValueOnce({ ok: false, reason: 'not_found' });
    expect((await PUT(put(ok), ctx)).status).toBe(404);
  });
});

describe('GET /api/devices/[id]/rom-menu', () => {
  it('answers the stored settings, defaults when none, 404 for an unknown board', async () => {
    const { GET } = await import('./route');
    getRomMenu.mockResolvedValueOnce({ title: 'X', countdown: 5, startup: 0, items: {} });
    expect(await (await GET(new Request('http://t/x'), ctx)).json()).toEqual({ menu: { title: 'X', countdown: 5, startup: 0, items: {} } });
    getRomMenu.mockResolvedValueOnce(null);
    expect(await (await GET(new Request('http://t/x'), ctx)).json()).toEqual({ menu: { title: '', countdown: 10, startup: 1, items: {} } });
    getRomMenu.mockResolvedValueOnce(undefined);
    expect((await GET(new Request('http://t/x'), ctx)).status).toBe(404);
  });
});
