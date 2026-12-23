import { z } from 'zod';
import { WIFI_HEX_RE, WIFI_NETS_MAX, wifiName } from '@/lib/wifi-networks';

/**
 * Wi-Fi joins that failed before the board got online (fw 2026-12-23, wifi-floppy/firmware/src/join_log.h): the status
 * report's "joinFail", sent once it is online and until a report is heard. `s` is the time from the first failure to
 * being online, `page` whether the board opened its setup page; per network, how often, and the newest failure's
 * reason and how far that attempt got. Kept in devices.last_boot under `join` (recordStatus), so it needs no column
 * of its own and outlives the boots after it; shown in the card's "Needs attention" strip for a week.
 */
export const joinFailSchema = z.object({
  n: z.number().int().min(1).max(65535),
  s: z.number().int().min(0).max(4_294_967),
  page: z.boolean(),
  nets: z.array(z.object({
    ssid: z.string().regex(WIFI_HEX_RE),
    n: z.number().int().min(1).max(65535),
    why: z.enum(['not-found', 'bad-auth', 'failed', 'no-address', 'timeout', 'error']),
    at: z.enum(['air', 'auth', 'keys', 'address']),
  })).max(WIFI_NETS_MAX),
});
export type JoinFail = z.infer<typeof joinFailSchema>;
/** As stored: with when it arrived (ISO). */
export type StoredJoinFail = JoinFail & { seenAt: string };

export const JOIN_FAIL_SHOW_MS = 7 * 24 * 3600 * 1000;
/** Fewer failures than this, and no setup page, is a start that needed a second try: stored, not shown. */
const JOIN_FAIL_SHOW_MIN = 3;

function reason(why: JoinFail['nets'][number]['why'], at: JoinFail['nets'][number]['at']): string {
  if (why === 'bad-auth') return 'it refused the password';
  if (why === 'not-found') return 'it was not in range';
  if (at === 'address') return 'it let the board on but gave it no address';
  if (at === 'keys') return 'it let the board in but never finished the key exchange, as a router does that still holds the board\u2019s old connection';
  if (at === 'auth') return 'it answered but did not let the board in';
  return 'it did not answer';
}

function took(s: number): string {
  return s < 90 ? `${s} seconds` : `${Math.round(s / 60)} minutes`;
}

/** The card's note, or null when there is nothing worth saying. */
export function describeJoinFail(j: StoredJoinFail | null | undefined, now: Date | number): string | null {
  if (!j || (!j.page && j.n < JOIN_FAIL_SHOW_MIN)) return null;
  const at = Date.parse(j.seenAt);
  if (!Number.isFinite(at) || +now - at > JOIN_FAIL_SHOW_MS) return null;
  const nets = j.nets.map((x) =>
    `${wifiName(x.ssid)} failed ${x.n === 1 ? 'once' : `${x.n} times`} (last time ${reason(x.why, x.at)})`);
  return `Wi-Fi trouble: it took the board ${took(j.s)} to get online${j.page ? ', and it opened its setup page' : ''}.`
    + (nets.length ? ` ${nets.join('; ')}.` : '');
}
