'use client';

import { toast } from 'sonner';

/**
 * The two device-facing writes, with the error handling their buttons grew,
 * shared so that every control that asks for them -- the card bezel's eject and
 * WriteProtectToggle, and the header's drive chips -- says the same thing
 * when it fails. Each returns whether the server accepted the request; the
 * caller decides how to refresh, because a button in a card and an item in a
 * menu that has already closed want different things afterwards.
 */

/** POST /api/devices/[id]/eject. A desired-state write: the board acts on its next poll. */
export async function requestEject(deviceId: string): Promise<boolean> {
  // fetch itself rejects on a network failure (offline, DNS, aborted) --
  // before there is any Response to check `.ok` on. Without this try/catch
  // that rejection is unhandled and the control just silently snaps back
  // with nothing on screen.
  let res: Response;
  try {
    res = await fetch(`/api/devices/${deviceId}/eject`, { method: 'POST' });
  } catch {
    toast.error('Could not reach the server', { description: 'Check your connection and try again.' });
    return false;
  }
  if (!res.ok) {
    toast.error('Could not eject', { description: `The server answered ${res.status}.` });
    return false;
  }
  // The eject is recorded. The device still has to act on it, which is why
  // every view of it now reads as in flight ("Ejecting…") rather than empty
  // -- desired has changed, actual has not yet.
  toast.success('Eject requested');
  return true;
}

/** POST /api/devices/[id]/next -- the drive menu's and the card's "Next disk". */
export async function requestNextDisk(deviceId: string): Promise<boolean> {
  let res: Response;
  try {
    res = await fetch(`/api/devices/${deviceId}/next`, { method: 'POST' });
  } catch {
    toast.error('Could not reach the server', { description: 'Check your connection and try again.' });
    return false;
  }
  const body = await res.json().catch(() => null) as { outcome?: string; diskNo?: number; diskCount?: number; reason?: string } | null;
  if (!res.ok) {
    toast.error('Could not switch disks', { description: body?.reason ?? `The server answered ${res.status}.` });
    return false;
  }
  if (body?.outcome === 'mounting') {
    toast.success(`Switching to disk ${body.diskNo} of ${body.diskCount}`);
    return true;
  }
  toast.message(body?.outcome === 'single' ? 'This title has only one disk' : 'No disk in the drive');
  return false;
}

/**
 * PATCH /api/disks/[id] { writeProtected }. The flag belongs to the DISK, not
 * to any one device: it changes on the disk's page and on every board
 * holding it (a board learns it on its next poll).
 */
export async function requestWriteProtect(diskId: string, writeProtected: boolean): Promise<boolean> {
  let res: Response;
  try {
    res = await fetch(`/api/disks/${diskId}`, {
      method: 'PATCH',
      headers: { 'content-type': 'application/json' },
      body: JSON.stringify({ writeProtected }),
    });
  } catch {
    toast.error('Could not reach the server', { description: 'Check your connection and try again.' });
    return false;
  }
  if (!res.ok) {
    toast.error('Could not change write protection', { description: `The server answered ${res.status}.` });
    return false;
  }
  return true;
}

/** POST /api/devices/[id]/eject {"drive":"df1"} -- the card's "Eject DF1" (spec 2026-10-14 §3.2). DF0 is untouched. */
export async function requestEjectDf1(deviceId: string, name = 'DF1'): Promise<boolean> {
  let res: Response;
  try {
    res = await fetch(`/api/devices/${deviceId}/eject`, {
      method: 'POST',
      headers: { 'content-type': 'application/json' },
      body: JSON.stringify({ drive: 'df1' }),
    });
  } catch {
    toast.error('Could not reach the server', { description: 'Check your connection and try again.' });
    return false;
  }
  if (!res.ok) {
    toast.error(`Could not eject ${name}`, { description: `The server answered ${res.status}.` });
    return false;
  }
  toast.success(`Eject ${name} requested`);
  return true;
}

/**
 * Quick boot (spec 2026-12-01): POST /api/devices/[id]/quick-boot {op: 'set' | 'update'}, or DELETE for 'remove'. The
 * board learns of it at its next poll and stores (or erases) the slot itself; the card's row says when it has.
 */
export async function requestQuickBoot(deviceId: string, op: 'set' | 'update' | 'remove'): Promise<boolean> {
  let res: Response;
  try {
    res = op === 'remove'
      ? await fetch(`/api/devices/${deviceId}/quick-boot`, { method: 'DELETE' })
      : await fetch(`/api/devices/${deviceId}/quick-boot`, {
        method: 'POST', headers: { 'content-type': 'application/json' }, body: JSON.stringify({ op }),
      });
  } catch {
    toast.error('Could not reach the server', { description: 'Check your connection and try again.' });
    return false;
  }
  if (!res.ok) {
    const body = await res.json().catch(() => null) as { reason?: unknown } | null;
    const what = op === 'set' ? 'set the quick boot disk' : op === 'update' ? 'update the quick boot disk' : 'remove the quick boot disk';
    toast.error(`Could not ${what}`, {
      description: typeof body?.reason === 'string' ? body.reason : `The server answered ${res.status}.`,
    });
    return false;
  }
  toast.success(op === 'set' ? 'Quick boot disk set' : op === 'update' ? 'Quick boot disk updated' : 'Quick boot disk removed');
  return true;
}
