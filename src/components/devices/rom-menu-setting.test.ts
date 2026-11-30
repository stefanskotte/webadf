import { createElement } from 'react';
import { renderToStaticMarkup } from 'react-dom/server';
import { describe, expect, it } from 'vitest';
import type { DeviceListItem } from '@/lib/queries';
import { MENU_LOOK_DEFAULT } from '@/lib/rom/menu-config';
import { RomMenuSetting, holdChoices, startupChoices } from './rom-menu-setting';

const render = (startup = 1, resetHold = 15) => renderToStaticMarkup(createElement(RomMenuSetting, {
  device: { id: 'r1' } as unknown as DeviceListItem, value: { title: '', countdown: 10, startup, resetHold, look: MENU_LOOK_DEFAULT }, onChange: () => {},
}));

describe('RomMenuSetting', () => {
  it('offers the long reset\'s hold only with the long reset in the trigger (2026-11-30)', () => {
    expect(render(1)).not.toContain('rom-menu-hold-r1');
    for (const startup of [16, 17]) {
      const html = render(startup, 30);
      const sel = html.slice(html.indexOf('data-testid="rom-menu-hold-r1"'));
      const opts = [...sel.matchAll(/<option value="(\d+)"[^>]*>([^<]*)</g)].slice(0, 5).map((m) => [Number(m[1]), m[2]]);
      expect(opts).toEqual([[10, '1 s'], [15, '1.5 s (default)'], [20, '2 s'], [30, '3 s'], [50, '5 s']]);
      expect(sel).toMatch(/<option value="30" selected="">/);
      expect(html).toMatch(/hold Ctrl\+Amiga\+Amiga for at least/);
    }
    expect(holdChoices(15)).toEqual([10, 15, 20, 30, 50]);
    expect(holdChoices(70)).toEqual([10, 15, 20, 30, 50, 70]);
  });
  it('says the settings reach the adapter only while the Amiga is on', () => {
    const html = render();
    expect(html).toContain('data-testid="rom-menu-amiga-on-r1"');
    expect(html).toMatch(/saved to the adapter only while the Amiga is on/);
  });
  it('offers the eight start-up triggers in order, says why and that the left button and Del need the latest firmware', () => {
    const html = render(4);
    const opts = [...html.matchAll(/<option value="(\d+)"[^>]*>([^<]*)</g)].map((m) => [Number(m[1]), m[2]]);
    expect(opts.slice(-8)).toEqual([[0, 'Off'], [1, 'Right mouse button (default)'], [4, 'Left mouse button'], [2, 'Help key'],
      [8, 'Del key'], [3, 'Right mouse button or Help'], [16, 'Long reset (hold Ctrl+Amiga+Amiga)'],
      [17, 'Right mouse button or long reset']]);
    expect(html).toMatch(/<option value="4" selected="">/);
    expect(html.replace(/&#x27;/g, "'")).toMatch(/use the right button, Help or Del at start-up[^]*left\s+button and Del need the board's latest firmware/);
  });
  it('shows a stored trigger the choices lack by its parts, so the select never shows another', () => {
    expect(startupChoices(1)).toHaveLength(8);
    expect(startupChoices(24).at(-1)).toEqual({ value: 24, label: 'Del or long reset held' });
    expect(startupChoices(12).at(-1)).toEqual({ value: 12, label: 'Left mouse button or Del held' });
    expect(startupChoices(15).at(-1)!.label).toBe('Right mouse button or left mouse button or Help or Del held');
    expect(render(12)).toMatch(/<option value="12" selected="">Left mouse button or Del held</);
  });
});

describe('RomMenuSetting: the look (2026-11-30)', () => {
  const board = {
    id: 'r1', romLibrary: [], romMenu: null,
    romState: { bus: 16, adapters: ['ok'], free: 0, running: 0, default: 0, images: [{ crc: 'aaaaaaaa', size: 524288, ver: 40, rev: 63 }], jobAck: 0, job: null },
  } as unknown as DeviceListItem;
  const html = (look = MENU_LOOK_DEFAULT, device = board) => renderToStaticMarkup(createElement(RomMenuSetting, {
    device, value: { title: '', countdown: 10, startup: 1, resetHold: 15, look }, onChange: () => {},
  }));
  it('offers the layouts, the colour presets with Custom, the four role pickers and both Show boxes, and the preview', () => {
    const h = html();
    expect(h).toContain('data-testid="rom-menu-look-r1"');
    expect([...h.matchAll(/<option value="(list|icons)"[^>]*>([^<]*)</g)].map((m) => m[2])).toEqual(['List (default)', 'Icons']);
    const col = h.slice(h.indexOf('data-testid="rom-menu-colours-r1"'));
    expect([...col.matchAll(/<option value="([a-z0-9]+)"[^>]*>([^<]*)</g)].slice(0, 4).map((m) => m[2]))
      .toEqual(['Kickstart 2.0 (default)', 'Workbench 1.3', 'Dark', 'Custom (change a colour below)']);
    expect(col).toMatch(/<option value="ks20" selected="">/);
    for (const role of ['Background', 'Text', 'Light', 'Accent']) expect(h).toContain(`aria-label="${role} colour"`);
    expect(h).toMatch(/data-testid="rom-menu-colour-3-r1"[^>]*value="#6688bb"|value="#6688bb"[^>]*data-testid="rom-menu-colour-3-r1"/);
    expect(h).toContain('$68B');
    expect(h).toContain('Notes column');
    expect(h).toContain('Key hints line');
    expect(h).toContain('data-testid="rom-menu-preview-r1"');
    expect(h).toMatch(/<canvas[^>]*width="640"[^>]*height="200"/);
  });
  it('shows a custom look as Custom, and no preview without a report', () => {
    const h = html({ layout: 'icons', show: { notes: false, hints: false }, colours: [0x123, 0, 0xfff, 0x68b] });
    expect(h.slice(h.indexOf('data-testid="rom-menu-colours-r1"'))).toMatch(/<option value="custom" selected="">/);
    expect(h).toMatch(/<option value="icons" selected="">/);
    expect(html(MENU_LOOK_DEFAULT, { ...board, romState: null } as unknown as DeviceListItem)).toContain('data-testid="rom-menu-preview-none-r1"');
  });
});
