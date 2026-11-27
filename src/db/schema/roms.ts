import { index, integer, jsonb, pgTable, text, timestamp, uniqueIndex } from 'drizzle-orm/pg-core';
import { sql } from 'drizzle-orm';
import { blobs } from './catalog';
import { devices } from './devices';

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
  /** 16 | 32 */
  bus: integer('bus').notNull(),
  crc32: text('crc32').notNull(),
  sourceName: text('source_name'),
  createdBy: text('created_by'),
  createdAt: timestamp('created_at', { withTimezone: true }).notNull().defaultNow(),
  deletedAt: timestamp('deleted_at', { withTimezone: true }),
}, (t) => [
  uniqueIndex('roms_org_sha_live_uniq').on(t.orgId, t.sha256).where(sql`${t.deletedAt} is null`),
  index('roms_org_idx').on(t.orgId),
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
  /** 'add' | 'remove' | 'arrange' | 'restart' | 'fetch' */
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
