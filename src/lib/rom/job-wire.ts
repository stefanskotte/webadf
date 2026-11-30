// A ROM job's arguments and the shape the poll sends. Client-safe: zod and types only (no @/db).
import { z } from 'zod';
import type { RomJobKind } from './types';

const crc = z.string().transform((s) => s.toLowerCase()).pipe(z.string().regex(/^[0-9a-f]{8}$/));
const size = z.union([z.literal(262144), z.literal(524288)]);
/** An image on a board: identified by crc + size (indices shift). */
/** An Amiga 12-bit colour, $RGB as a number. */
const rgb12 = z.number().int().min(0).max(4095);
export const romImageRef = z.object({ crc, size });
export type RomImageRef = z.infer<typeof romImageRef>;

export const romJobArgsSchemas = {
  add: z.object({ sha256: z.string().regex(/^[0-9a-f]{64}$/), size, bus: z.union([z.literal(16), z.literal(32)]) }),
  // Boot once: as add, plus the library row's crc32 (createRomJob always sets it): a board that holds that crc + size
  // already restarts into it without downloading; else it adds it as a once image (gone at the next reset) and restarts.
  boot: z.object({ sha256: z.string().regex(/^[0-9a-f]{64}$/), size, bus: z.union([z.literal(16), z.literal(32)]), crc: crc.optional() }),
  remove: romImageRef,
  arrange: z.object({ order: z.array(romImageRef).max(32), default: romImageRef.nullable() }),
  restart: z.union([romImageRef, z.object({ menu: z.literal(true) })]),
  fetch: romImageRef,
  // The boot menu's settings (menu-config.ts buildMenuArgs); short keys keep the poll body small. Strings are already
  // Latin-1 and clamped: a longer one is refused rather than cut. `l: 1` (a ROM: library item, 2026-11-28 menu fetch)
  // is no longer sent: the library is the menu's ROM: folder now (/api/device/rom/library); still taken, never made.
  // Start-up keys (2026-11-28): `k` is a trigger bit set 0-31 (menu-config.ts MenuStartup; 16 the long reset) and an item's `f` its key,
  // 1-10 = F1-F10 (0 none; sent only when set).
  menu: z.object({
    t: z.string().max(32),
    c: z.number().int().refine((n) => n === 0 || (n >= 3 && n <= 60)),
    k: z.number().int().min(0).max(31),
    r: z.number().int().min(10).max(100).optional(),   // the long reset's hold, tenths of a second (menu-config.ts)
    // The look (2026-11-30, menu-config.ts MenuLook): L the layout (1 icons), S the show bits (bit 0 notes, bit 1 key
    // hints), P the four colours (background, text, light, accent), 12-bit $RGB; each absent for the default.
    L: z.literal(1).optional(),
    S: z.number().int().min(0).max(3).optional(),
    P: z.tuple([rgb12, rgb12, rgb12, rgb12]).optional(),
    i: z.array(z.object({
      c: crc, s: size, n: z.string().max(32), o: z.string().max(24), h: z.union([z.literal(0), z.literal(1)]), l: z.literal(1).optional(),
      f: z.number().int().min(0).max(10).optional(),
    })).max(32),
  }),
  // "Update now" for the adapters' firmware (wifirom OTA, Task 4: the main board's rom_jobs.c): `{}` updates every
  // adapter that is due or staged (a 32-bit pair B then A), `{"port":"a"|"b"}` one. The board switches the adapter to
  // the new firmware at once, so the Amiga loses its ROM for a moment and needs a reset afterwards (the card asks).
  fwadapter: z.union([z.object({}).strict(), z.object({ port: z.enum(['a', 'b']) }).strict()]),
} as const;

/** What the poll body carries: `romJob` (the board's poll budget, device-limits.test.ts). */
export function buildRomJob(j: { seq: number; kind: RomJobKind; args: unknown }): { seq: number; kind: RomJobKind; args: object } {
  return { seq: j.seq, kind: j.kind, args: j.args as object };
}
