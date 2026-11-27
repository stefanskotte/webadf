import { describe, it, expect } from 'vitest';
import { createElement } from 'react';
import { renderToStaticMarkup } from 'react-dom/server';
import { BANK_GRID, type BankCommand } from '@/lib/files/bank';
import { ButtonBank } from './button-bank';

const noop = () => {};
const none = Object.fromEntries(BANK_GRID.filter((c): c is BankCommand => c !== null).map((c) => [c, null])) as Record<BankCommand, string | null>;
const render = (reasons: Partial<Record<BankCommand, string | null>>, busy = false, showInfo = true) => renderToStaticMarkup(createElement(ButtonBank, {
  device: 'LIBRARY', reasons: { ...none, ...reasons }, busy, showInfo, primaryCopy: false, onDevice: noop, onCommand: noop,
}));
const tagOf = (html: string, testid: string) => html.match(new RegExp(`<[a-z]+\\b[^>]*data-testid="${testid}"[^>]*>`))?.[0];
const attr = (tag: string, name: string) => tag.match(new RegExp(`\\b${name}="([^"]*)"`))?.[1];

describe('ButtonBank (Files 2 §2.3)', () => {
  it('a command that cannot apply is aria-disabled, and a screen reader hears why (not only a tooltip)', () => {
    const html = render({ rename: 'Select one item to rename it' });
    const b = tagOf(html, 'files-rename')!;
    expect(attr(b, 'aria-disabled')).toBe('true');
    // Not `disabled`: it stays focusable and a click or Enter says the reason (the manager toasts it).
    expect(b).not.toMatch(/\sdisabled(=|\s|>)/);
    expect(attr(b, 'title')).toBe('Select one item to rename it');
    const id = attr(b, 'aria-describedby')!;
    expect(id).toBeTruthy();
    expect(html).toMatch(new RegExp(`id="${id}"[^>]*>Select one item to rename it<`));
  });
  it('a command that applies carries neither', () => {
    const b = tagOf(render({}), 'files-info')!;
    expect(attr(b, 'aria-disabled')).toBeUndefined();
    expect(attr(b, 'aria-describedby')).toBeUndefined();
  });
  it('while an operation runs every command is aria-disabled', () => {
    expect(attr(tagOf(render({}, true), 'files-info')!, 'aria-disabled')).toBe('true');
  });
  it('while an operation runs each command is described by the status row, which says what runs (Task 8 review)', () => {
    const html = render({ rename: 'Select one item to rename it' }, true);
    expect(attr(tagOf(html, 'files-info')!, 'aria-describedby')).toBe('files-busy');
    // A command with its own reason too: both are read.
    expect(attr(tagOf(html, 'files-rename')!, 'aria-describedby')!.split(' ')).toEqual(['files-busy', 'files-why-rename']);
    // The busy state wins the tooltip: what runs now, not what would be wrong after.
    expect(attr(tagOf(render({}), 'files-info')!, 'aria-describedby')).toBeUndefined();
  });
  it('the device column: STASH:, LIBRARY:, NET:, the source pane\'s pressed', () => {
    const html = render({});
    expect([...html.matchAll(/data-testid="files-dev-([A-Z]+)"/g)].map((m) => m[1])).toEqual(['STASH', 'LIBRARY', 'NET', 'ROM', 'WIFIROM']);
    expect(attr(tagOf(html, 'files-dev-LIBRARY')!, 'aria-pressed')).toBe('true');
  });
  it('Show .info looks pressed when .info files are shown, like the device column\'s pressed button', () => {
    const on = tagOf(render({}, false, true), 'files-showinfo')!;
    expect(attr(on, 'aria-pressed')).toBe('true');
    expect(attr(on, 'style')).toMatch(/background:var\(--ink\)/);
    expect(attr(on, 'style')).toMatch(/color:var\(--surface\)/);
    const off = tagOf(render({}, false, false), 'files-showinfo')!;
    expect(attr(off, 'aria-pressed')).toBe('false');
    expect(attr(off, 'style') ?? '').not.toMatch(/--ink\)/);
  });
});
