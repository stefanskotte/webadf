'use client';

import { toast } from 'sonner';
import { refusalWords } from '@/lib/rom/job-words';
import { type RomMenuConfig, type RomMenuItem } from '@/lib/rom/menu-config';
import type { RomJobKind, RomJobView } from '@/lib/rom/types';

/**
 * The ROM board's job requests (POST/GET /api/devices/[id]/rom-jobs), with the error handling every control that asks
 * for one shares: a refusal is said in words in a toast, never queued for later. Each returns the job or null; the
 * caller refreshes.
 */
export async function requestRomJob(deviceId: string, kind: RomJobKind, args: unknown, failTitle = 'The board cannot do that now'): Promise<RomJobView | null> {
  let res: Response;
  try {
    res = await fetch(`/api/devices/${deviceId}/rom-jobs`, {
      method: 'POST', headers: { 'content-type': 'application/json' }, body: JSON.stringify({ kind, args }),
    });
  } catch {
    toast.error('Could not reach the server', { description: 'Check your connection and try again.' });
    return null;
  }
  const body = await res.json().catch(() => null) as { job?: RomJobView; reason?: string; error?: string } | null;
  if (res.ok && body?.job) return body.job;
  const reason = body?.reason ?? body?.error;
  toast.error(failTitle, { description: reason ? refusalWords(reason) : `The server answered ${res.status}.` });
  return null;
}

/** The board's recent jobs, newest first (expired read-side), or null when they could not be read. */
export async function loadRomJobs(deviceId: string, limit?: number): Promise<RomJobView[] | null> {
  try {
    const res = await fetch(`/api/devices/${deviceId}/rom-jobs${limit ? `?limit=${limit}` : ''}`, { cache: 'no-store' });
    if (!res.ok) return null;
    const body = await res.json().catch(() => null) as { jobs?: RomJobView[] } | null;
    return body?.jobs ?? null;
  } catch {
    return null;
  }
}

/**
 * Save the boot menu settings and send them to the adapter (PUT /api/devices/[id]/rom-menu). Only what changed is sent:
 * the board settings in `cfg` (Board settings), and `items` (keyed "crc:size", the card's per-ROM menu); the server
 * merges them over what is stored under the device lock, so a save never overwrites another one's fields with values
 * this page cached. Both empty: what is stored is sent again. A refusal is said in words (nothing is saved then).
 * Returns the job or null.
 */
export async function saveRomMenu(
  deviceId: string, cfg: Partial<Pick<RomMenuConfig, 'title' | 'countdown' | 'startup' | 'resetHold' | 'look'>>, items: Record<string, RomMenuItem> = {},
  failTitle = 'The boot menu was not saved',
): Promise<RomJobView | null> {
  const list = Object.entries(items).map(([k, v]) => {
    const [crc, size] = k.split(':');
    return { crc, size: Number(size), name: v.name ?? '', note: v.note ?? '', hidden: !!v.hidden, key: v.key ?? 0 };
  });
  let res: Response;
  try {
    res = await fetch(`/api/devices/${deviceId}/rom-menu`, {
      method: 'PUT', headers: { 'content-type': 'application/json' },
      body: JSON.stringify({ ...cfg, items: list }),
    });
  } catch {
    toast.error('Could not reach the server', { description: 'Check your connection and try again.' });
    return null;
  }
  const body = await res.json().catch(() => null) as { job?: RomJobView; reason?: string; error?: string } | null;
  if (res.ok && body?.job) return body.job;
  const reason = body?.reason ?? body?.error;
  toast.error(failTitle, { description: reason ? refusalWords(reason) : `The server answered ${res.status}.` });
  return null;
}
