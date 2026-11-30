'use client';
import type { DeviceListItem } from '@/lib/queries';
import { HelpTip } from '@/components/help/help-tip';
import {
  MENU_COUNTDOWN_CHOICES, MENU_DEFAULT_TITLE, MENU_RESET_HOLD_CHOICES, MENU_RESET_HOLD_DEFAULT, MENU_STARTUP_CHOICES,
  MENU_TITLE_MAX, holdLabel, type MenuLook, type MenuStartup,
} from '@/lib/rom/menu-config';
import { RomMenuLook } from './rom-menu-look';

/**
 * resetHold: the long reset's hold, tenths of a second; look: the menu's look (both always set in a draft; the
 * defaults when none is stored).
 */
export type MenuDraft = { title: string; countdown: number; startup: MenuStartup; resetHold: number; look: MenuLook };

/** The hold choices, plus a stored hold set some other way. */
export const holdChoices = (v: number): number[] => (MENU_RESET_HOLD_CHOICES as readonly number[]).includes(v)
  ? [...MENU_RESET_HOLD_CHOICES] : [...MENU_RESET_HOLD_CHOICES, v].sort((a, b) => a - b);

/** The card's choices, plus a stored value set some other way (so the select never shows the wrong one). */
const countdownChoices = (v: number): number[] => (MENU_COUNTDOWN_CHOICES as readonly number[]).includes(v)
  ? [...MENU_COUNTDOWN_CHOICES] : [...MENU_COUNTDOWN_CHOICES, v].sort((a, b) => a - b);

/** The trigger choices, plus a stored bit set made some other way (shown by its parts, so the select never lies). */
export function startupChoices(v: MenuStartup): { value: MenuStartup; label: string }[] {
  if (MENU_STARTUP_CHOICES.some((c) => c.value === v)) return MENU_STARTUP_CHOICES;
  const parts = [[1, 'right mouse button'], [4, 'left mouse button'], [2, 'Help'], [8, 'Del'], [16, 'long reset']] as const;
  const words = parts.filter(([b]) => v & b).map(([, w]) => w).join(' or ');
  return [...MENU_STARTUP_CHOICES, { value: v, label: words ? `${words[0].toUpperCase()}${words.slice(1)} held` : `Setting ${v}` }];
}

const FIELD = 'min-h-[38px] w-full rounded-[10px] border px-3 text-[13px] disabled:opacity-50 sm:max-w-[320px]';
const FIELD_STYLE = { background: 'var(--surface)', borderColor: 'var(--line)', color: 'var(--ink)' } as const;

/**
 * Board settings, ROM boards: "Boot menu" -- the menu's title, the countdown before the default boots, what opens
 * it at start-up, and its look (rom-menu-look.tsx, with a live preview). A controlled section of the Board settings modal (a draft the modal's Save sends as a `menu` job);
 * the per-ROM names and hiding live in each ROM row's menu on the card.
 */
export function RomMenuSetting({ device, value, onChange, busy = false }: {
  device: DeviceListItem; value: MenuDraft; onChange: (v: MenuDraft) => void; busy?: boolean;
}) {
  const id = device.id;
  return (
    <div className="flex flex-col gap-2" data-testid={`rom-menu-setting-${id}`}>
      <span className="flex items-center gap-1.5">
        <span className="text-[14px] font-semibold" style={{ color: 'var(--ink)' }}>Boot menu</span>
        <HelpTip topic="boot-menu" />
      </span>
      <label className="flex flex-col gap-1 text-[13px]" style={{ color: 'var(--muted)' }}>
        Title
        <input type="text" value={value.title} maxLength={MENU_TITLE_MAX} disabled={busy}
               data-testid={`rom-menu-title-${id}`} placeholder={MENU_DEFAULT_TITLE}
               onChange={(e) => onChange({ ...value, title: e.target.value })} className={FIELD} style={FIELD_STYLE} />
      </label>
      <label className="flex flex-col gap-1 text-[13px]" style={{ color: 'var(--muted)' }}>
        Countdown before the default boots
        <select value={value.countdown} disabled={busy} data-testid={`rom-menu-countdown-${id}`}
                onChange={(e) => onChange({ ...value, countdown: Number(e.target.value) })} className={FIELD} style={FIELD_STYLE}>
          {countdownChoices(value.countdown).map((c) => <option key={c} value={c}>{c === 0 ? 'Off (wait for a key)' : `${c} s`}</option>)}
        </select>
      </label>
      <label className="flex flex-col gap-1 text-[13px]" style={{ color: 'var(--muted)' }}>
        Hotkey for boot menu
        <select value={value.startup} disabled={busy} data-testid={`rom-menu-startup-${id}`}
                onChange={(e) => onChange({ ...value, startup: Number(e.target.value) as MenuStartup })} className={FIELD} style={FIELD_STYLE}>
          {startupChoices(value.startup).map((c) => <option key={c.value} value={c.value}>{c.label}</option>)}
        </select>
      </label>
      {(value.startup & 16) !== 0 && (
        <label className="flex flex-col gap-1 text-[13px]" style={{ color: 'var(--muted)' }}>
          Long reset: hold Ctrl+Amiga+Amiga for at least
          <select value={value.resetHold} disabled={busy} data-testid={`rom-menu-hold-${id}`}
                  onChange={(e) => onChange({ ...value, resetHold: Number(e.target.value) })} className={FIELD} style={FIELD_STYLE}>
            {holdChoices(value.resetHold).map((h) => (
              <option key={h} value={h}>{holdLabel(h)}{h === MENU_RESET_HOLD_DEFAULT ? ' (default)' : ''}</option>
            ))}
          </select>
        </label>
      )}
      <span className="text-[12px]" style={{ color: 'var(--muted-2)' }} data-testid={`rom-menu-startup-note-${id}`}>
        Some expansion cards use the right button, Help or Del at start-up themselves: pick one yours doesn&apos;t. The left
        button and Del need the board&apos;s latest firmware. A long reset needs the latest firmware too, and a keyboard
        whose reset lasts as long as the keys are held (a real Amiga keyboard does; a tap is about 0.5 s).
      </span>
      <RomMenuLook device={device} value={value.look} onChange={(look) => onChange({ ...value, look })}
                   title={value.title} countdown={value.countdown} busy={busy} />
      <span className="text-[12px]" style={{ color: 'var(--muted-2)' }}>
        What the Amiga&apos;s boot menu shows. Names, hiding and start-up keys are set per ROM, from its ⋯ menu on the card.
      </span>
      <span className="text-[12px]" style={{ color: 'var(--muted-2)' }} data-testid={`rom-menu-amiga-on-${id}`}>
        These settings are saved to the adapter only while the Amiga is on.
      </span>
    </div>
  );
}
