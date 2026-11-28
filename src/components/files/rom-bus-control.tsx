'use client';

import { useState } from 'react';
import { ROM_BUS_CHOICES, ROM_BUS_UNSET } from '@/lib/files/pane-rules';

/**
 * A ROM: row whose machine is not set (pane-rules romBusChoice): which Amiga it is for, the guess preselected, and Set.
 * Until it is set the ROM reaches no board (add, Boot once, the boot menu). Its clicks are never the row's.
 */
export function RomBusControl({ name, suggested, className, onSet }: {
  name: string; suggested: 16 | 32; className: string; onSet(bus: 16 | 32): void;
}) {
  const [bus, setBus] = useState<16 | 32>(suggested);
  const stop = (ev: React.SyntheticEvent) => ev.stopPropagation();
  return (
    <span data-testid="pane-rom-bus-set" className="flex shrink-0 items-center gap-1 text-[11px]" onClick={stop} onDoubleClick={stop}
          style={{ color: 'var(--warning-fg)' }}>
      <span>{ROM_BUS_UNSET}</span>
      <select aria-label={`Which Amiga ${name} is for`} value={bus} onChange={(ev) => setBus(Number(ev.target.value) as 16 | 32)}
              onKeyDown={stop} data-testid="pane-rom-bus-pick"
              className="max-w-[16rem] rounded-[4px] border px-1 py-0 text-[11px] max-lg:min-h-11"
              style={{ background: 'var(--surface)', borderColor: 'var(--line)', color: 'var(--ink)' }}>
        {ROM_BUS_CHOICES.map((c) => <option key={c.bus} value={c.bus}>{c.label}</option>)}
      </select>
      <button type="button" data-testid="pane-rom-bus-confirm" aria-label={`Set ${name} as ${bus}-bit`}
              onClick={() => onSet(bus)} className={className} style={{ color: 'var(--accent-blue)' }}>Set</button>
    </span>
  );
}
