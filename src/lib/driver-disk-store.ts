import { PAULANET_DISK_OLDER, PAULANET_DISK_SHA256 } from '@/lib/paulanet-disk';

/**
 * The driver disk the server can actually serve (2026-11-30 incident: a deploy pinned PAULANET_DISK_SHA256 to a disk
 * never uploaded with scripts/paulanet-disk-upload.ts; /api/paulanet-disk answered 503 and every floppy in Network mode
 * sat at "Driver disk: loading" with DF1 empty). The wanted digest if the disk store holds it, else the newest driver disk
 * it does hold (the current, then PAULANET_DISK_OLDER in order), logged loudly; the wanted one if none is held (nothing
 * better to name). A board told an older disk shows "an older one" and moves to the current one (R16) once it is stored.
 *
 * Store lookups are cached per process: a disk found stays found (a driver disk is never deleted: ALWAYS_REFERENCED_BLOBS);
 * one missing is asked again after MISSING_TTL_MS, so an upload after the deploy takes effect within a minute.
 */
export const MISSING_TTL_MS = 60_000;

type Stat = (sha256: string) => Promise<unknown | null>;
const found = new Set<string>();
const missingAt = new Map<string, number>();

async function held(sha: string, stat: Stat, now: number): Promise<boolean> {
  if (found.has(sha)) return true;
  const at = missingAt.get(sha);
  if (at !== undefined && now - at < MISSING_TTL_MS) return false;
  let ok = false;
  try {
    ok = (await stat(sha)) !== null;
  } catch {
    return true;   // the store unreachable: no evidence the disk is missing; the route's own 503 says so
  }
  if (ok) { found.add(sha); missingAt.delete(sha); } else missingAt.set(sha, now);
  return ok;
}

export async function servedDriverDisk(want: string, stat: Stat, now = Date.now(),
  log: (line: string) => void = (l) => console.error(l)): Promise<string> {
  if (await held(want, stat, now)) return want;
  for (const sha of [PAULANET_DISK_SHA256, ...PAULANET_DISK_OLDER]) {
    if (sha !== want && await held(sha, stat, now)) {
      log(`driver disk ${want} is not in the disk store: serving ${sha} instead -- upload it (scripts/paulanet-disk-upload.ts)`);
      return sha;
    }
  }
  log(`driver disk ${want} is not in the disk store, and no driver disk is -- upload it (scripts/paulanet-disk-upload.ts)`);
  return want;
}

/** Tests only: forget what was looked up. */
export function resetDriverDiskStoreCache(): void {
  found.clear();
  missingAt.clear();
}
