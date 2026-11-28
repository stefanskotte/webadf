'use client';

import { useState } from 'react';
import { ROM_BUS_CHOICES, ROM_BUS_UNSET } from '@/lib/files/pane-rules';

/**
 * A ROM: row whose machine is not set (pane-rules romBusChoice): which Amiga it is for. Nothing is chosen at first and
 * Set waits for a choice (a guess is never confirmed by one click); what the name suggests is shown as words only.
 * Until it is set the ROM reaches no board (add, Boot once, the boot menu). Its clicks are never the row's.
 */
export function RomBusControl({ name, looksLike, className, onSet }: {
  name: string; looksLike: string | null; className: string; onSet(bus: 16 | 32): void;
}) {
  const [bus, setBus] = useState<16 | 32 | null>(null);
  const stop = (ev: React.SyntheticEvent) => ev.stopPropagation();
  return (
    <span data-testid="pane-rom-bus-set" className="flex shrink-0 items-center gap-1 text-[11px]" onClick={stop} onDoubleClick={stop}
          style={{ color: 'var(--warning-fg)' }}>
      <span>{ROM_BUS_UNSET}</span>
      <select aria-label={`Which Amiga ${name} is for`} value={bus ?? ''} data-testid="pane-rom-bus-pick" onKeyDown={stop}
              onChange={(ev) => setBus(ev.target.value === '32' ? 32 : ev.target.value === '16' ? 16 : null)}
              className="max-w-[16rem] rounded-[4px] border px-1 py-0 text-[11px] max-lg:min-h-11"
              style={{ background: 'var(--surface)', borderColor: 'var(--line)', color: 'var(--ink)' }}>
        <option value="">Choose…</option>
        {ROM_BUS_CHOICES.map((c) => <option key={c.bus} value={c.bus}>{c.label}</option>)}
      </select>
      <button type="button" data-testid="pane-rom-bus-confirm" disabled={bus === null}
              aria-label={bus === null ? `Choose which Amiga ${name} is for first` : `Set ${name} as ${bus}-bit`}
              onClick={() => { if (bus !== null) onSet(bus); }} className={`${className} disabled:no-underline disabled:opacity-50`}
              style={{ color: 'var(--accent-blue)' }}>Set</button>
      {looksLike && <span data-testid="pane-rom-bus-hint" style={{ color: 'var(--muted-2)' }}>{looksLike}</span>}
    </span>
  );
}
