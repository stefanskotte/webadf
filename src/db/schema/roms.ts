import { boolean, index, integer, jsonb, pgTable, primaryKey, text, timestamp, uniqueIndex } from 'drizzle-orm/pg-core';
import { blobs } from './catalog';
import { bytea, devices } from './devices';

/**
 * A Kickstart ROM in an organisation's library (canonical image, big-endian, 256 or 512 KiB). The bytes live in the
 * disk store under sha256 (+ blobs + entitlements); this row names them. Per organisation, never shared.
 */
export const roms = pgTable('roms', {
  id: text('id').primaryKey(),
  orgId: text('org_id').notNull(),
  sha256: text('sha256').notNull().references(() => blobs.sha256),
  name: text('name').notNull(),
  detectedName: text('detected_name'),
  /** 'kickstart' | 'other' */
  kind: text('kind').notNull(),
  ver: integer('ver'),
  rev: integer('rev'),
  size: integer('size').notNull(),
  /** 16 | 32. Only a guess (from the file name) until busConfirmed. */
  bus: integer('bus').notNull(),
  /**
   * `bus` is certain: the ROM is in KNOWN_ROMS, came back from a board, or the user said which Amiga it is for. A ROM
   * reaches a board (add, Boot once, the boot menu's library) only when this is true.
   */
  busConfirmed: boolean('bus_confirmed').notNull().default(false),
  crc32: text('crc32').notNull(),
  sourceName: text('source_name'),
  createdBy: text('created_by'),
  createdAt: timestamp('created_at', { withTimezone: true }).notNull().defaultNow(),
}, (t) => [
  // A delete is a hard delete (the blob GC must be able to drop the blobs row), so one ROM per sha per org, plainly.
  uniqueIndex('roms_org_sha_uniq').on(t.orgId, t.sha256),
  index('roms_org_idx').on(t.orgId),
  // Disk ingest asks whether any ROM names a sha, across orgs (src/lib/rom/guard.ts).
  index('roms_sha_idx').on(t.sha256),
]);

/**
 * A request to a ROM board (add, remove, arrange, restart, fetch). `seq` is the per-board cursor; the board acks the
 * highest it handled (devices.romState.jobAck). A job not done after 5 minutes becomes 'expired'.
 */
export const romJobs = pgTable('rom_jobs', {
  id: text('id').primaryKey(),
  orgId: text('org_id').notNull(),
  deviceId: text('device_id').notNull().references(() => devices.id, { onDelete: 'cascade' }),
  seq: integer('seq').notNull(),
  /** 'add' | 'remove' | 'arrange' | 'restart' | 'fetch' | 'menu' | 'boot' */
  kind: text('kind').notNull(),
  args: jsonb('args').notNull(),
  /** 'pending' | 'sent' | 'done' | 'failed' | 'expired' */
  state: text('state').notNull().default('pending'),
  error: text('error'),
  result: jsonb('result'),
  createdBy: text('created_by'),
  createdAt: timestamp('created_at', { withTimezone: true }).notNull().defaultNow(),
  sentAt: timestamp('sent_at', { withTimezone: true }),
  doneAt: timestamp('done_at', { withTimezone: true }),
}, (t) => [
  uniqueIndex('rom_jobs_device_seq_uniq').on(t.deviceId, t.seq),
  index('rom_jobs_org_idx').on(t.orgId),
]);

/**
 * A copy back sent in parts (POST /api/device/rom-upload?offset=&total=&sha256=, spec 2026-12-02 follow-up: a board's
 * network core never stops for one 512 KB request). One row per board and container (its sha256): the parts stage in
 * rom_upload_parts (blob stores cannot append) until the part that ends the container commits it -- the whole checked
 * against sha256, then registered as a whole upload is -- and records what it answered (rom_id, existed), so a retry of
 * the last part gets the same answer. Rows older than a day are dropped at the next session opened.
 */
export const romUploadSessions = pgTable('rom_upload_sessions', {
  deviceId: text('device_id').notNull().references(() => devices.id, { onDelete: 'cascade' }),
  sha256: text('sha256').notNull(),
  total: integer('total').notNull(),
  romId: text('rom_id'),
  existed: boolean('existed'),
  createdAt: timestamp('created_at', { withTimezone: true }).notNull().defaultNow(),
}, (t) => [primaryKey({ columns: [t.deviceId, t.sha256] })]);

/** One staged part (<= 64 KB), keyed by its offset: the same offset sent again replaces it (a retry is safe). */
export const romUploadParts = pgTable('rom_upload_parts', {
  deviceId: text('device_id').notNull().references(() => devices.id, { onDelete: 'cascade' }),
  sha256: text('sha256').notNull(),
  offset: integer('offset').notNull(),
  data: bytea('data').notNull(),
}, (t) => [primaryKey({ columns: [t.deviceId, t.sha256, t.offset] })]);
