import { beforeEach, describe, expect, it, vi } from 'vitest';
import { PgDialect } from 'drizzle-orm/pg-core';
import type { SQL } from 'drizzle-orm';

// saveDisplay is ONE conditional UPDATE ... RETURNING; only when it returns no
// row does a second, org-scoped read tell not_found from firmware_too_old.
let updated: { version: number }[] = [];
let found: { id: string; kind?: string }[] = [];
let sets: Record<string, unknown>[] = [];
let wheres: SQL[] = [];
let selects = 0;
const fakeDb = {
  update: () => ({
    set: (s: Record<string, unknown>) => {
      sets.push(s);
      return { where: (w: SQL) => { wheres.push(w); return { returning: async () => updated }; } };
    },
  }),
  select: () => {
    selects++;
    return { from: () => ({ where: (w: SQL) => { wheres.push(w); return { limit: async () => found }; } }) };
  },
};
vi.mock('@/db', () => ({ getDb: () => fakeDb }));

const { saveDisplay } = await import('./display-store');
const dialect = new PgDialect();
const render = (v: unknown) => dialect.sqlToQuery(v as SQL);

beforeEach(() => { updated = []; found = []; sets = []; wheres = []; selects = 0; });

describe('saveDisplay', () => {
  it('stores panel + blob, raises the version, and is gated on org AND capability in the one UPDATE', async () => {
    updated = [{ version: 3 }];
    const blob = new Uint8Array([1, 0, 0, 0]);
    expect(await saveDisplay('org-1', 'dev-1', '128x32', blob)).toEqual({ version: 3 });
    expect(selects).toBe(0);
    expect(sets[0].displayPanel).toBe('128x32');
    expect(sets[0].displayLayout).toBe(blob);
    expect('displayError' in sets[0] && sets[0].displayError === null).toBe(true);
    expect(render(sets[0].displayVersion).sql).toMatch(/"display_version" \+ 1/);
    const w = render(wheres[0]);
    expect(w.sql).toMatch(/"id" = \$1 and "devices"."org_id" = \$2.*"display_layouts" = \$3/);
    expect(w.params).toEqual(['dev-1', 'org-1', true]);
  });

  it('with a minimum firmware (the nfc element), the same UPDATE also requires the reported version', async () => {
    updated = [{ version: 5 }];
    await saveDisplay('org-1', 'dev-1', '128x32', new Uint8Array([1, 0, 0, 0]), '1.10.0');
    const w = render(wheres[0]);
    expect(w.sql).toMatch(/"display_layouts" = \$3 and \(case when "devices"."firmware_version" ~ '\^\[0-9\]\+\[\.\]/);
    expect(w.sql).toMatch(/string_to_array\(split_part\("devices"."firmware_version", '\+', 1\), '\.'\)::int\[\] end\)\s+>= array\[1,10,0\]::int\[\]/);
    expect(w.params).toEqual(['dev-1', 'org-1', true]);
  });

  it('refuses a malformed minimum rather than building SQL from it', async () => {
    await expect(saveDisplay('org-1', 'dev-1', '128x32', null, '1.10')).rejects.toThrow(/bad version/);
  });

  it('a reset stores a null layout', async () => {
    updated = [{ version: 4 }];
    await saveDisplay('org-1', 'dev-1', '128x64', null);
    expect(sets[0].displayLayout).toBeNull();
    expect(sets[0].displayPanel).toBe('128x64');
    expect('displayError' in sets[0] && sets[0].displayError === null).toBe(true);
  });

  it('no row updated, but the org has the device: firmware_too_old', async () => {
    found = [{ id: 'dev-1' }];
    expect(await saveDisplay('org-1', 'dev-1', '128x32', null)).toBe('firmware_too_old');
    expect(render(wheres[1]).params).toEqual(['dev-1', 'org-1']);
  });

  it('no row updated and none for this org: not_found', async () => {
    expect(await saveDisplay('org-1', 'dev-x', '128x32', null)).toBe('not_found');
  });

  it('a layout with the ROM page: the same UPDATE also requires a combined board; a floppy board is not_combo', async () => {
    updated = [{ version: 6 }];
    await saveDisplay('org-1', 'dev-1', '128x32', new Uint8Array([1, 0, 0, 0]), undefined, { comboOnly: true });
    const w = render(wheres[0]);
    expect(w.sql).toMatch(/"display_layouts" = \$3 and "devices"."kind" = \$4/);
    expect(w.params).toEqual(['dev-1', 'org-1', true, 'combo']);
    updated = []; found = [{ id: 'dev-1', kind: 'floppy' }];
    expect(await saveDisplay('org-1', 'dev-1', '128x32', null, undefined, { comboOnly: true })).toBe('not_combo');
    found = [{ id: 'dev-1', kind: 'combo' }];
    expect(await saveDisplay('org-1', 'dev-1', '128x32', null, '1.17.0', { comboOnly: true })).toBe('firmware_too_old');
  });
});
