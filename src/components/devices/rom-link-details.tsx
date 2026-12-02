'use client';
import type { DeviceListItem } from '@/lib/queries';
import { romLinkDetails } from '@/lib/rom/link-details';
import { HelpTip } from '@/components/help/help-tip';

/** "ROM link details" (src/lib/rom/link-details.ts): the board's own view of its adapter ports and romnet, from its last
 *  status report (at least once a minute while it is online), folded away by default. Read-only. */
export function RomLinkDetails({ device }: { device: DeviceListItem }) {
  const id = device.id;
  const groups = romLinkDetails(device.romState);
  if (groups.length === 0) return null;
  return (
    <details className="group flex flex-col gap-2" data-testid={`rom-link-details-${id}`}>
      <summary className="flex cursor-pointer list-none items-center gap-1.5 text-[14px] font-semibold"
               style={{ color: 'var(--ink)' }} data-testid={`rom-link-details-toggle-${id}`}>
        <svg width="12" height="12" viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="2.5"
             strokeLinecap="round" strokeLinejoin="round" aria-hidden="true" className="transition-transform group-open:rotate-90">
          <path d="M9 6l6 6-6 6" />
        </svg>
        ROM link details
        <HelpTip topic="romnet" />
      </summary>
      <div className="mt-2 flex flex-col gap-2">
        {groups.map((g) => (
          <dl key={g.title} className="grid grid-cols-[auto_minmax(0,1fr)] gap-x-4 gap-y-1 rounded-[12px] px-3.5 py-3 text-[13px]"
              style={{ background: 'var(--surface-2)' }}>
            <dt className="col-span-2 text-[12px] font-semibold" style={{ color: 'var(--muted)' }}>{g.title}</dt>
            {g.rows.map((r) => (
              <div key={r.testId} className="contents">
                <dt style={{ color: 'var(--muted)' }}>{r.label}</dt>
                <dd style={{ color: 'var(--ink)', overflowWrap: 'anywhere' }} data-testid={`${r.testId}-${id}`}>{r.value}</dd>
              </div>
            ))}
          </dl>
        ))}
        <span className="text-[12px]" style={{ color: 'var(--muted-2)' }}>
          As the board last reported it{device.romStateAt ? ` (${new Date(device.romStateAt).toLocaleTimeString()})` : ''}.
        </span>
      </div>
    </details>
  );
}
