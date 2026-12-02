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

// romnet's switch as the board has it (the main board's net_setting.h; 2026-12-02): on, its port, the web app's seq it
// holds (romNet.seq), and whether the router runs now. Absent from boards before the web app's switch.
export const romNetReportSchema = z.object({
  on: z.boolean(),
  port: z.enum(['A', 'B']),
  ack: z.number().int().nonnegative(),
  live: z.boolean(),
});

// The board's link details (wifi-rom mainboard rom_report.h rom_diag_t; Board settings' "ROM link details"): per port
// whether it is fitted, powered, the watch's last HELLO and LIST status (link_status.h codes), its timeouts in a row,
// the link clock (Hz) and whether it fell back, the adapter's bus counters; romnet's pump and NAT counters.
const diagPortSchema = z.object({
  fit: z.boolean(),
  pw: z.boolean().optional(),
  hello: z.number().int().optional(),
  list: z.number().int().optional(),
  miss: z.number().int().nonnegative().optional(),
  sck: z.number().int().nonnegative().optional(),
  fb: z.boolean().optional(),
  reads: z.number().int().nonnegative().optional(),
  late: z.number().int().nonnegative().optional(),
  sw: z.number().int().nonnegative().optional(),
});
export const romDiagSchema = z.object({
  ports: z.array(diagPortSchema).max(2),
  rn: z.object({
    on: z.boolean(), open: z.boolean(), port: z.enum(['A', 'B']),
    polls: z.number().int().nonnegative(), up: z.number().int().nonnegative(), down: z.number().int().nonnegative(),
    drop: z.number().int().nonnegative(), refused: z.number().int().nonnegative(), err: z.number().int().nonnegative(),
    natOut: z.number().int().nonnegative(), natIn: z.number().int().nonnegative(),
    natDrop: z.number().int().nonnegative(), live: z.number().int().nonnegative(),
  }).optional(),
});
export type RomDiag = z.infer<typeof romDiagSchema>;
export type RomNetReport = z.infer<typeof romNetReportSchema>;

export const romStateSchema = z.object({
  bus: z.union([z.literal(16), z.literal(32)]),
  adapters: z.array(z.enum(['ok', 'absent', 'unpowered', 'error'])),
  // Each adapter's firmware version, in the order of `adapters`; null where the board doesn't know it (the Amiga off, an
  // adapter from before its HELLO carried one). Absent from a board before the one-version scheme.
  adapterFw: z.array(z.string().regex(/^\d+\.\d+\.\d+[0-9A-Za-z.+-]*$/).max(32).nullable()).max(2).optional(),
  // Each adapter's firmware update, in the order of `adapters` (the main board's adapter_update.h): "current",
  // "due" (behind: staged next; an older adapter: Update now only), "updating NN%" (the upload), "staged <version>"
  // (in the adapter's idle slot: it switches by itself at the Amiga's next power-on, or Update now), "failed: <why>",
  // "needs SWD install"; null where there is nothing to say. Absent when no adapter has a word, and from older boards.
  // Any short string is taken (a word added later must not cost the whole report); the card reads the ones it knows.
  adapterFwState: z.array(z.string().max(64).nullable()).max(2).optional(),
  free: z.number().int().nonnegative(),
  // -1: running not known (no adapter answered), no default (an empty board). An index past the list reads as none.
  running: z.number().int().min(-1),
  default: z.number().int().min(-1),
  images: z.array(romImageSchema).max(32),
  // Each is left out by an older board; a malformed one is dropped, never the whole report.
  net: romNetReportSchema.optional().catch(undefined),
  diag: romDiagSchema.optional().catch(undefined),
  // A job waiting for the board's image buffer (the combined board's rev B trial lends its firmware update's stage: an
  // update or a quick boot store holds it for now). Left out otherwise, and by older boards; a malformed one is dropped.
  jobWait: z.object({ seq: z.number().int().positive(), why: z.string().max(32) }).optional().catch(undefined),
  // That job taken now its wait is over (a Boot once: the board starts it only once a report carrying this has been
  // accepted, so the server knows it may no longer send it again to a rebooted board: jobs.ts nextRomJob).
  jobGo: z.object({ seq: z.number().int().positive() }).optional().catch(undefined),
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
