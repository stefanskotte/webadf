'use client';

import { toast } from 'sonner';
import { refusalWords } from '@/lib/rom/job-words';
import { DEFAULT_MENU, type RomMenuConfig } from '@/lib/rom/menu-config';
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
 * Save the boot menu settings and send them to the adapter (PUT /api/devices/[id]/rom-menu). Only items for the ROMs
 * on the board (`keys`, "crc:size") go; a refusal is said in words (nothing is saved then). Returns the job or null.
 */
export async function saveRomMenu(
  deviceId: string, cfg: RomMenuConfig | null, keys: string[], failTitle = 'The boot menu was not saved',
): Promise<RomJobView | null> {
  const c = cfg ?? DEFAULT_MENU;
  const items = keys.filter((k) => c.items[k]).map((k) => {
    const [crc, size] = k.split(':');
    return { crc, size: Number(size), ...c.items[k] };
  });
  let res: Response;
  try {
    res = await fetch(`/api/devices/${deviceId}/rom-menu`, {
      method: 'PUT', headers: { 'content-type': 'application/json' },
      body: JSON.stringify({ title: c.title, countdown: c.countdown, startup: c.startup, items }),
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
