import { createElement } from 'react';
import { renderToStaticMarkup } from 'react-dom/server';
import { describe, expect, it } from 'vitest';
import type { DeviceListItem } from '@/lib/queries';
import { RomMenuSetting, startupChoices } from './rom-menu-setting';

const render = (startup = 1) => renderToStaticMarkup(createElement(RomMenuSetting, {
  device: { id: 'r1' } as unknown as DeviceListItem, value: { title: '', countdown: 10, startup }, onChange: () => {},
}));

describe('RomMenuSetting', () => {
  it('says the settings reach the adapter only while the Amiga is on', () => {
    const html = render();
    expect(html).toContain('data-testid="rom-menu-amiga-on-r1"');
    expect(html).toMatch(/saved to the adapter only while the Amiga is on/);
  });
  it('offers the eight start-up triggers in order, says why and that the left button and Del need the latest firmware', () => {
    const html = render(4);
    const opts = [...html.matchAll(/<option value="(\d+)"[^>]*>([^<]*)</g)].map((m) => [Number(m[1]), m[2]]);
    expect(opts.slice(-8)).toEqual([[0, 'Off'], [1, 'Right mouse button (default)'], [4, 'Left mouse button'], [2, 'Help key'],
      [8, 'Del key'], [3, 'Right mouse button or Help'], [16, 'Long reset (hold Ctrl+Amiga+Amiga 2 s)'],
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
