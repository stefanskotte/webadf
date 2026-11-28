import { createElement } from 'react';
import { renderToStaticMarkup } from 'react-dom/server';
import { describe, expect, it } from 'vitest';
import type { DeviceListItem } from '@/lib/queries';
import { RomMenuSetting } from './rom-menu-setting';

const render = () => renderToStaticMarkup(createElement(RomMenuSetting, {
  device: { id: 'r1' } as unknown as DeviceListItem, value: { title: '', countdown: 10, startup: 1 }, onChange: () => {},
}));

describe('RomMenuSetting', () => {
  it('says the settings reach the adapter only while the Amiga is on', () => {
    const html = render();
    expect(html).toContain('data-testid="rom-menu-amiga-on-r1"');
    expect(html).toMatch(/saved to the adapter only while the Amiga is on/);
  });
});
