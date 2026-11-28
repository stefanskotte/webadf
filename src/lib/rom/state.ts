// The ROM board's reported state (the `rom` object of a status report). Client-safe: zod and types only.
import { z } from 'zod';

export const romImageSchema = z.object({
  size: z.union([z.literal(262144), z.literal(524288)]),
  // Reported lower-case; an upper-case crc is lower-cased rather than refused.
  crc: z.string().transform((s) => s.toLowerCase()).pipe(z.string().regex(/^[0-9a-f]{8}$/)),
  ver: z.number().int().nullable(),
  rev: z.number().int().nullable(),
  // A once image (Boot once: gone at the next reset). The board reports "o":1, only when set; a stored state carries
  // `once: true` (parsed again, it stays). Absent for a kept image.
  o: z.literal(1).optional(),
  once: z.literal(true).optional(),
}).transform(({ o, once, ...im }) => ({ ...im, ...(o === 1 || once ? { once: true as const } : {}) }));

export const romStateSchema = z.object({
  bus: z.union([z.literal(16), z.literal(32)]),
  adapters: z.array(z.enum(['ok', 'absent', 'unpowered', 'error'])),
  free: z.number().int().nonnegative(),
  // -1: running not known (no adapter answered), no default (an empty board). An index past the list reads as none.
  running: z.number().int().min(-1),
  default: z.number().int().min(-1),
  images: z.array(romImageSchema).max(32),
  jobAck: z.number().int().nonnegative(),
  job: z.object({
    seq: z.number().int().nonnegative(),
    ok: z.boolean(),
    error: z.string().nullable(),
    index: z.number().int().nullable(),
  }).nullable(),
});

export type RomState = z.infer<typeof romStateSchema>;
export type RomImage = z.infer<typeof romImageSchema>;
