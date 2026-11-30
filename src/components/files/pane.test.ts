import { describe, it, expect } from 'vitest';
import { createElement } from 'react';
import { renderToStaticMarkup } from 'react-dom/server';
import type { FsEntry, Listing } from '@/lib/files/types';
import { EMPTY_SELECTION, type Selection } from '@/lib/files/selection';
import { Pane, subLine, type PaneProps } from './pane';

const entry = (name: string, kind: FsEntry['kind'], o: Partial<FsEntry> = {}): FsEntry => ({
  name, kind, path: `LIBRARY:/g/d/${name}`, size: kind === 'file' ? 1000 : null, date: '2019-08-14T00:00:00.000Z',
  protection: '----rwed', comment: null, marks: [], ...o,
});

const diskListing: Listing = {
  path: 'LIBRARY:/g/d',
  crumbs: [{ label: 'LIBRARY:', path: 'LIBRARY:' }, { label: 'SysInfo', path: 'LIBRARY:/g' }, { label: 'Disk 1', path: 'LIBRARY:/g/d' }],
  // Files first on purpose: the pane sorts, folders first.
  entries: [entry('List', 'file', { size: 5120 }), entry('Assign', 'file', { size: 3072, protection: 'hsparwed' }), entry('Tools', 'dir')],
  writable: true, readOnlyReason: null, disk: null, meta: '1 folder · 2 files',
};

const stashListing: Listing = {
  path: 'STASH:', crumbs: [{ label: 'STASH:', path: 'STASH:' }],
  entries: [
    entry('SysInfo.lha', 'archive', { path: 'STASH:/SysInfo.lha', size: 55296 }), entry('t.zip', 'archive', { path: 'STASH:/t.zip', size: 300 }),
    entry('ReadMe', 'file', { path: 'STASH:/ReadMe' }), entry('Game.adf', 'file', { path: 'STASH:/Game.adf', size: 901120 }),
    entry('Old.adf', 'file', { path: 'STASH:/Old.adf', size: 901120, marks: ['in the library'] }),
  ],
  writable: true, readOnlyReason: null, disk: null, meta: '3 files · 1 MB',
};

const rootListing: Listing = {
  path: 'LIBRARY:', crumbs: [{ label: 'LIBRARY:', path: 'LIBRARY:' }],
  entries: [entry('SysInfo', 'title', { path: 'LIBRARY:/g', protection: null, date: null })],
  writable: false, readOnlyReason: null, disk: null, meta: '1 titles',
};

const noop = () => {};
function render(o: Partial<PaneProps> = {}): string {
  const props: PaneProps = {
    side: 'left', active: true, listing: diskListing, loading: false, error: null,
    sort: { key: 'name', dir: 'asc' }, selection: EMPTY_SELECTION, showComment: false,
    onActivate: noop, onNavigate: noop, onSort: noop, onSetSort: noop, onRowClick: noop, onPickAll: noop, onRowOpen: noop,
    onDragStartRows: noop, onDropRows: noop, onAddToLibrary: noop,
    view: { filter: '', hideInfo: false }, onFilter: noop, onShowInfo: noop, help: 'files', ...o,
  };
  return renderToStaticMarkup(createElement(Pane, props));
}

/** Each row's opening tag, in document order. */
const rows = (html: string) => [...html.matchAll(/<tr\b[^>]*data-testid="pane-row"[^>]*>/g)].map((m) => m[0]);
const attr = (tag: string, name: string) => tag.match(new RegExp(`\\b${name}="([^"]*)"`))?.[1];
/** The opening tag of the element carrying `testid`. */
const tagOf = (html: string, testid: string) => html.match(new RegExp(`<[a-z]+\\b[^>]*data-testid="${testid}"[^>]*>`))?.[0];

describe('Pane (Files increment 1, Task 7)', () => {
  it('is a labelled section carrying its side and whether it is active', () => {
    const html = render();
    const root = tagOf(html, 'pane-left')!;
    expect(root).toMatch(/^<section\b/);
    expect(attr(root, 'data-active')).toBe('true');
    expect(attr(root, 'aria-label')).toBe('Left pane');
    const right = tagOf(render({ side: 'right', active: false }), 'pane-right')!;
    expect(attr(right, 'data-active')).toBe('false');
    expect(attr(right, 'aria-label')).toBe('Right pane');
  });

  it('draws the strip it is given above the error when the disk image could not be read (final review)', () => {
    const strip = createElement('div', { 'data-testid': 'the-strip' });
    const html = render({ listing: null, error: 'The disk image could not be read. Try again in a moment.', strip });
    expect(html).toContain('data-testid="the-strip"');
    expect(html.indexOf('the-strip')).toBeLessThan(html.indexOf('pane-left-error'));
  });

  it('a collection row is a folder with its title count in the Size cell, first at the root (Files 2 §3.1)', () => {
    const l: Listing = { ...rootListing, entries: [...rootListing.entries, entry('Demos', 'collection', { path: 'LIBRARY:/c1', size: null, sizeText: '12 titles', protection: null, date: null })] };
    const html = render({ listing: l });
    expect(rows(html).map((t) => attr(t, 'data-name'))).toEqual(['Demos', 'SysInfo']);
    expect(html).toContain('12 titles');
    expect(attr(rows(html)[0], 'data-kind')).toBe('collection');
    expect(subLine(l.entries[1])).toBe('12 titles');
  });
  it('lists folders first, then files by the sort', () => {
    const r = rows(render());
    expect(r.map((t) => attr(t, 'data-name'))).toEqual(['Tools', 'Assign', 'List']);
    expect(r.map((t) => attr(t, 'data-kind'))).toEqual(['dir', 'file', 'file']);
    const desc = rows(render({ sort: { key: 'name', dir: 'desc' } }));
    expect(desc.map((t) => attr(t, 'data-name'))).toEqual(['Tools', 'List', 'Assign']);
  });

  it('marks the sorted column with aria-sort and a hidden glyph; the others are none', () => {
    const html = render();
    expect(attr(tagOf(html, 'pane-left-sort-name')!, 'aria-sort')).toBe('ascending');
    for (const k of ['size', 'protection', 'date']) expect(attr(tagOf(html, `pane-left-sort-${k}`)!, 'aria-sort')).toBe('none');
    expect(html).toMatch(/<span aria-hidden="true"[^>]*>▲<\/span>/);
    expect(html).not.toContain('▼');
    const desc = render({ sort: { key: 'date', dir: 'desc' } });
    expect(attr(tagOf(desc, 'pane-left-sort-date')!, 'aria-sort')).toBe('descending');
    expect(desc).toMatch(/<span aria-hidden="true"[^>]*>▼<\/span>/);
  });

  it('a Comment column only with showComment', () => {
    expect(render()).not.toContain('>Comment<');
    expect(render({ showComment: true })).toContain('>Comment<');
  });

  it('picked rows (indexes into the SORTED rows) are aria-selected, and the foot counts them', () => {
    const selection: Selection = { anchor: 1, cursor: 2, picked: new Set([1, 2]) };
    const html = render({ selection });
    expect(rows(html).map((t) => attr(t, 'aria-selected'))).toEqual(['false', 'true', 'true']);
    expect(html).toMatch(/data-testid="pane-left-foot"[^>]*>(<[^>]*>)*2 of 3 selected · 8 KB/);
    expect(render()).toMatch(/data-testid="pane-left-foot"[^>]*>(<[^>]*>)*1 folder · 2 files/);
  });

  it('draws the eight protection cells the Browse table uses', () => {
    const html = render();
    expect(html).toContain('title="Hidden"');
    expect(html).toContain('title="Deletable"');
    // Assign is hsparwed: every letter on.
    expect(html).toMatch(/title="Hidden"[^>]*>h</);
  });

  it('a read-only line in words when the listing cannot be written', () => {
    expect(render()).not.toContain('pane-left-readonly');
    const ro = render({ listing: { ...diskListing, writable: false, readOnlyReason: 'hfe_read_only' } });
    expect(ro).toMatch(/data-testid="pane-left-readonly"[^>]*>[^<]*HFE disks are read-only\./);
    const held = render({ listing: { ...diskListing, writable: false, readOnlyReason: 'mounted on "A500 bench"' } });
    expect(held).toContain('This disk is in a drive (mounted on &quot;A500 bench&quot;)');
  });

  it('crumbs are buttons in a Path nav; the title bar has no ↑ any more', () => {
    const html = render();
    expect(html).toContain('aria-label="Path"');
    expect(tagOf(html, 'pane-left-crumb-0')).toMatch(/^<button\b/);
    expect(tagOf(html, 'pane-left-crumb-2')).toMatch(/^<button\b/);
    expect(tagOf(html, 'pane-left-up')).toBeUndefined();
    expect(tagOf(render({ listing: rootListing }), 'pane-left-crumb-1')).toBeUndefined();
    const title = html.match(/data-testid="pane-left-title".*?<\/nav>/)![0];
    expect(title).not.toContain('↑');
  });

  describe('the Up one level row (spec 2026-11-02, Part 2b)', () => {
    const tbody = (html: string) => html.match(/<tbody>(.*)<\/tbody>/)![1];
    const upRow = (html: string) => html.match(/<tr\b[^>]*data-testid="pane-left-up-row".*?<\/tr>/)?.[0];

    it('heads the listing: the first row of the body, a button named Up one level, the chip ↑, muted and not bold', () => {
      const html = render();
      expect(tbody(html)).toMatch(/^<tr\b[^>]*data-testid="pane-left-up-row"/);
      const row = upRow(html)!;
      const button = row.match(/<button\b[^>]*>(.*?)<\/button>/)!;
      expect(button[1].replace(/<[^>]+>/g, '')).toBe('↑Up one level');
      // The chip is the row glyphs' chip, hidden from a screen reader so the button is named by its text alone.
      expect(row).toMatch(/<span aria-hidden="true" class="shrink-0 rounded-\[4px\] px-\[5px\] py-px font-mono text-\[10px\] font-semibold"[^>]*>↑<\/span>/);
      expect(button[0]).toContain('color:var(--muted)');
      expect(row).not.toMatch(/<span[^>]*font-semibold[^>]*>Up one level/);
    });

    it('is no selectable row: no checkbox, date or size, no aria-selected, and outside the pane-row rows', () => {
      const html = render();
      const row = upRow(html)!;
      expect(row).not.toContain('type="checkbox"');
      expect(row).not.toContain('aria-selected');
      expect(row).not.toContain('—');
      expect(row).not.toContain('data-name');
      expect(rows(html)).toHaveLength(diskListing.entries.length);
    });

    it('keeps the table square: its cells span every column, with the Comment column too', () => {
      const cols = (html: string) => [...upRow(html)!.matchAll(/<td\b([^>]*)>/g)]
        .reduce((n, m) => n + Number(attr(m[1], 'colSpan') ?? attr(m[1], 'colspan') ?? 1), 0);
      expect(cols(render())).toBe(5);
      expect(cols(render({ showComment: true }))).toBe(6);
    });

    it('is finger-sized below lg and stays in the Name column there', () => {
      const row = upRow(render())!;
      expect(row.match(/<button\b[^>]*>/)![0]).toContain('max-lg:min-h-11');
      const cells = [...row.matchAll(/<td\b[^>]*>/g)].map((m) => m[0]);
      expect(cells[0]).not.toContain('max-lg:hidden');
      expect(cells[1]).not.toContain('max-lg:hidden');
      expect(cells[2]).toContain('max-lg:hidden');
    });

    it('not at a device root', () => {
      expect(upRow(render({ listing: rootListing }))).toBeUndefined();
      expect(upRow(render({ listing: stashListing }))).toBeUndefined();
    });

    it('still heads an empty folder, above Nothing here.', () => {
      const html = render({ listing: { ...diskListing, entries: [] } });
      expect(upRow(html)).toBeDefined();
      expect(html).toContain('Nothing here.');
      expect(html.indexOf('pane-left-up-row')).toBeLessThan(html.indexOf('Nothing here.'));
    });

    it('still heads a filter that matches nothing', () => {
      const html = render({ view: { filter: 'zzz', hideInfo: false } });
      expect(upRow(html)).toBeDefined();
      expect(rows(html)).toHaveLength(0);
      expect(tagOf(html, 'pane-left-no-match')).toBeDefined();
    });

    it('stands above a board\'s reason row, and is on every device: NET:, inside STASH:', () => {
      const board: Listing = { ...rootListing, path: 'NET:/b', crumbs: [{ label: 'NET:', path: 'NET:' }, { label: 'A500', path: 'NET:/b' }], entries: [],
        net: { browse: 'Transfer is not running' } as Listing['net'] };
      expect(tbody(render({ listing: board }))).toMatch(/^<tr\b[^>]*data-testid="pane-left-up-row"/);
      const folder: Listing = { ...stashListing, path: 'STASH:/f', crumbs: [{ label: 'STASH:', path: 'STASH:' }, { label: 'f', path: 'STASH:/f' }] };
      expect(upRow(render({ listing: folder }))).toBeDefined();
    });

    it('has no row while there is no listing to hold it: the crumbs from the path are the way up there', () => {
      const html = render({ listing: null, error: 'A500 did not answer',
        fallbackCrumbs: [{ label: 'NET:', path: 'NET:' }, { label: 'A500', path: 'NET:/b' }, { label: 'Work:', path: 'NET:/b/Work' }] });
      expect(upRow(html)).toBeUndefined();
      expect(tagOf(html, 'pane-left-crumb-1')).toMatch(/^<button\b/);
      expect(tagOf(html, 'pane-left-crumb-1')).toContain('max-lg:min-h-11');
    });
  });

  it('the left edge goes up one level, as in Directory Opus; at a root it is there but goes nowhere (backlog 2026-10-30)', () => {
    const edge = tagOf(render(), 'pane-left-edge')!;
    expect(edge).toBeDefined();
    // The Up one level row is the way for the keyboard and a screen reader; the edge is the mouse's shortcut.
    expect(attr(edge, 'aria-hidden')).toBe('true');
    expect(attr(edge, 'title')).toBe('Up one level');
    expect(attr(edge, 'data-up')).toBe('true');
    expect(attr(edge, 'class')).toMatch(/\bmax-lg:hidden\b/);   // a finger on a phone's edge is a scroll, not a click
    const root = tagOf(render({ listing: rootListing }), 'pane-left-edge')!;
    expect(attr(root, 'data-up')).toBe('false');
    expect(attr(root, 'title')).toBeUndefined();
    expect(tagOf(render({ side: 'right', active: false }), 'pane-right-edge')).toBeDefined();
  });

  it('the STASH:, LIBRARY: and NET: device chips, the one shown pressed, below lg only (increment 2 R1, Files 2 R12)', () => {
    const html = render();
    const devs = [...html.matchAll(/data-testid="pane-left-dev-([^"]+)"/g)].map((m) => m[1]);
    expect(devs).toEqual(['STASH', 'LIBRARY', 'NET', 'ROM', 'WIFIROM']);
    expect(tagOf(html, 'pane-left-dev-LIBRARY')).toMatch(/lg:hidden/);
    expect(attr(tagOf(html, 'pane-left-dev-LIBRARY')!, 'aria-pressed')).toBe('true');
    expect(attr(tagOf(html, 'pane-left-dev-STASH')!, 'aria-pressed')).toBe('false');
    const stash = render({ listing: stashListing });
    expect(attr(tagOf(stash, 'pane-left-dev-STASH')!, 'aria-pressed')).toBe('true');
    expect(attr(tagOf(stash, 'pane-left-dev-LIBRARY')!, 'aria-pressed')).toBe('false');
  });

  it('an archive row: a file to look at (size, glyph, weight) with an Open button (increment 2 ruling 7)', () => {
    const html = render({ listing: stashListing });
    const arc = rows(html).find((t) => attr(t, 'data-name') === 'SysInfo.lha')!;
    expect(attr(arc, 'data-kind')).toBe('archive');
    expect(html).toMatch(/>LHA<\/span><span class="truncate "[^>]*>SysInfo\.lha</);
    expect(html).toMatch(/>ZIP<\/span><span class="truncate "[^>]*>t\.zip</);
    expect(tagOf(html, 'pane-open-SysInfo.lha')).toMatch(/^<button\b/);
    expect(tagOf(html, 'pane-open-ReadMe')).toBeUndefined();
    expect(subLine(entry('SysInfo.lha', 'archive', { size: 55296 }))).toBe('54 KB · 2019-08-14');
  });

  it('a disk image in STASH: offers Add to library on its row, unless it is in the library already (increment 2 R8)', () => {
    const html = render({ listing: stashListing });
    expect(tagOf(html, 'pane-addlib-Game.adf')).toMatch(/^<button\b/);
    expect(tagOf(html, 'pane-addlib-Old.adf')).toBeUndefined();
    expect(tagOf(html, 'pane-addlib-ReadMe')).toBeUndefined();
    // Not inside a disk: a disk's ADF files are files on it, not images to add.
    const onDisk = render({ listing: { ...diskListing, entries: [entry('Game.adf', 'file')] } });
    expect(tagOf(onDisk, 'pane-addlib-Game.adf')).toBeUndefined();
  });

  it('the foot of a writable STASH: folder with nothing picked invites a drop (increment 2)', () => {
    expect(render({ listing: stashListing })).toMatch(/data-testid="pane-left-foot"[^>]*>(<[^>]*>)*3 files · 1 MB · Drop files here/);
    expect(render()).not.toContain('Drop files here');
    const inArchive = render({ listing: { ...stashListing, path: 'STASH:/t.zip', writable: false, readOnlyReason: 'archive' } });
    expect(inArchive).not.toContain('Drop files here');
  });

  it('a meta line, a loading line and an error line', () => {
    expect(tagOf(render(), 'pane-left-meta')).toBeDefined();
    expect(render({ listing: null, loading: true })).toContain('data-testid="pane-left-loading"');
    expect(render({ listing: null, error: 'That is no longer there.' })).toMatch(/role="alert"[^>]*>That is no longer there\./);
  });

  it('an entry a version added wears "new in vN", as on the Browse page (Task 9b)', () => {
    const html = render({ listing: { ...diskListing, entries: [entry('List', 'file', { addedIn: 3 }), entry('Assign', 'file')] } });
    const marks = [...html.matchAll(/data-testid="pane-new-([^"]+)"[^>]*>([^<]*)</g)].map((m) => [m[1], m[2]]);
    expect(marks).toEqual([['List', 'new in v3']]);
  });

  it('below lg: the size and date under the name, the other columns hidden (Task 10)', () => {
    expect(subLine(entry('List', 'file', { size: 5120 }))).toBe('5 KB · 2019-08-14');
    expect(subLine(entry('Tools', 'dir'))).toBe('2019-08-14');
    expect(subLine(entry('SysInfo', 'title', { date: null }))).toBe('');
    const html = render();
    const subs = [...html.matchAll(/data-testid="pane-row-sub"[^>]*>([^<]*)</g)].map((m) => m[1]);
    expect(subs).toEqual(['2019-08-14', '3 KB · 2019-08-14', '5 KB · 2019-08-14']);
    expect(tagOf(html, 'pane-row-sub')).toContain('lg:hidden');
    for (const k of ['size', 'protection', 'date']) expect(tagOf(html, `pane-left-sort-${k}`), k).toContain('max-lg:hidden');
    expect(tagOf(html, 'pane-left-sort-name')).not.toContain('max-lg:hidden');
    // A title has neither: no empty second line.
    expect(render({ listing: rootListing })).not.toContain('pane-row-sub');
  });

  it('below lg the controls a finger presses are 44 px (Task 10)', () => {
    const html = render();
    for (const id of ['pane-left-dev-STASH', 'pane-left-dev-LIBRARY', 'pane-left-crumb-0']) expect(tagOf(html, id), id).toContain('max-lg:min-h-11');
  });

  it('below lg one sort button says the order in force, even one no phone column shows (Task 10 fix)', () => {
    const btn = (sort: PaneProps['sort']) => render({ sort }).match(/data-testid="pane-left-sort-phone"[^>]*>(.*?)<\/button>/)![1].replace(/<[^>]+>/g, '');
    expect(btn({ key: 'name', dir: 'asc' })).toBe('Name▲');
    expect(btn({ key: 'date', dir: 'desc' })).toBe('Date▼');
    expect(btn({ key: 'size', dir: 'asc' })).toBe('Size▲');
    expect(tagOf(render(), 'pane-left-sort-phone')).toContain('lg:hidden');
  });

  it('NET: lists boards as BRD rows with their marks; NET:/<board> its queue, rows that do not drag (increment 3, Task 2)', () => {
    const boards: Listing = {
      path: 'NET:', crumbs: [{ label: 'NET:', path: 'NET:' }], writable: false, readOnlyReason: 'Open a board to send files to it', disk: null, meta: '1 board',
      entries: [entry('A500 bench', 'board', { path: 'NET:/b1', size: null, date: null, protection: null, marks: ['online', '2 waiting', 'key AB12'] })],
    };
    const html = render({ listing: boards });
    const r = rows(html);
    expect(r.map((t) => attr(t, 'data-kind'))).toEqual(['board']);
    expect(html).toMatch(/>BRD<\/span><span class="truncate font-semibold"[^>]*>A500 bench</);
    expect(html).toContain('>key AB12<');
    expect(attr(tagOf(html, 'pane-left-dev-NET')!, 'aria-pressed')).toBe('true');
    expect(html).not.toContain('Drop files');

    const queue: Listing = {
      path: 'NET:/b1/Queue', crumbs: [{ label: 'NET:', path: 'NET:' }, { label: 'A500 bench', path: 'NET:/b1' }, { label: 'Queue', path: 'NET:/b1/Queue' }], writable: true, readOnlyReason: null, disk: null,
      meta: '1 waiting · 0.0 of 16 MB', queue: { deviceId: 'b1', files: 1, bytes: 5 },
      // C17: two rows may share a name, and a name may hold a /.
      entries: [entry('Mods/a.mod', 'file', { path: 'NET:/b1/Queue/t1', marks: ['Waiting'] }), entry('Mods/a.mod', 'file', { path: 'NET:/b1/Queue/t2', marks: ['Delivered · saved as a_2.mod'] })],
    };
    const q = render({ listing: queue });
    expect(rows(q)).toHaveLength(2);
    for (const t of rows(q)) expect(attr(t, 'draggable')).toBe('false');
    expect(q).toContain('>Delivered · saved as a_2.mod<');
    expect(q).toMatch(/data-testid="pane-left-foot"[^>]*>(<[^>]*>)*1 waiting · 0\.0 of 16 MB · Drop files to send them/);
    // Elsewhere rows still drag.
    expect(attr(rows(render({ listing: stashListing }))[0], 'draggable')).toBe('true');
  });
});

describe('the filter and Show .info (increment 4)', () => {
  it('draws only the rows the filter keeps and says N of M in the foot', () => {
    const h = render({ view: { filter: 'ass', hideInfo: false } });
    expect(h).toContain('data-name="Assign"');
    expect(h).not.toContain('data-name="List"');
    expect(tagOf(h, 'pane-left-filter')).toMatch(/value="ass"/);
    expect(h).toMatch(/data-testid="pane-left-foot"[^>]*>1 of 3 shown</);
  });
  it('says when nothing matches', () => {
    const h = render({ view: { filter: 'zzz', hideInfo: false } });
    expect(h).toContain('No names match “zzz”.');
    expect(h).toContain('data-testid="pane-left-no-match"');
  });
  it('says when only .info files are hidden', () => {
    const only = { ...diskListing, entries: [entry('Disk.info', 'file')] };
    expect(render({ listing: only, view: { filter: '', hideInfo: true } })).toContain('Only .info files here — turn on Show .info to see them.');
  });
  it('has the Show .info switch only where files live, with its state in words', () => {
    const on = render({ listing: { ...diskListing, disk: { diskId: 'd' } as Listing['disk'] } });
    expect(on).toContain('data-testid="pane-left-show-info"');
    expect(tagOf(on, 'pane-left-show-info')).toMatch(/aria-checked="true"/);
    expect(on).toContain('Shown');
    const off = render({ listing: stashListing, view: { filter: '', hideInfo: true } });
    expect(tagOf(off, 'pane-left-show-info')).toMatch(/aria-checked="false"/);
    expect(off).toContain('Hidden');
    expect(render({ listing: rootListing })).not.toContain('data-testid="pane-left-show-info"');
    expect(render({ listing: rootListing })).toContain('data-testid="pane-left-filter"');
  });
  it('hides .info rows and counts them', () => {
    const withInfo = { ...diskListing, entries: [...diskListing.entries, entry('Assign.info', 'file')] };
    const h = render({ listing: withInfo, view: { filter: '', hideInfo: true } });
    expect(h).not.toContain('data-name="Assign.info"');
    expect(h).toMatch(/3 of 4 shown · 1 \.info file hidden/);
  });
  it('the foot does not blame Show .info for files the filter already hides', () => {
    const withInfo = { ...diskListing, entries: [...diskListing.entries, entry('Assign.info', 'file'), entry('Zed.info', 'file')] };
    const h = render({ listing: withInfo, view: { filter: 'ass', hideInfo: true } });
    expect(h).toMatch(/1 of 5 shown · 1 \.info file hidden/);
  });
  it('the title bar: dark for the source, the soft tint for the destination, the ? in it (Files 2 §2.2, R11)', () => {
    const src = tagOf(render({ active: true }), 'pane-left-title')!;
    expect(attr(src, 'data-role')).toBe('source');
    expect(src).toContain('background:var(--ink)');
    const dst = tagOf(render({ active: false }), 'pane-left-title')!;
    expect(attr(dst, 'data-role')).toBe('destination');
    expect(dst).toContain('background:var(--viewing-bg)');
    const html = render();
    expect(html.indexOf('data-testid="pane-left-title"')).toBeLessThan(html.indexOf('data-testid="help-tip-files"'));
    expect(html.indexOf('data-testid="help-tip-files"')).toBeLessThan(html.indexOf('data-testid="pane-left-filter"'));
  });
  it('the ? on the dark source bar uses the on-ink look; on the destination the usual one (Task 8 review)', () => {
    expect(tagOf(render({ active: true }), 'help-tip-files')).toContain('hover:bg-(--on-ink-fill)');
    expect(tagOf(render({ active: false }), 'help-tip-files')).toContain('hover:bg-(--ink)');
  });
  it('the ? names the device: stash-net in STASH:, files in a disk', () => {
    expect(render({ listing: stashListing, help: 'stash-net' })).toContain('data-testid="help-tip-stash-net"');
    expect(render({ help: 'files' })).toContain('data-testid="help-tip-files"');
  });
});

describe('NET: volumes in the pane (spec 2026-10-30 §5)', () => {
  const net = { board: 'b', boardName: 'A500', volume: 'Work', amigaPath: 'Work:Programs', readAt: 1, cut: false, browse: null };
  const volume: Listing = {
    path: 'NET:/b/Work/Programs', crumbs: [{ label: 'NET:', path: 'NET:' }, { label: 'A500', path: 'NET:/b' }, { label: 'Work:', path: 'NET:/b/Work' },
      { label: 'Programs', path: 'NET:/b/Work/Programs' }],
    entries: [entry('a.lha', 'file', { path: 'NET:/b/Work/Programs/a.lha' })], writable: false, readOnlyReason: 'Read-only for now', disk: null,
    meta: '41.0 MB free', net,
  };
  const boardRoot: Listing = {
    path: 'NET:/b', crumbs: [{ label: 'NET:', path: 'NET:' }, { label: 'A500', path: 'NET:/b' }],
    entries: [entry('Queue', 'dir', { path: 'NET:/b/Queue' })], writable: false, readOnlyReason: 'Open a volume or Queue', disk: null,
    meta: 'Tick Read in Transfer on A500, and trust this board there (a Transfer before 2.15 trusts one board only)', net: { ...net, volume: null, amigaPath: null, readAt: null, browse: 'Tick Read in Transfer on A500, and trust this board there (a Transfer before 2.15 trusts one board only)' },
  };
  it('a volume\'s title bar names the board and the Amiga path; its rows drag; its read-only line says so', () => {
    const html = render({ listing: volume });
    expect(html).toContain('data-testid="pane-left-net-title"');
    expect(html).toContain('A500 · Work:Programs');
    expect(html).not.toContain('data-testid="pane-left-crumb-0"');
    expect(html).toMatch(/data-testid="pane-row"[^>]*draggable="true"/);
    expect(html).toContain('Read-only for now.');
    // The server's HTML says no age: the clock starts once mounted.
    expect(html).not.toContain('pane-left-read-ago');
  });
  it('a pending listing is a quiet status line over the old rows, dimmed; never an alert', () => {
    const html = render({ listing: volume, loading: true, pending: 'Reading Work:Programs from A500…' });
    expect(html).toMatch(/<p role="status" data-testid="pane-pending"[^>]*>Reading Work:Programs from A500…<\/p>/);
    expect(html).not.toContain('role="alert"');
    expect(html).toContain('opacity-50');
    expect(html).toContain('data-name="a.lha"');
    // With nothing to show yet, the label stands in for "Loading…".
    const first = render({ listing: null, loading: true, pending: 'Reading volumes from A500…' });
    expect(first).toContain('Reading volumes from A500…');
    expect(first).not.toContain('Loading…');
  });
  it('a board whose volumes cannot be read says why in one row above Queue', () => {
    const html = render({ listing: boardRoot });
    expect(html).toMatch(/data-testid="net-browse-reason".*Tick Read in Transfer on A500[^]*data-name="Queue"/);
  });
  it('a cut listing ends with a row saying so', () => {
    expect(render({ listing: { ...volume, net: { ...net, cut: true } } })).toMatch(/data-name="a.lha"[^]*data-testid="net-cut"[^]*Only the first 1000 entries are shown/);
    expect(render({ listing: volume })).not.toContain('net-cut');
  });
});

describe('a title\'s disk rows read as disk images (ruling 2026-11-15)', () => {
  const titleListing: Listing = {
    path: 'LIBRARY:/g', crumbs: [{ label: 'LIBRARY:', path: 'LIBRARY:' }, { label: 'Mouseski Keyboard', path: 'LIBRARY:/g' }],
    entries: [
      entry('Disk 1', 'disk', { path: 'LIBRARY:/g/d1', size: 901_120, date: null, protection: null, imageFormat: 'adf' }),
      entry('Disk 2', 'disk', { path: 'LIBRARY:/g/d2', size: 2_097_664, date: null, protection: null, imageFormat: 'hfe' }),
    ],
    writable: false, readOnlyReason: null, disk: null, meta: '2 disks', library: { level: 'title', collectionId: null },
  };
  it('the disk sign, not a DSK chip; the label, then the format, and below lg the size: "Disk 1 · ADF, 880 KB"', () => {
    const html = render({ listing: titleListing });
    expect(html).not.toContain('>DSK<');
    expect(html).toMatch(/data-name="Disk 1"[^]*<svg[^]*>Disk 1<\/span><span[^>]*data-testid="pane-disk-image"[^>]*>· ADF<span class="lg:hidden">, 880 KB<\/span>/);
    expect(html).toMatch(/data-name="Disk 2"[^]*>· HFE<span class="lg:hidden">, 2.0 MB<\/span>/);
  });
  it('a screen reader hears "disk image Disk 1, ADF, 880 KB" once: the drawn words are hidden from it', () => {
    const html = render({ listing: titleListing });
    expect(html).toContain('<span data-testid="pane-disk-spoken" class="sr-only">disk image Disk 1, ADF, 880 KB</span>');
    expect(html).toMatch(/<span aria-hidden="true" class="truncate font-semibold"[^>]*>Disk 1<\/span>/);
  });
  it('from lg the Size column says the size the name leaves out: 880 KB, 2.0 MB', () => {
    const html = render({ listing: titleListing });
    expect(html).toMatch(/data-name="Disk 1"[^]*?max-lg:hidden"[^>]*>880 KB<\/td>/);
    expect(html).toMatch(/data-name="Disk 2"[^]*?max-lg:hidden"[^>]*>2.0 MB<\/td>/);
  });
  it('the label, the row\'s name and its checkbox stay the disk\'s own', () => {
    const html = render({ listing: titleListing });
    expect(html).toContain('aria-label="Select Disk 1"');
    expect(rows(html).map((r) => attr(r, 'data-name'))).toEqual(['Disk 1', 'Disk 2']);
    expect(rows(html).map((r) => attr(r, 'data-kind'))).toEqual(['disk', 'disk']);
  });
});

describe('ROM: and WIFIROM: rows (rom boards)', () => {
  const rom = (name: string, o: Partial<FsEntry> = {}) => entry(name, 'rom', { path: `ROM:/${name}`, size: 524288, protection: null, ...o });
  const romListing: Listing = {
    path: 'ROM:', crumbs: [{ label: 'ROM:', path: 'ROM:' }], writable: true, readOnlyReason: null, disk: null, meta: '1 ROM',
    entries: [rom('Kick31', { rom: { ver: 40, rev: 63, bus: 16, known: true, onBoards: ['wifirom'] } })],
  };
  it('ROM: shows Version and Bus in place of Protection, the size, and which boards hold it', () => {
    const html = render({ listing: romListing });
    expect(html).toContain('data-testid="pane-left-col-version"');
    expect(html).toContain('data-testid="pane-left-col-bus"');
    expect(html).not.toContain('data-testid="pane-left-sort-protection"');
    expect(html).toMatch(/data-testid="pane-rom-version"[^>]*>40\.63</);
    expect(html).toMatch(/data-testid="pane-rom-bus"[^>]*>16-bit</);
    expect(html).toContain('on wifirom');
    expect(subLine(romListing.entries[0])).toBe('512 KB · 40.63 · 16-bit · 2019-08-14');
  });
  it('a board: ★ the default, running as a tag, greyed rows when the board cannot take jobs', () => {
    const board: Listing = {
      path: 'WIFIROM:/b1', crumbs: [], writable: true, readOnlyReason: null, disk: null, meta: '2 ROMs',
      entries: [
        rom('Z', { path: 'WIFIROM:/b1/aaaaaaaa-524288', marks: ['running', 'default'], rom: { ver: 40, rev: 63, bus: 16, running: true, isDefault: true, known: true, menu: 1 } }),
        rom('B', { path: 'WIFIROM:/b1/bbbbbbbb-524288', rom: { ver: 47, rev: 102, bus: 16, known: false, menu: 2 } }),
      ],
    };
    const html = render({ listing: board });
    // Menu order, not the Name sort, with the menu place shown.
    expect(rows(html).map((r) => /data-name="([^"]+)"/.exec(r)![1])).toEqual(['Z', 'B']);
    expect(html).toMatch(/data-testid="pane-rom-menu"[^>]*>1</);
    expect(html).toContain('data-testid="pane-rom-default"');
    expect(html).toContain('data-testid="pane-rom-running"');
    expect(html).not.toMatch(/data-testid="pane-mark"[^>]*>(running|default)</);
    expect(html).not.toContain('data-greyed');
    const off = render({ listing: { ...board, writable: false, readOnlyReason: 'Board is offline' } });
    expect(rows(off).every((r) => r.includes('data-greyed="true"'))).toBe(true);
  });
  it('a board row on WIFIROM: says why it is greyed', () => {
    const boards: Listing = {
      path: 'WIFIROM:', crumbs: [], writable: false, readOnlyReason: 'pick a board', disk: null, meta: '1 board',
      entries: [entry('wifirom', 'romboard', { path: 'WIFIROM:/b1', size: null, protection: null, marks: ['amiga-off'] })],
    };
    const html = render({ listing: boards });
    expect(rows(html)[0]).toContain('data-greyed="true"');
    expect(html).toContain('Amiga is off');
    // the other marks in the job refusals' words
    const marks = (m: string) => render({ listing: { ...boards, entries: [{ ...boards.entries[0], marks: [m] }] } });
    expect(marks('adapter-error')).toContain('An adapter isn&#x27;t answering properly');
    expect(marks('no-report')).toContain('The board hasn&#x27;t reported its ROMs yet');
  });
});

describe('Pane: Boot once on a ROM: row (rom boards)', () => {
  const kick = (o: Partial<FsEntry> = {}): FsEntry => ({
    name: 'Kick 3.2', kind: 'rom', path: 'ROM:/r1', size: 524288, date: null, protection: null, comment: null, marks: [],
    rom: { ver: 47, rev: 111, bus: 16, known: true, crc: 'aaaaaaaa', bootOn: [{ id: 'b1', name: 'A500' }, { id: 'b2', name: 'A600' }] }, ...o,
  });
  const romL = (entries: FsEntry[]): Listing => ({
    path: 'ROM:', crumbs: [{ label: 'ROM:', path: 'ROM:' }], entries, writable: true, readOnlyReason: null, disk: null, meta: '1 ROM',
  });
  const boots = (html: string) => [...html.matchAll(/<button\b[^>]*data-testid="pane-rom-boot"[^>]*>([^<]*)<\/button>/g)].map((m) => m[1]);
  it('one button per board it can boot on', () => {
    expect(boots(render({ listing: romL([kick()]) }))).toEqual(['Boot once on A500', 'Boot once on A600']);
  });
  it('hides only the board whose Boot once is on its way, and says how it goes', () => {
    const html = render({ listing: romL([kick({ romBooting: ['b1'], romJob: { id: 'j1', state: 'booting', words: 'Booting Kick 3.2 once…', placeholder: false } })]) });
    expect(boots(html)).toEqual(['Boot once on A600']);
    expect(html).toContain('Booting Kick 3.2 once…');
  });
  it('no buttons when no board fits', () => {
    expect(boots(render({ listing: romL([kick({ rom: { ver: 47, rev: 111, bus: 32, known: true, crc: 'aaaaaaaa', bootOn: [] } })]) }))).toEqual([]);
  });  it('a ROM whose machine is not set: Machine: not set, nothing chosen, Set disabled, the name\'s hint as words; its bus column says not set', () => {
    const unset = (bus: 16 | 32, name = 'Kick 3.2') => kick({ name, rom: { ver: 47, rev: 111, bus, busConfirmed: false, known: true, crc: 'aaaaaaaa', bootOn: [] } });
    const html = render({ listing: romL([unset(16, 'Kickstart 3.1 (A4000)')]) });
    expect(html).toContain('data-testid="pane-rom-bus-set"');
    expect(html).toContain('Machine: not set');
    expect(html).toMatch(/<option value="" selected="">Choose…<\/option>/);
    expect(html).toContain('<option value="16">16-bit (A500/A600/A2000/A1000/CDTV)</option>');
    expect(html).toContain('<option value="32">32-bit (A1200/A3000/A4000/CD32)</option>');
    expect(html).toMatch(/<button[^>]*data-testid="pane-rom-bus-confirm" disabled=""[^>]*>Set<\/button>/);
    expect(html).toMatch(/data-testid="pane-rom-bus-hint"[^>]*>looks like: 32-bit \(A4000\)</);
    expect(html).toMatch(/data-testid="pane-rom-bus"[^>]*>not set</);
    // The stored guess (32) is never preselected, and a name that says nothing shows no hint.
    const plain = render({ listing: romL([unset(32)]) });
    expect(plain).toMatch(/<option value="" selected="">/);
    expect(plain).not.toContain('pane-rom-bus-hint');
    expect(subLine(unset(16))).toContain('not set');
  });
  it('a confirmed ROM shows its bus and no control', () => {
    const html = render({ listing: romL([kick({ rom: { ver: 47, rev: 111, bus: 16, busConfirmed: true, known: true, crc: 'aaaaaaaa', bootOn: [] } })]) });
    expect(html).not.toContain('pane-rom-bus-set');
    expect(html).toMatch(/data-testid="pane-rom-bus"[^>]*>16-bit</);
  });
});
