'use client';

import { useRouter } from 'next/navigation';
import { useState, useTransition } from 'react';
import { toast } from 'sonner';
import { asLinkPrefer, type LinkPrefer } from '@/lib/amiga-link-words';

/**
 * One Amiga, two boards (romnet spec phase 5, rule 2), on the wifirom's card: the WiFiFloppy on the same Amiga, if
 * any, and which link serves it. Linked, NET: shows the Amiga once and its files go through one board; the other
 * stands by. By default the faster link (this board's romnet).
 */
export function AmigaLinkSetting({ deviceId, sameAmigaAs, linkPrefer, floppies }: {
  deviceId: string; sameAmigaAs: string | null; linkPrefer: string; floppies: { id: string; name: string }[];
}) {
  const router = useRouter();
  const [pending, start] = useTransition();
  const [floppy, setFloppy] = useState(sameAmigaAs ?? '');
  const [prefer, setPrefer] = useState<LinkPrefer>(asLinkPrefer(linkPrefer));
  async function save(f: string, p: LinkPrefer) {
    setFloppy(f); setPrefer(p);
    let res: Response | null = null;
    try {
      res = await fetch(`/api/devices/${deviceId}/amiga-link`, { method: 'POST', headers: { 'content-type': 'application/json' },
        body: JSON.stringify({ floppyId: f || null, prefer: p }) });
    } catch { res = null; }
    if (!res?.ok) { toast.error('Could not save which boards share an Amiga'); return; }
    start(() => router.refresh());
  }
  const name = floppies.find((f) => f.id === floppy)?.name ?? 'the WiFiFloppy';
  return (
    <div className="flex flex-col gap-2 rounded-[14px] border px-4 py-3" style={{ borderColor: 'var(--line)' }} data-testid={`amiga-link-${deviceId}`}>
      <label className="flex flex-wrap items-center gap-2 text-[13px]" style={{ color: 'var(--ink)' }}>
        Same Amiga as
        <select value={floppy} disabled={pending} onChange={(e) => void save(e.target.value, prefer)}
                className="rounded-md border px-2 py-1" style={{ borderColor: 'var(--line)' }} data-testid="amiga-link-floppy">
          <option value="">no other board</option>
          {floppies.map((f) => <option key={f.id} value={f.id}>{f.name}</option>)}
        </select>
      </label>
      {floppy && (
        <label className="flex flex-wrap items-center gap-2 text-[13px]" style={{ color: 'var(--ink)' }}>
          Files go through
          <select value={prefer} disabled={pending} onChange={(e) => void save(floppy, asLinkPrefer(e.target.value))}
                  className="rounded-md border px-2 py-1" style={{ borderColor: 'var(--line)' }} data-testid="amiga-link-prefer">
            <option value="auto">the faster link (this board)</option>
            <option value="rom">this board</option>
            <option value="floppy">{name}</option>
          </select>
        </label>
      )}
      <p className="text-[12px]" style={{ color: 'var(--muted)' }}>
        {floppy
          ? `One Amiga under NET:. The other board stands by; if the chosen one is offline, or doesn't have Transfer, the other serves.`
          : 'If this Amiga also has a WiFiFloppy, choose it here: NET: then shows the Amiga once.'}
      </p>
    </div>
  );
}
