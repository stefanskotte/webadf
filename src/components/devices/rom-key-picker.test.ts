import { createElement } from 'react';
import { renderToStaticMarkup } from 'react-dom/server';
import { describe, expect, it } from 'vitest';
import { KeyPicker } from './rom-board-card';

const render = (value: number, taken: Map<number, string>) =>
  renderToStaticMarkup(createElement(KeyPicker, { value, taken, onChange: () => {} }));
const button = (html: string, k: number) => new RegExp(`<button[^>]*data-testid="rom-key-${k}"[^>]*>`).exec(html)?.[0] ?? '';

describe('the Start-up key dialog (2026-11-28)', () => {
  it('offers None and F1-F10, the current one checked', () => {
    const html = render(3, new Map());
    const labels = [...html.matchAll(/data-testid="rom-key-\d+"[^>]*>([^<]+)</g)].map((m) => m[1]);
    expect(labels).toEqual(['None', 'F1', 'F2', 'F3', 'F4', 'F5', 'F6', 'F7', 'F8', 'F9', 'F10']);
    expect(button(html, 3)).toContain('aria-checked="true"');
    expect(button(html, 0)).toContain('aria-checked="false"');
    expect(html).not.toContain('rom-key-taken');
  });
  it('shows the keys other ROMs on the board hold as taken, by whom, and not selectable', () => {
    const html = render(0, new Map([[2, 'Kickstart 3.1'], [7, 'DiagROM']]));
    expect(button(html, 2)).toMatch(/disabled=""/);
    expect(button(html, 2)).toContain('title="Taken by Kickstart 3.1"');
    expect(button(html, 7)).toMatch(/disabled=""/);
    expect(button(html, 3)).not.toMatch(/disabled=""/);
    expect(button(html, 0)).not.toMatch(/disabled=""/);
    expect(html).toMatch(/Taken on this board: F2 Kickstart 3.1 · F7 DiagROM/);
    expect(html).toMatch(/the menu opens/);
  });
});
