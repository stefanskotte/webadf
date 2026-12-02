'use client';
import type { KeyboardEvent } from 'react';
import type { DeviceListItem } from '@/lib/queries';
import {
  ROM_NET_HINT, ROM_NET_OPTIONS, romNetCapable, romNetPending, romNetStatus, romNetTwoPorts, type RomNetChoice,
} from '@/lib/rom/net';
import { HelpTip } from '@/components/help/help-tip';

/** romnet (src/lib/rom/net.ts): On | Off, for a board that hosts ROM adapters and reports the switch. A controlled section
 *  of the Board settings modal, as Original drive is: it edits a draft and the modal's Save sends it. The board applies
 *  it at once (no restart); the status line says what it does now. */
export function RomNetSetting({ device, value: choice, onChange: onChoice, error, busy = false }: {
  device: DeviceListItem; value: RomNetChoice; onChange: (v: RomNetChoice) => void;
  /** A refused save, in words (rom-net-error-<id>). */
  error: string | null;
  busy?: boolean;
}) {
  const id = device.id;
  if (!romNetCapable(device)) return null;
  const pending = romNetPending(device);
  const value = choice.on;
  const onChange = (on: boolean) => onChoice({ ...choice, on });
  // A port to choose only on a board with both fitted (the main board, rev D); a one-port board shows on/off alone.
  const twoPorts = romNetTwoPorts(device);

  function onKeyDown(e: KeyboardEvent<HTMLDivElement>) {
    const dir = e.key === 'ArrowRight' || e.key === 'ArrowDown' ? 1 : e.key === 'ArrowLeft' || e.key === 'ArrowUp' ? -1 : 0;
    if (!dir) return;
    e.preventDefault();
    if (busy) return;
    const at = ROM_NET_OPTIONS.findIndex((r) => r.value === value);
    const target = ROM_NET_OPTIONS[(at + dir + ROM_NET_OPTIONS.length) % ROM_NET_OPTIONS.length].value;
    e.currentTarget.querySelector<HTMLElement>(`[data-testid="rom-net-${id}-${target ? 'on' : 'off'}"]`)?.focus();
    onChange(target);
  }

  return (
    <div className="flex flex-col gap-2" data-testid={`rom-net-section-${id}`}>
      <div className="flex items-center gap-1">
        <span className="text-[14px] font-semibold" style={{ color: 'var(--ink)' }}>romnet</span>
        <HelpTip topic="romnet" />
      </div>
      <div role="radiogroup" aria-label="romnet" data-testid={`rom-net-${id}`} data-value={value ? 'on' : 'off'}
           onKeyDown={onKeyDown} className="seg seg--sm flex-wrap self-start">
        {ROM_NET_OPTIONS.map((r) => (
          <button key={r.label} type="button" role="radio" aria-checked={value === r.value}
                  tabIndex={r.value === value ? 0 : -1} aria-disabled={busy}
                  data-testid={`rom-net-${id}-${r.value ? 'on' : 'off'}`}
                  onClick={() => { if (!busy) onChange(r.value); }}
                  className="seg-item whitespace-nowrap">
            {r.label}
          </button>
        ))}
      </div>
      {twoPorts && (
        <label className="flex items-center gap-2 text-[13px]" style={{ color: 'var(--muted)' }}>
          Adapter port
          <select value={choice.port} disabled={busy} data-testid={`rom-net-port-${id}`}
                  onChange={(e) => onChoice({ ...choice, port: e.target.value === 'B' ? 'B' : 'A' })}
                  className="min-h-[38px] rounded-[10px] border px-3 text-[13px] disabled:opacity-50"
                  style={{ background: 'var(--surface)', borderColor: 'var(--line)', color: 'var(--ink)' }}>
            <option value="A">A</option>
            <option value="B">B</option>
          </select>
        </label>
      )}
      <span className="text-[12px]" style={{ color: 'var(--muted-2)' }} data-testid={`rom-net-hint-${id}`}>
        {ROM_NET_HINT[value ? 'on' : 'off']}
      </span>
      <span className="text-[12px]" style={{ color: 'var(--muted)' }}>
        <span data-testid={`rom-net-status-${id}`} data-live={String(device.romState?.net?.live ?? false)}>
          {romNetStatus(device)}
        </span>
        {pending && <span data-testid={`rom-net-pending-${id}`}>{' · Waiting for the board'}</span>}
      </span>
      {error && (
        <span role="alert" className="text-[13px]" style={{ color: 'var(--amber-text)', overflowWrap: 'anywhere' }}
              data-testid={`rom-net-error-${id}`}>{error}</span>
      )}
    </div>
  );
}
