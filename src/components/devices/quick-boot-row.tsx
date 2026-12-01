'use client';

import { useState, useTransition } from 'react';
import { useRouter } from 'next/navigation';
import type { DeviceListItem } from '@/lib/queries';
import { QUICK_BOOT_ORIG_NOTE, quickBootCapable, quickBootRow } from '@/lib/quick-boot';
import { HelpTip } from '@/components/help/help-tip';
import { requestQuickBoot } from './device-actions';
import { BOX_BTN, BOX_BTN_STYLE } from './box-button';

/**
 * The card's Quick boot row (spec 2026-12-01, "Web app"): "Empty", or the disk the board keeps in its flash with whether
 * it has stored it yet ("Saving to board…" until the board's `qb` names it, then "Stored on board"), "A newer version
 * exists" with Update, and Remove. Shown for a board that has said what its slot holds (the capability), and for one that
 * has a disk set although its firmware no longer says (a rollback), so Remove stays reachable.
 */
export function QuickBootRow({ device }: { device: DeviceListItem }) {
  const router = useRouter();
  const [busy, setBusy] = useState<null | 'update' | 'remove'>(null);
  const [refreshing, startRefresh] = useTransition();
  if (!quickBootCapable(device) && device.quickBootSha256 === null) return null;
  const row = quickBootRow(device);
  const id = device.id;

  async function act(op: 'update' | 'remove') {
    setBusy(op);
    try {
      if (await requestQuickBoot(id, op)) startRefresh(() => router.refresh());
    } finally {
      setBusy(null);
    }
  }
  const off = busy !== null || refreshing;

  return (
    <div className="flex flex-wrap items-center gap-x-4 gap-y-2 rounded-[14px] border px-4 py-3.5" style={{ borderColor: 'var(--line)' }}
         data-testid={`quick-boot-${id}`} data-state={row.kind === 'set' ? row.state : 'empty'}>
      <div className="flex min-w-[12rem] flex-1 flex-col gap-[3px]">
        <span className="flex items-center gap-1">
          <span className="text-[14px] font-semibold" style={{ color: 'var(--ink)' }}>Quick boot</span>
          <HelpTip topic="quick-boot" />
        </span>
        {row.kind === 'empty' ? (
          <span className="text-[13px]" style={{ color: 'var(--muted)' }} data-testid={`quick-boot-empty-${id}`}>
            Empty
          </span>
        ) : (
          <>
            <span className="text-[13px]" style={{ color: 'var(--ink)', overflowWrap: 'anywhere' }}
                  data-testid={`quick-boot-title-${id}`}>{row.title}</span>
            <span className="text-[12px]" style={{ color: row.state === 'stored' ? 'var(--muted)' : 'var(--amber-text)' }}
                  data-testid={`quick-boot-state-${id}`}>{row.stateText}</span>
            {row.newer && (
              <span className="text-[12px]" style={{ color: 'var(--muted)' }} data-testid={`quick-boot-newer-${id}`}>
                A newer version exists
              </span>
            )}
          </>
        )}
        {device.origDriveActive && (
          <span className="text-[12px]" style={{ color: 'var(--muted-2)' }} data-testid={`quick-boot-orig-${id}`}>
            {QUICK_BOOT_ORIG_NOTE}
          </span>
        )}
      </div>
      {row.kind === 'set' && (
        <div className="flex flex-wrap items-center gap-2">
          {row.newer && (
            <button type="button" onClick={() => void act('update')} disabled={off} className={BOX_BTN} style={BOX_BTN_STYLE}
                    data-testid={`quick-boot-update-${id}`}>
              {busy === 'update' ? 'Updating…' : 'Update'}
            </button>
          )}
          <button type="button" onClick={() => void act('remove')} disabled={off} className={BOX_BTN} style={BOX_BTN_STYLE}
                  data-testid={`quick-boot-remove-${id}`}>
            {busy === 'remove' ? 'Removing…' : 'Remove'}
          </button>
        </div>
      )}
    </div>
  );
}
