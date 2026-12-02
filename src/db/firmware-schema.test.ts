// Lives here rather than under src/db/schema/ for the reason spelled out at
// the top of devices-schema.test.ts: drizzle-kit's schema glob is a flat
// './src/db/schema/*.ts' and would try to require() a test file.
import { describe, it, expect } from 'vitest';
import { getTableConfig, PgDialect } from 'drizzle-orm/pg-core';
import { firmwareReleases } from './schema/firmware';

describe('firmware_releases', () => {
  const t = getTableConfig(firmwareReleases);
  const col = (name: string) => t.columns.find((c) => c.name === name);

  it('is named firmware_releases', () => {
    expect(t.name).toBe('firmware_releases');
  });

  it('carries every column a release is identified and verified by', () => {
    for (const name of [
      'id', 'version', 'sequence', 'semver', 'sha256', 'size_bytes', 'blob_path',
      'signature', 'signing_key_id', 'notes', 'security', 'published_at',
      'published_by_user_id',
    ]) {
      expect(col(name), `missing column ${name}`).toBeDefined();
    }
  });

  // Both are the registry's identity. A duplicate version would make the
  // lookup that decides "is this board behind" ambiguous; a duplicate
  // sequence would make the ordering ambiguous, and the sequence is what
  // increment 2's anti-rollback rule reads.
  // Per firmware line (migration 0065): the WiFiFloppy's and wifirom's each count their own sequence, and a board
  // only ever compares sequences of its own line.
  it('makes version and sequence unique per product', () => {
    const byName = Object.fromEntries(t.uniqueConstraints.map((u) => [u.name, u.columns.map((c) => c.name)]));
    expect(byName.firmware_releases_product_version_key).toEqual(['product', 'version']);
    expect(byName.firmware_releases_product_sequence_key).toEqual(['product', 'sequence']);
  });

  // Review 2026-12-02 HIGH 2: the WiFiFloppy's and the combined board's lines count one sequence (sequenceSpace).
  it("makes the sequence unique across the floppy's and the combined board's lines", () => {
    const ix = t.indexes.find((i) => i.config.name === 'firmware_releases_board_sequence_key');
    expect(ix).toBeDefined();
    expect(ix!.config.unique).toBe(true);
    expect(ix!.config.columns.map((c) => (c as { name: string }).name)).toEqual(['sequence']);
    const where = new PgDialect().sqlToQuery(ix!.config.where!).sql;
    expect(where).toBe(`"firmware_releases"."product" in ('floppy', 'combo', 'combo-revd')`);
  });

  it("names its product, defaulting to the floppy's line, and only the three lines", () => {
    expect(col('product')!.notNull).toBe(true);
    expect(col('product')!.default).toBe('floppy');
    expect(t.checks.map((c) => c.name)).toContain('firmware_releases_product_check');
  });

  it('requires the fields a release cannot be published without', () => {
    for (const name of ['version', 'sequence', 'semver', 'sha256', 'size_bytes',
                        'blob_path', 'signature', 'signing_key_id', 'published_by_user_id']) {
      expect(col(name)!.notNull, `${name} must be NOT NULL`).toBe(true);
    }
  });

  // A signature is required from the very first release even though nothing
  // verifies one yet (spec §4). Making it nullable "for now" is how a
  // registry ends up with history that increment 2 cannot check.
  it('requires a signature even though nothing verifies it yet', () => {
    expect(col('signature')!.notNull).toBe(true);
    expect(col('signing_key_id')!.notNull).toBe(true);
  });

  it('defaults security to false, so a release is only loud on purpose', () => {
    expect(col('security')!.notNull).toBe(true);
    expect(col('security')!.hasDefault).toBe(true);
  });

  // Release notes are the one thing a human writes here, and a release with
  // nothing to say is ordinary.
  it('allows a release with no notes', () => {
    expect(col('notes')!.notNull).toBe(false);
  });
});
