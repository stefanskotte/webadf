import { sql } from 'drizzle-orm';
import { pgTable, text, integer, boolean, timestamp, unique, uniqueIndex, check } from 'drizzle-orm/pg-core';

/**
 * Published firmware releases, newest by `sequence`.
 *
 * GLOBAL, not org-scoped (spec D5): firmware is a product artifact, while
 * devices belong to orgs. Publishing requires super-admin; reading the list,
 * and seeing whether your own devices are behind, requires only membership.
 * Note that this is therefore NOT covered by the @example.test email boundary
 * that protects the rest of the schema from the e2e suite -- anything the
 * suite seeds here must be cleaned up by its own prefix (see
 * E2E_RELEASE_PREFIX in e2e/device-helpers.ts).
 *
 * `sequence` is the ordering authority and is assigned server-side as max+1.
 * It exists so that "is this board behind?" is a lookup rather than a version
 * comparison -- a bench build `1.0.0+gabc-dirty` would compare EQUAL to
 * released `1.0.0`, and reporting that board as up to date is the exact lie
 * this increment was built to remove. It is also what increment 2's
 * anti-rollback rule will read.
 *
 * `signature` is recorded but NOT verified by anything yet (spec §4). It is
 * stored from the first release so that increment 2 adds a check rather than
 * having to re-sign a registry's worth of history.
 */
export const firmwareReleases = pgTable('firmware_releases', {
  id: text('id').primaryKey(),
  /**
   * Which firmware line (src/lib/firmware-product.ts, migrations 0065, 0068 and 0071): 'floppy' (the WiFiFloppy, every
   * release before the column), 'rom' (the wifirom main board), 'combo' (the combined board's rev B trial: the floppy
   * firmware built with the ROM host) or 'combo-revd' (the same for rev D: one image per board). Every reader filters by it: a board is offered, shown and served only
   * its own line. Version and sequence are unique PER PRODUCT, and the floppy's and the combined board's lines share ONE
   * sequence besides (firmware_releases_board_sequence_key, migration 0068; firmware-product.ts sequenceSpace): it is
   * one board, moving between the two lines, with one installed sequence (the signed manifest's anti-rollback number).
   * wifirom's line counts its own.
   */
  product: text('product').notNull().default('floppy'),
  /** The full reported string, e.g. `1.0.0+gd16a1da` -- what a device sends. */
  version: text('version').notNull(),
  /** Server-assigned, max+1 at publish. Never supplied by a client. */
  sequence: integer('sequence').notNull(),
  /** The hand-set half, e.g. `1.0.0`. Display, and the monotonicity check. */
  semver: text('semver').notNull(),
  sha256: text('sha256').notNull(),
  sizeBytes: integer('size_bytes').notNull(),
  /** Private blob store pathname. Nothing serves it in this increment. */
  blobPath: text('blob_path').notNull(),
  /**
   * ed25519, base64, signed offline (spec D3). Format 1 (release 1 only):
   * over the artifact's sha256 alone. Format 2: over the manifest built by
   * firmwareManifest() -- version, sequence, sha256 and size together. See
   * signatureFormat.
   */
  signature: text('signature').notNull(),
  signingKeyId: text('signing_key_id').notNull(),
  /** 1 = signature over the sha256 only (release 1). 2 = over the manifest (spec D4). Only 2 is offered to a board. */
  signatureFormat: integer('signature_format').notNull().default(1),
  notes: text('notes'),
  security: boolean('security').notNull().default(false),
  publishedAt: timestamp('published_at', { withTimezone: true }).notNull().defaultNow(),
  publishedByUserId: text('published_by_user_id').notNull(),
}, (t) => [
  unique('firmware_releases_product_version_key').on(t.product, t.version),
  unique('firmware_releases_product_sequence_key').on(t.product, t.sequence),
  // One sequence space for the WiFiFloppy and the combined board (sequenceSpace): the backstop for two publishes racing.
  uniqueIndex('firmware_releases_board_sequence_key').on(t.sequence).where(sql`${t.product} in ('floppy', 'combo', 'combo-revd')`),
  check('firmware_releases_product_check', sql`${t.product} in ('floppy', 'rom', 'combo', 'combo-revd')`),
]);
