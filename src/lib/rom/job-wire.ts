// A ROM job's arguments and the shape the poll sends. Client-safe: zod and types only (no @/db).
import { z } from 'zod';
import type { RomJobKind } from './types';

const crc = z.string().transform((s) => s.toLowerCase()).pipe(z.string().regex(/^[0-9a-f]{8}$/));
const size = z.union([z.literal(262144), z.literal(524288)]);
/** An image on a board: identified by crc + size (indices shift). */
export const romImageRef = z.object({ crc, size });
export type RomImageRef = z.infer<typeof romImageRef>;

export const romJobArgsSchemas = {
  add: z.object({ sha256: z.string().regex(/^[0-9a-f]{64}$/), size, bus: z.union([z.literal(16), z.literal(32)]) }),
  remove: romImageRef,
  arrange: z.object({ order: z.array(romImageRef).max(32), default: romImageRef.nullable() }),
  restart: z.union([romImageRef, z.object({ menu: z.literal(true) })]),
  fetch: romImageRef,
} as const;

/** What the poll body carries: `romJob` (4 KB budget on the board, device-limits.test.ts). */
export function buildRomJob(j: { seq: number; kind: RomJobKind; args: unknown }): { seq: number; kind: RomJobKind; args: object } {
  return { seq: j.seq, kind: j.kind, args: j.args as object };
}
