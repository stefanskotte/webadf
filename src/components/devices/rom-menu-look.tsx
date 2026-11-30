'use client';
import { useEffect, useMemo, useRef } from 'react';
import type { DeviceListItem } from '@/lib/queries';
import { HelpTip } from '@/components/help/help-tip';
import {
  MENU_COLOUR_PRESETS, MENU_COLOUR_ROLES, colourCss, colourFromCss, colourHex, colourPresetOf, normaliseMenu,
  type MenuColours, type MenuLook,
} from '@/lib/rom/menu-config';
import { menuPreview, previewPlanes } from '@/lib/rom/menu-preview';
import { menuRgba, MENU_SCREEN_H, MENU_SCREEN_W } from '@/lib/rom/menu-render';

const FIELD = 'min-h-[38px] w-full rounded-[10px] border px-3 text-[13px] disabled:opacity-50 sm:max-w-[320px]';
const FIELD_STYLE = { background: 'var(--surface)', borderColor: 'var(--line)', color: 'var(--ink)' } as const;
const CUSTOM = 'custom';

/**
 * The Amiga's boot menu as the board would show it: the TypeScript port of the adapter's renderer (menu-render.ts)
 * drawn 640x200 into a canvas, shown at 640x400 scaled to the width (hires pixels are twice as tall as wide).
 */
export function MenuPreviewCanvas({ planes, colours, testId }: { planes: Uint16Array; colours: readonly number[]; testId?: string }) {
  const ref = useRef<HTMLCanvasElement>(null);
  useEffect(() => {
    const ctx = ref.current?.getContext('2d');
    if (!ctx) return;
    const img = ctx.createImageData(MENU_SCREEN_W, MENU_SCREEN_H);
    menuRgba(planes, colours, img.data);
    ctx.putImageData(img, 0, 0);
  }, [planes, colours]);
  return (
    <canvas ref={ref} width={MENU_SCREEN_W} height={MENU_SCREEN_H} data-testid={testId}
            role="img" aria-label="Preview of the Amiga's boot menu"
            className="block w-full rounded-[8px] border"
            style={{ aspectRatio: `${MENU_SCREEN_W} / ${MENU_SCREEN_H * 2}`, imageRendering: 'pixelated', borderColor: 'var(--line)' }} />
  );
}

/**
 * Board settings › Boot menu › Look (wifirom#8, #7): the layout, the colours (a preset or four of the Amiga's 12-bit
 * colours) and what the menu shows, with a live preview from the board's real ROMs and the draft's title and names.
 */
export function RomMenuLook({ device, value, onChange, title, countdown, busy = false }: {
  device: DeviceListItem; value: MenuLook; onChange: (v: MenuLook) => void; title: string; countdown: number; busy?: boolean;
}) {
  const id = device.id;
  const preset = colourPresetOf(value.colours);
  const preview = useMemo(() => menuPreview(device.romState, device.romLibrary ?? [],
    normaliseMenu({ ...(device.romMenu ?? {}), title, countdown, look: value })), [device.romState, device.romLibrary, device.romMenu, title, countdown, value]);
  const planes = useMemo(() => (preview ? previewPlanes(preview) : null), [preview]);
  const setColour = (i: number, css: string) => {
    const v = colourFromCss(css);
    if (v === null) return;
    const colours = [...value.colours] as MenuColours;
    colours[i] = v;
    onChange({ ...value, colours });
  };
  return (
    <div className="flex flex-col gap-2" data-testid={`rom-menu-look-${id}`}>
      <span className="flex items-center gap-1.5 text-[13px] font-semibold" style={{ color: 'var(--ink)' }}>
        Look
        <HelpTip topic="boot-menu-look" />
      </span>
      <label className="flex flex-col gap-1 text-[13px]" style={{ color: 'var(--muted)' }}>
        Layout
        <select value={value.layout} disabled={busy} data-testid={`rom-menu-layout-${id}`}
                onChange={(e) => onChange({ ...value, layout: e.target.value === 'icons' ? 'icons' : 'list' })} className={FIELD} style={FIELD_STYLE}>
          <option value="list">List (default)</option>
          <option value="icons">Icons</option>
        </select>
      </label>
      <label className="flex flex-col gap-1 text-[13px]" style={{ color: 'var(--muted)' }}>
        Colours
        <select value={preset?.id ?? CUSTOM} disabled={busy} data-testid={`rom-menu-colours-${id}`}
                onChange={(e) => {
                  const p = MENU_COLOUR_PRESETS.find((x) => x.id === e.target.value);
                  // Custom starts from the colours shown, for the pickers to change.
                  if (p) onChange({ ...value, colours: [...p.colours] as MenuColours });
                }}
                className={FIELD} style={FIELD_STYLE}>
          {MENU_COLOUR_PRESETS.map((p, i) => <option key={p.id} value={p.id}>{p.label}{i === 0 ? ' (default)' : ''}</option>)}
          <option value={CUSTOM} disabled={!!preset}>Custom (change a colour below)</option>
        </select>
      </label>
      <div className="grid grid-cols-2 gap-2 sm:grid-cols-4" data-testid={`rom-menu-pickers-${id}`}>
        {MENU_COLOUR_ROLES.map((role, i) => (
          <label key={role} className="flex items-center gap-2 text-[13px]" style={{ color: 'var(--muted)' }}>
            <input type="color" value={colourCss(value.colours[i])} disabled={busy} data-testid={`rom-menu-colour-${i}-${id}`}
                   aria-label={`${role} colour`} onChange={(e) => setColour(i, e.target.value)}
                   className="h-[30px] w-[38px] shrink-0 cursor-pointer rounded-[8px] border p-0.5 disabled:opacity-50"
                   style={{ borderColor: 'var(--line)', background: 'var(--surface)' }} />
            <span className="flex flex-col leading-tight">
              <span style={{ color: 'var(--ink)' }}>{role}</span>
              <span className="font-mono text-[11px]">{colourHex(value.colours[i])}</span>
            </span>
          </label>
        ))}
      </div>
      <fieldset className="flex flex-col gap-1 text-[13px]" style={{ color: 'var(--muted)' }}>
        <legend className="mb-1">Show</legend>
        <label className="flex items-center gap-2" style={{ color: 'var(--ink)' }}>
          <input type="checkbox" checked={value.show.notes} disabled={busy} data-testid={`rom-menu-show-notes-${id}`}
                 onChange={(e) => onChange({ ...value, show: { ...value.show, notes: e.target.checked } })} />
          Notes column <span style={{ color: 'var(--muted-2)' }}>(list layout)</span>
        </label>
        <label className="flex items-center gap-2" style={{ color: 'var(--ink)' }}>
          <input type="checkbox" checked={value.show.hints} disabled={busy} data-testid={`rom-menu-show-hints-${id}`}
                 onChange={(e) => onChange({ ...value, show: { ...value.show, hints: e.target.checked } })} />
          Key hints line
        </label>
      </fieldset>
      {planes && preview ? (
        <MenuPreviewCanvas planes={planes} colours={preview.colours} testId={`rom-menu-preview-${id}`} />
      ) : (
        <span className="text-[12px]" style={{ color: 'var(--muted-2)' }} data-testid={`rom-menu-preview-none-${id}`}>
          The preview shows once the board has reported its ROMs.
        </span>
      )}
      <span className="text-[12px]" style={{ color: 'var(--muted-2)' }}>
        The Amiga shows 4 bits a colour channel, so a picked colour is rounded to the nearest it can show. A look other
        than the default needs the board&apos;s latest firmware.
      </span>
    </div>
  );
}
