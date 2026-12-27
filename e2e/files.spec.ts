import { test, expect, type Locator, type Page } from '@playwright/test';
import { createHash, randomUUID } from 'node:crypto';
import { eq } from 'drizzle-orm';
import { getDb } from '@/db';
import { disks } from '@/db/schema/catalog';
import { devices } from '@/db/schema/devices';
import { formatVolume } from '@/lib/adffs/format';
import { applyBatch, type BatchOp } from '@/lib/adffs/write';
import { readVolume, type AdfEntry } from '@/lib/adffs';
import { diskStore } from '@/lib/storage';
import { signUpFresh, runTag } from './helpers';
import { addDisk, cleanupSeeded, pairDevice, seedDisk } from './device-helpers';

/**
 * Files increment 1, Task 11: the two-pane manager end to end at the desktop width -- copy, clash, move by drag,
 * delete, sort, protect, the keys, a disk in a drive, the old address, and Info. Every write is checked on the stored
 * bytes as well as on the pane.
 *
 * Covered elsewhere and not repeated here: Files… from the title page, the strip and the redirect of the versionless
 * Browse address (files-strip.spec.ts); Undo, the TOSEC confirm, the own-copy notice, "new in vN" and the drop review
 * (files-parity.spec.ts); the phone layout (files.mobile.spec.ts).
 */

test.afterAll(cleanupSeeded);

const enc = (s: string) => new TextEncoder().encode(s);

/** ReadMe, the folder S, and C/Assign: the shape sharing.spec.ts's adfWithFiles uses, plus a folder with a file in it. */
const STANDARD: BatchOp[] = [
  { op: 'add', parentPath: '', name: 'ReadMe', bytes: enc('hello\n') },
  { op: 'mkdir', parentPath: '', name: 'S' },
  { op: 'mkdir', parentPath: '', name: 'C' },
  { op: 'add', parentPath: 'C', name: 'Assign', bytes: enc('assign stub') },
];

/** A real FFS disk built from `ops`, stored, and seeded as a one-disk title of this org. */
async function seedTitle(orgId: string, title: string, ops: BatchOp[] = STANDARD, density: 'dd' | 'hd' = 'dd') {
  const r = applyBatch(ops)(formatVolume({ filesystem: 'FFS', volumeName: title.slice(0, 24), density }));
  if (!r.ok) throw new Error(r.reason);
  const sha256 = createHash('sha256').update(r.adf).digest('hex');
  await diskStore.put(sha256, r.adf);
  const seeded = await seedDisk(orgId, { title, diskNo: 1, sha256, sizeBytes: r.adf.length, writeProtected: false });
  return { ...seeded, sha256, path: `LIBRARY:/${seeded.gameId}/${seeded.diskId}` };
}

async function openFiles(page: Page, left: string, right: string, active: 'left' | 'right') {
  await page.goto(`/files?${new URLSearchParams({ left, right, active })}`);
  // Hydrated, so clicks, keys and drags reach React's handlers.
  await page.waitForFunction(() => {
    const el = document.querySelector('[data-testid="files-manager"]');
    return !!el && Object.keys(el).some((k) => k.startsWith('__reactProps$'));
  });
}

const row = (page: Page, side: 'left' | 'right', name: string) =>
  page.getByTestId(`pane-${side}`).locator(`[data-testid="pane-row"][data-name="${name}"]`);
const rowNames = (page: Page, side: 'left' | 'right') =>
  page.getByTestId(`pane-${side}`).getByTestId('pane-row').evaluateAll((rs) => rs.map((r) => r.getAttribute('data-name')));
const toast = (page: Page, text: RegExp | string) => page.locator('[data-sonner-toast]').filter({ hasText: text });

/**
 * A real HTML5 drag with the mouse. Shift is pressed once the drag is under way, as a person holds it to make the drop
 * a move: in Chromium a mousedown with Shift already held never starts a drag of a draggable row (measured here).
 */
async function dragRows(page: Page, source: Locator, target: Locator, { shift = false } = {}) {
  // The drop zone sits above the panes (increment 2): the manager's top goes to the top of the window, so a pane's
  // rows and its foot are on screen together for the mouse.
  await page.getByTestId('files-manager').evaluate((el) => el.scrollIntoView({ block: 'start' }));
  const s = (await source.boundingBox())!;
  const t = (await target.boundingBox())!;
  await page.mouse.move(s.x + 40, s.y + s.height / 2);
  await page.mouse.down();
  await page.mouse.move(s.x + 60, s.y + s.height / 2, { steps: 4 });
  if (shift) await page.keyboard.down('Shift');
  await page.mouse.move(t.x + 40, t.y + t.height / 2, { steps: 8 });
  await page.mouse.up();
  if (shift) await page.keyboard.up('Shift');
}

async function stored(diskId: string) {
  const [d] = await getDb().select({ sha256: disks.sha256 }).from(disks).where(eq(disks.id, diskId));
  const vol = readVolume(await diskStore.read(d.sha256));
  if (!vol.ok) throw new Error('no volume');
  return { sha256: d.sha256, root: vol.root };
}

function at(list: AdfEntry[], path: string): AdfEntry | null {
  const [head, ...rest] = path.split('/');
  const e = list.find((x) => x.name === head) ?? null;
  return e && rest.length ? at(e.children, rest.join('/')) : e;
}

test('a title\'s disk rows say the image: an HD ADF is 1.76 MB, an HFE says HFE (ruling 2026-11-15)', async ({ page }) => {
  const { orgId } = await signUpFresh(page);
  const tag = runTag();
  const hd = await seedTitle(orgId, `RowsHD-${tag}`, STANDARD, 'hd');
  const hfe = await seedDisk(orgId, { title: `RowsHFE-${tag}`, diskNo: 1, sha256: createHash('sha256').update(`hfe-${tag}-${randomUUID()}`).digest('hex'),
    sizeBytes: 2_097_664, imageFormat: 'hfe' });
  // A second disk each: a title with one disk opens straight into it (ruling 2026-11-16), so only a set lists its rows.
  for (const g of [hd.gameId, hfe.gameId]) {
    await addDisk(orgId, g, { diskNo: 2, sha256: createHash('sha256').update(`two-${tag}-${randomUUID()}`).digest('hex'), label: 'Disk 2' });
  }
  await openFiles(page, `LIBRARY:/${hd.gameId}`, `LIBRARY:/${hfe.gameId}`, 'left');
  await expect(page.getByTestId('pane-left').getByTestId('pane-row')).toHaveCount(2);
  // The first disk (seedDisk labels it "<title> (Disk 1)"), not the added "Disk 2".
  const only = (side: 'left' | 'right') => page.getByTestId(`pane-${side}`).locator('[data-testid="pane-row"][data-kind="disk"]:not([data-name="Disk 2"])');
  await expect(only('left')).toHaveCount(1);
  await expect(only('left').getByTestId('pane-disk-image')).toHaveText('· ADF', { useInnerText: true });
  await expect(only('left').locator('td').nth(2)).toHaveText('1.76 MB');
  await expect(only('left').getByTestId('pane-disk-spoken')).toHaveText(/^disk image .+, ADF, 1\.76 MB$/);
  await expect(only('right').getByTestId('pane-disk-image')).toHaveText('· HFE', { useInnerText: true });
  await expect(only('right').locator('td').nth(2)).toHaveText('2.0 MB');
  await expect(only('right').getByTestId('pane-disk-spoken')).toHaveText(/^disk image .+, HFE, 2\.0 MB$/);
});

test('a title with one disk opens straight into its files; Up and Back pass over it; a set still lists its disks (ruling 2026-11-16)', async ({ page }) => {
  const { orgId } = await signUpFresh(page);
  const tag = runTag();
  const one = await seedTitle(orgId, `One-${tag}`);
  const set = await seedTitle(orgId, `Set-${tag}`);
  await addDisk(orgId, set.gameId, { diskNo: 2, sha256: createHash('sha256').update(`set2-${tag}-${randomUUID()}`).digest('hex'), label: 'Disk 2' });
  await openFiles(page, 'LIBRARY:', 'STASH:', 'left');

  // One double-click on the title: the disk's files, the crumbs still Title / Disk, the address the disk's.
  await row(page, 'left', `One-${tag}`).dblclick();
  await expect(row(page, 'left', 'ReadMe')).toHaveCount(1);
  await expect.poll(() => placeOf(page, 'left')).toBe(one.path);
  await expect(page.getByTestId('pane-left-crumb-1')).toHaveText(`One-${tag}`);
  await expect(page.getByTestId('pane-left-crumb-2')).toHaveAttribute('data-kind', 'disk');
  await expect(page.getByTestId('disk-strip-left')).toBeVisible();
  // Back returns to where the title was opened from, not to a one-row title.
  await page.goBack();
  await expect.poll(() => placeOf(page, 'left')).toBe('LIBRARY:');
  await expect(row(page, 'left', `One-${tag}`)).toHaveCount(1);
  await page.goForward();
  await expect(row(page, 'left', 'ReadMe')).toHaveCount(1);
  // Up one level and Parent from the disk's root go to LIBRARY:.
  await upButton(page, 'left').click();
  await expect.poll(() => placeOf(page, 'left')).toBe('LIBRARY:');
  await row(page, 'left', `One-${tag}`).dblclick();
  await expect(row(page, 'left', 'ReadMe')).toHaveCount(1);
  await page.getByTestId('files-parent').click();
  await expect.poll(() => placeOf(page, 'left')).toBe('LIBRARY:');

  // A title with two disks still lists them.
  await row(page, 'left', `Set-${tag}`).dblclick();
  await expect(page.getByTestId('pane-left').locator('[data-testid="pane-row"][data-kind="disk"]')).toHaveCount(2);
  await expect.poll(() => placeOf(page, 'left')).toBe(`LIBRARY:/${set.gameId}`);

  // An address naming the one-disk title opens at its disk, and says so.
  await openFiles(page, `LIBRARY:/${one.gameId}`, 'STASH:', 'left');
  await expect(row(page, 'left', 'ReadMe')).toHaveCount(1);
  await expect.poll(() => placeOf(page, 'left')).toBe(one.path);
});

test('copy a file between disks makes one version', async ({ page }) => {
  const { orgId } = await signUpFresh(page);
  const tag = runTag();
  const a = await seedTitle(orgId, `CopyA-${tag}`);
  const b = await seedTitle(orgId, `CopyB-${tag}`, []);
  await openFiles(page, 'LIBRARY:', a.path, 'right');

  // The left pane walks from LIBRARY: into disk B by one double-click: B has one disk, so its title opens straight into
  // it (ruling 2026-11-16), the address naming the disk.
  await row(page, 'left', `CopyB-${tag}`).dblclick();
  await expect(page.getByTestId('disk-strip-left')).toBeVisible();
  await expect.poll(() => new URL(page.url()).searchParams.get('left')).toBe(b.path);
  await expect(page.getByTestId('pane-left-crumb-1')).toHaveText(`CopyB-${tag}`);
  // The crumb that is the disk image reads as a disk, not a folder (tester report 2026-11-15): a disk glyph, and its
  // name says "disk"; the title crumb above it is not marked.
  const diskCrumb = page.getByTestId('pane-left-crumb-2');
  await expect(diskCrumb).toHaveAttribute('data-kind', 'disk');
  await expect(diskCrumb).toHaveAccessibleName(/^disk .*Disk 1/);
  await expect(page.getByTestId('pane-left-crumb-2-disk')).toBeVisible();
  await expect(page.getByTestId('pane-left-crumb-1')).not.toHaveAttribute('data-kind', 'disk');
  // The phone's Add files to <disk> is not drawn from lg: here a drop from the computer adds files, as before.
  for (const s of ['left', 'right']) await expect(page.getByTestId(`pane-${s}-add-files`)).toBeHidden();

  await row(page, 'right', 'ReadMe').click();
  await expect(row(page, 'right', 'ReadMe')).toHaveAttribute('aria-selected', 'true');
  await expect(page.getByTestId('pane-right-foot')).toHaveText('1 of 3 selected · 6 B');
  const copy = page.getByTestId('files-copy');
  await expect(copy).toHaveText('Copy');
  await expect(page.getByTestId('pane-right-title')).toHaveAttribute('data-role', 'source');
  await copy.click();
  await expect(toast(page, /^Copied 1 item to .*Disk 1.* — saved as version 1\./)).toBeVisible({ timeout: 15_000 });
  await expect(row(page, 'left', 'ReadMe')).toHaveCount(1);
  await expect(page.getByTestId('disk-strip-left').getByTestId('disk-strip-history-toggle')).toHaveText('History · v1 ▾');
  // The source is untouched: no version, same bytes.
  await expect(page.getByTestId('disk-strip-right').getByTestId('disk-strip-history-toggle')).toHaveText('History ▾');
  expect((await stored(a.diskId)).sha256).toBe(a.sha256);
  expect((await stored(b.diskId)).root.map((e) => e.name)).toEqual(['ReadMe']);
});

test('clash asks; Keep both adds ReadMe_1', async ({ page }) => {
  const { orgId } = await signUpFresh(page);
  const tag = runTag();
  const a = await seedTitle(orgId, `ClashA-${tag}`);
  const b = await seedTitle(orgId, `ClashB-${tag}`, [{ op: 'add', parentPath: '', name: 'ReadMe', bytes: enc('B was here\n') }]);
  await openFiles(page, b.path, a.path, 'right');

  await row(page, 'right', 'ReadMe').click();
  await page.getByTestId('files-copy').click();
  const dialog = page.getByTestId('files-clash-dialog');
  await expect(dialog.getByTestId('files-clash-text')).toContainText('ReadMe');
  expect((await stored(b.diskId)).sha256).toBe(b.sha256);   // asked first: nothing written yet
  await dialog.getByTestId('files-clash-keep-both').click();
  await expect(dialog).toHaveCount(0);
  await expect(toast(page, /^Copied 1 item to .* — saved as version 1\./)).toBeVisible({ timeout: 15_000 });
  await expect(row(page, 'left', 'ReadMe_1')).toHaveCount(1);
  await expect(row(page, 'left', 'ReadMe')).toHaveCount(1);
  expect((await stored(b.diskId)).root.map((e) => e.name).sort()).toEqual(['ReadMe', 'ReadMe_1']);
});

test('move a folder between disks', async ({ page }) => {
  const { orgId } = await signUpFresh(page);
  const tag = runTag();
  const a = await seedTitle(orgId, `MoveA-${tag}`);
  const b = await seedTitle(orgId, `MoveB-${tag}`, []);
  await openFiles(page, b.path, a.path, 'right');

  // Shift-drag C (with C/Assign inside) from disk A's pane onto disk B's: a move. Dropped on the foot, not a row.
  await dragRows(page, row(page, 'right', 'C'), page.getByTestId('pane-left-foot'), { shift: true });
  await expect(toast(page, /^Moved 1 item to .* — saved as version 1\./)).toBeVisible({ timeout: 15_000 });
  await expect(row(page, 'right', 'C')).toHaveCount(0);
  await expect(row(page, 'left', 'C')).toHaveCount(1);

  const from = await stored(a.diskId);
  const to = await stored(b.diskId);
  expect(at(from.root, 'C')).toBeNull();
  expect(at(to.root, 'C')?.kind).toBe('dir');
  expect(at(to.root, 'C/Assign')?.kind).toBe('file');
});

test('delete asks first', async ({ page }) => {
  const { orgId } = await signUpFresh(page);
  const a = await seedTitle(orgId, `Del-${runTag()}`);
  await openFiles(page, 'STASH:', a.path, 'right');

  await row(page, 'right', 'ReadMe').click();
  await page.keyboard.press('Delete');
  const dialog = page.getByTestId('files-delete-dialog');
  await expect(dialog.getByTestId('files-delete-text')).toContainText('ReadMe');
  expect((await stored(a.diskId)).sha256).toBe(a.sha256);   // nothing gone until confirmed
  await dialog.getByTestId('files-delete-confirm').click();
  await expect(row(page, 'right', 'ReadMe')).toHaveCount(0, { timeout: 15_000 });
  await expect(toast(page, /^Deleted 1 item from .* — saved as version 1\./)).toBeVisible();
  expect(at((await stored(a.diskId)).root, 'ReadMe')).toBeNull();
});

test("Select all in a pane's header picks every shown row, none, or is indeterminate (Task 8)", async ({ page }) => {
  const { orgId } = await signUpFresh(page);
  const tag = runTag();
  const a = await seedTitle(orgId, `PickAll-${tag}`);
  const empty = await seedTitle(orgId, `PickNone-${tag}`, []);
  await openFiles(page, 'STASH:', a.path, 'right');
  const all = page.getByTestId('pane-right-pick-all');
  const foot = page.getByTestId('pane-right-foot');
  const boxes = page.getByTestId('pane-right').getByTestId('pane-row').getByRole('checkbox');
  await expect(boxes).toHaveCount(3);

  await all.check();
  await expect(foot).toHaveText('3 of 3 selected · 6 B');
  for (const b of await boxes.all()) await expect(b).toBeChecked();
  await all.uncheck();
  await expect(page.getByTestId('pane-right').locator('[data-testid="pane-row"][aria-selected="true"]')).toHaveCount(0);

  // One row picked: mixed, not checked; a click picks all.
  await row(page, 'right', 'ReadMe').getByRole('checkbox').check();
  await expect(all).not.toBeChecked();
  expect(await all.evaluate((el: HTMLInputElement) => el.indeterminate)).toBe(true);
  await all.click();
  await expect(foot).toHaveText('3 of 3 selected · 6 B');
  await expect(all).toBeChecked();
  expect(await all.evaluate((el: HTMLInputElement) => el.indeterminate)).toBe(false);
  await all.uncheck();

  // Only the rows the name filter shows.
  await page.getByTestId('pane-right-filter').fill('Read');
  await expect.poll(() => rowNames(page, 'right')).toEqual(['ReadMe']);
  await all.check();
  await expect(foot).toContainText('1 of 1 selected');

  // A pane with no rows has no box.
  await openFiles(page, 'STASH:', empty.path, 'right');
  await expect(page.getByTestId('pane-right').getByTestId('pane-row')).toHaveCount(0);
  await expect(page.getByTestId('pane-right-pick-all')).toHaveCount(0);
});

test('sort headers flip asc/desc and are remembered', async ({ page }) => {
  const { orgId } = await signUpFresh(page);
  const a = await seedTitle(orgId, `Sort-${runTag()}`, [
    ...STANDARD, { op: 'add', parentPath: '', name: 'Notes', bytes: enc('a longer file than the ReadMe\n') },
  ]);
  await openFiles(page, 'STASH:', a.path, 'right');
  const size = page.getByTestId('pane-right-sort-size');
  await expect(page.getByTestId('pane-right-sort-name')).toHaveAttribute('aria-sort', 'ascending');
  await expect.poll(() => rowNames(page, 'right')).toEqual(['C', 'S', 'Notes', 'ReadMe']);

  // Size starts biggest first, then flips; folders stay on top either way.
  await size.getByRole('button').click();
  await expect(size).toHaveAttribute('aria-sort', 'descending');
  await expect(page.getByTestId('pane-right-sort-name')).toHaveAttribute('aria-sort', 'none');
  await expect.poll(() => rowNames(page, 'right')).toEqual(['C', 'S', 'Notes', 'ReadMe']);
  await size.getByRole('button').click();
  await expect(size).toHaveAttribute('aria-sort', 'ascending');
  await expect.poll(() => rowNames(page, 'right')).toEqual(['C', 'S', 'ReadMe', 'Notes']);
  await size.getByRole('button').click();
  await expect(size).toHaveAttribute('aria-sort', 'descending');
  await expect.poll(async () => (await (await page.request.get('/api/me/prefs')).json()).files.sort.library)
    .toEqual({ key: 'size', dir: 'desc' });

  await page.reload();
  await expect(page.getByTestId('pane-right-sort-size')).toHaveAttribute('aria-sort', 'descending');
  await expect.poll(() => rowNames(page, 'right')).toEqual(['C', 'S', 'Notes', 'ReadMe']);
});

test('Protect two files', async ({ page }) => {
  const { orgId } = await signUpFresh(page);
  const a = await seedTitle(orgId, `Prot-${runTag()}`, [
    ...STANDARD, { op: 'add', parentPath: '', name: 'Notes', bytes: enc('notes\n') },
  ]);
  await openFiles(page, 'STASH:', a.path, 'right');
  const protection = (name: string) => row(page, 'right', name).locator('td').nth(3);
  await expect(protection('ReadMe')).toHaveText('----rwed');

  await row(page, 'right', 'ReadMe').click();
  await row(page, 'right', 'Notes').click({ modifiers: ['ControlOrMeta'] });
  await expect(page.getByTestId('pane-right-foot')).toContainText('2 of 4 selected');
  await page.getByTestId('files-protect').click();
  const dialog = page.getByTestId('files-protect-dialog');
  await expect(dialog).toContainText('Protection of 2 items');
  await expect(dialog.getByTestId('files-protect-bit-d')).toHaveAttribute('data-state', 'on');
  await dialog.getByTestId('files-protect-bit-d').click();
  await expect(dialog.getByTestId('files-protect-bit-d')).toHaveAttribute('data-state', 'off');
  await dialog.getByTestId('files-protect-save').click();
  await expect(toast(page, /^Protection set on 2 items — saved as version 1\./)).toBeVisible({ timeout: 15_000 });
  await expect(protection('ReadMe')).toHaveText('----rwe-');
  await expect(protection('Notes')).toHaveText('----rwe-');

  const { root } = await stored(a.diskId);
  expect(at(root, 'ReadMe')!.protection).toBe('----rwe-');
  expect(at(root, 'Notes')!.protection).toBe('----rwe-');
  expect(at(root, 'C/Assign')!.protection).toBe('----rwed');   // only the picked ones
});

test('keyboard: arrows, Space, F5, Tab, Enter, Backspace', async ({ page }) => {
  const { orgId } = await signUpFresh(page);
  const tag = runTag();
  const a = await seedTitle(orgId, `KeysA-${tag}`);
  const b = await seedTitle(orgId, `KeysB-${tag}`, []);
  await openFiles(page, b.path, a.path, 'right');
  const manager = page.getByTestId('files-manager');
  await manager.focus();

  // Rows: C, S, ReadMe. The cursor starts on the first; ↓ moves it and picks what it lands on.
  await page.keyboard.press('ArrowDown');
  await page.keyboard.press('ArrowDown');
  await expect(row(page, 'right', 'ReadMe')).toHaveAttribute('data-cursor', 'true');
  await expect(row(page, 'right', 'ReadMe')).toHaveAttribute('aria-selected', 'true');
  await page.keyboard.press('Space');                   // Space lets it go...
  await expect(row(page, 'right', 'ReadMe')).toHaveAttribute('aria-selected', 'false');
  await page.keyboard.press('Space');                   // ...and picks it again
  await expect(row(page, 'right', 'ReadMe')).toHaveAttribute('aria-selected', 'true');
  await page.keyboard.press('ArrowUp');
  await expect(row(page, 'right', 'S')).toHaveAttribute('aria-selected', 'true');
  await expect(row(page, 'right', 'ReadMe')).toHaveAttribute('aria-selected', 'false');
  await page.keyboard.press('ArrowDown');

  // F5 copies to the other pane (and does not reload the page).
  await page.keyboard.press('F5');
  await expect(toast(page, /^Copied 1 item to .* — saved as version 1\./)).toBeVisible({ timeout: 15_000 });
  await expect(row(page, 'left', 'ReadMe')).toHaveCount(1);
  expect((await stored(b.diskId)).root.map((e) => e.name)).toEqual(['ReadMe']);

  // Tab from the manager switches the active pane; again, back.
  await manager.focus();
  await page.keyboard.press('Tab');
  await expect(page.getByTestId('pane-left')).toHaveAttribute('data-active', 'true');
  await expect(page.getByTestId('pane-left-title')).toHaveAttribute('data-role', 'source');
  await expect(page.getByTestId('pane-right-title')).toHaveAttribute('data-role', 'destination');
  await expect.poll(() => new URL(page.url()).searchParams.get('active')).toBe('left');
  await page.keyboard.press('Tab');
  await expect(page.getByTestId('pane-right')).toHaveAttribute('data-active', 'true');
  await expect(page.getByTestId('pane-right-title')).toHaveAttribute('data-role', 'source');

  // Enter opens the folder under the cursor (C, the first row); Backspace goes back up.
  await expect(row(page, 'right', 'C')).toHaveAttribute('data-cursor', 'true');
  await page.keyboard.press('Enter');
  await expect(page.getByTestId('pane-right-crumb-3')).toHaveText('C');
  await expect(row(page, 'right', 'Assign')).toHaveCount(1);
  await expect.poll(() => new URL(page.url()).searchParams.get('right')).toBe(`${a.path}/C`);
  await page.keyboard.press('Backspace');
  await expect(page.getByTestId('pane-right-crumb-3')).toHaveCount(0);
  await expect(row(page, 'right', 'ReadMe')).toHaveCount(1);
  await expect.poll(() => new URL(page.url()).searchParams.get('right')).toBe(a.path);
});

test("a pane's left edge goes up one level, as in Directory Opus; at the root it goes nowhere (backlog 2026-10-30)", async ({ page }) => {
  const { orgId } = await signUpFresh(page);
  const a = await seedTitle(orgId, `Edge-${runTag()}`);
  await openFiles(page, 'STASH:', `${a.path}/C`, 'right');
  await expect(row(page, 'right', 'Assign')).toHaveCount(1);
  const edge = page.getByTestId('pane-right-edge');
  await expect(edge).toHaveAttribute('title', 'Up one level');

  await edge.click({ position: { x: 3, y: 10 } });
  await expect.poll(() => new URL(page.url()).searchParams.get('right')).toBe(a.path);
  await expect(row(page, 'right', 'ReadMe')).toHaveCount(1);
  await edge.click({ position: { x: 3, y: 10 } });                 // the disk -> LIBRARY:, past its one-disk title (2026-11-16)
  await expect.poll(() => new URL(page.url()).searchParams.get('right')).toBe('LIBRARY:');
  await expect(edge).toHaveAttribute('data-up', 'false');
  await edge.click({ position: { x: 3, y: 10 } });                 // the root: nowhere further
  await expect(page.getByTestId('pane-right-crumb-0')).toHaveText('LIBRARY:');
  expect(new URL(page.url()).searchParams.get('right')).toBe('LIBRARY:');
});

/** C/Sub/Leaf under STANDARD: a pane two levels below the disk, with an empty folder S beside C. */
const DEEP: BatchOp[] = [
  ...STANDARD,
  { op: 'mkdir', parentPath: 'C', name: 'Sub' },
  { op: 'add', parentPath: 'C/Sub', name: 'Leaf', bytes: enc('leaf') },
];
const upRow = (page: Page, side: 'left' | 'right') => page.getByTestId(`pane-${side}-up-row`);
const upButton = (page: Page, side: 'left' | 'right') => upRow(page, side).getByRole('button', { name: 'Up one level', exact: true });
const placeOf = (page: Page, side: 'left' | 'right') => new URL(page.url()).searchParams.get(side);
const picked = (page: Page, side: 'left' | 'right') => page.getByTestId(`pane-${side}`).locator('[data-testid="pane-row"][aria-selected="true"]');

test('Up one level heads the listing: a click goes up one level, on every device below its root, in an empty folder and with a filter on (spec 2026-11-02, Part 2b)', async ({ page }) => {
  const { orgId } = await signUpFresh(page);
  const a = await seedTitle(orgId, `UpRow-${runTag()}`, DEEP);
  await openFiles(page, 'STASH:', `${a.path}/C/Sub`, 'right');
  await expect(row(page, 'right', 'Leaf')).toHaveCount(1);
  await expect(page.getByTestId('pane-right-up')).toHaveCount(0);   // the title bar's arrow is gone
  await expect(upRow(page, 'right')).toContainText('Up one level');
  await expect(upRow(page, 'right').getByRole('checkbox')).toHaveCount(0);
  await expect(upRow(page, 'left')).toHaveCount(0);                 // STASH:'s root
  // The first row of the body, and the columns under it do not move.
  expect(await page.getByTestId('pane-right').locator('tbody tr').first().getAttribute('data-testid')).toBe('pane-right-up-row');
  const nameX = (await page.getByTestId('pane-right-sort-name').boundingBox())!.x;
  expect(Math.abs((await upRow(page, 'right').locator('td').nth(1).boundingBox())!.x - nameX)).toBeLessThan(1);

  await upButton(page, 'right').click();
  await expect.poll(() => placeOf(page, 'right')).toBe(`${a.path}/C`);
  await expect(row(page, 'right', 'Sub')).toHaveCount(1);

  // A click leaves the keys with the manager, not on the row's button: Enter opens the cursor's row (Sub), it does not climb again.
  await expect(page.getByTestId('files-manager')).toBeFocused();
  await page.keyboard.press('Enter');
  await expect.poll(() => placeOf(page, 'right')).toBe(`${a.path}/C/Sub`);
  await expect(row(page, 'right', 'Leaf')).toHaveCount(1);
  await upButton(page, 'right').click();
  await expect.poll(() => placeOf(page, 'right')).toBe(`${a.path}/C`);
  await expect(row(page, 'right', 'Sub')).toHaveCount(1);

  // A filter that matches nothing.
  await page.getByTestId('pane-right-filter').fill('zzz');
  await expect(page.getByTestId('pane-right-no-match')).toBeVisible();
  await expect(upRow(page, 'right')).toBeVisible();
  await page.getByTestId('pane-right-filter').fill('');

  // An empty folder.
  await openFiles(page, 'STASH:', `${a.path}/S`, 'right');
  await expect(page.getByTestId('pane-right')).toContainText('Nothing here.');
  await upRow(page, 'right').click();                               // the whole row goes up, not only its words
  await expect.poll(() => placeOf(page, 'right')).toBe(a.path);
  await expect(row(page, 'right', 'ReadMe')).toHaveCount(1);
});

test('a double-click on Up one level goes up one level only, whenever the second click lands (spec 2026-11-02, Part 2b)', async ({ page }) => {
  const { orgId } = await signUpFresh(page);
  const a = await seedTitle(orgId, `UpDbl-${runTag()}`, DEEP);

  // A real double-click from two levels down.
  await openFiles(page, 'STASH:', `${a.path}/C/Sub`, 'right');
  await expect(row(page, 'right', 'Leaf')).toHaveCount(1);
  await upButton(page, 'right').dblclick();
  await expect(row(page, 'right', 'Sub')).toHaveCount(1);
  await page.waitForTimeout(800);                                   // a second navigation would have landed by now
  expect(placeOf(page, 'right')).toBe(`${a.path}/C`);
  await expect(page.getByTestId('pane-right-crumb-3')).toHaveText('C');
  await expect(upRow(page, 'right')).toHaveCount(1);
  // The second click's mouse-down focused the row's button; the keys still end up with the manager.
  await expect(page.getByTestId('files-manager')).toBeFocused();

  /**
   * The slow case, as measured: the listing arrives between the two clicks, so the second lands on whatever is under
   * the pointer by then. down/up with clickCount 2 at the first click's spot is exactly that second click.
   */
  async function slowDouble(from: string, to: string, arrived: Locator) {
    await openFiles(page, 'STASH:', from, 'right');
    const b = (await upButton(page, 'right').boundingBox())!;
    const x = b.x + 40, y = b.y + b.height / 2;
    await page.mouse.click(x, y);
    await expect(arrived).toHaveCount(1);
    await expect.poll(() => placeOf(page, 'right')).toBe(to);
    const under = await page.evaluate(([px, py]) => document.elementFromPoint(px, py)?.closest('tr')?.getAttribute('data-testid') ?? null, [x, y]);
    await page.mouse.down({ clickCount: 2 });
    await page.mouse.up({ clickCount: 2 });
    await page.waitForTimeout(800);
    expect(placeOf(page, 'right'), `after the second click, which landed on ${under}`).toBe(to);
    await expect(picked(page, 'right')).toHaveCount(0);
    return under;
  }
  // The row stays under the pointer: the same element takes the second click.
  expect(await slowDouble(`${a.path}/C/Sub`, `${a.path}/C`, row(page, 'right', 'Sub'))).toBe('pane-right-up-row');
  // Out of the disk, past its one-disk title (ruling 2026-11-16) to the root: the strip and the row itself go, and a real
  // row takes its place. It neither opens nor gets picked.
  await slowDouble(a.path, 'LIBRARY:', page.getByTestId('pane-right').locator('[data-testid="pane-row"][data-kind="title"]').first());
});

test('Up one level is not a row of the selection: Select all, the counts and the arrow keys leave it out (spec 2026-11-02, Part 2b)', async ({ page }) => {
  const { orgId } = await signUpFresh(page);
  const a = await seedTitle(orgId, `UpSel-${runTag()}`, DEEP);
  await openFiles(page, 'STASH:', a.path, 'right');
  await expect(upRow(page, 'right')).toBeVisible();
  const foot = page.getByTestId('pane-right-foot');

  await page.getByTestId('pane-right-pick-all').check();
  await expect(foot).toHaveText('3 of 3 selected · 6 B');
  await expect(picked(page, 'right')).toHaveCount(3);
  expect(await upRow(page, 'right').getAttribute('aria-selected')).toBeNull();
  await page.getByTestId('pane-right-pick-all').uncheck();
  await expect(picked(page, 'right')).toHaveCount(0);

  // The cursor starts on the first real row: never on this one, however far up it is pushed.
  const manager = page.getByTestId('files-manager');
  await manager.focus();
  await expect(row(page, 'right', 'C')).toHaveAttribute('data-cursor', 'true');
  await page.keyboard.press('ArrowUp');
  await expect(row(page, 'right', 'C')).toHaveAttribute('data-cursor', 'true');
  await expect(row(page, 'right', 'C')).toHaveAttribute('aria-selected', 'true');
  await page.keyboard.press('ArrowDown');
  await expect(row(page, 'right', 'S')).toHaveAttribute('data-cursor', 'true');
  await page.keyboard.press('ArrowUp');
  await expect(row(page, 'right', 'C')).toHaveAttribute('data-cursor', 'true');
  expect(await upRow(page, 'right').getAttribute('data-cursor')).toBeNull();

  // Shift-range from the top row counts real rows only.
  await page.keyboard.down('Shift');
  await page.keyboard.press('ArrowDown');
  await page.keyboard.press('ArrowDown');
  await page.keyboard.up('Shift');
  await expect(foot).toHaveText('3 of 3 selected · 6 B');
  expect(await upRow(page, 'right').getAttribute('aria-selected')).toBeNull();
});

test('Up one level by keyboard: Tab reaches it, Enter walks up, and at the root the keys still work (spec 2026-11-02, Part 2b)', async ({ page }) => {
  const { orgId } = await signUpFresh(page);
  const a = await seedTitle(orgId, `UpKey-${runTag()}`, DEEP);
  await openFiles(page, 'STASH:', `${a.path}/C/Sub`, 'right');
  await expect(row(page, 'right', 'Leaf')).toHaveCount(1);

  await page.getByTestId('pane-right-filter').focus();
  const button = upButton(page, 'right');
  let reached = false;
  for (let i = 0; i < 40 && !reached; i++) {
    await page.keyboard.press('Tab');
    reached = await button.evaluate((el) => el === document.activeElement);
  }
  expect(reached, 'Tab from the filter reaches Up one level').toBe(true);

  await page.keyboard.press('Enter');
  await expect.poll(() => placeOf(page, 'right')).toBe(`${a.path}/C`);
  await expect(row(page, 'right', 'Sub')).toHaveCount(1);
  await expect(button).toBeFocused();                               // it stays put, so Enter walks on up
  await page.keyboard.press('Enter');
  await expect.poll(() => placeOf(page, 'right')).toBe(a.path);
  await expect(row(page, 'right', 'ReadMe')).toHaveCount(1);
  await page.keyboard.press('Enter');                              // past the one-disk title (ruling 2026-11-16)
  await expect.poll(() => placeOf(page, 'right')).toBe('LIBRARY:');

  // The row has gone from under the focus: the focus goes back to the manager, not to nowhere.
  await expect(upRow(page, 'right')).toHaveCount(0);
  await expect(page.getByTestId('files-manager')).toBeFocused();
  await page.keyboard.press('Space');
  await expect(picked(page, 'right')).toHaveCount(1);
});

test('the first click on a row of the other pane picks it, however far that list is scrolled', async ({ page }) => {
  const { orgId } = await signUpFresh(page);
  const tag = runTag();
  const names = Array.from({ length: 30 }, (_, i) => `File${String(i).padStart(2, '0')}`);
  const a = await seedTitle(orgId, `Long-${tag}`, names.map((name) => ({ op: 'add' as const, parentPath: '', name, bytes: enc('x') })));
  const b = await seedTitle(orgId, `Short-${tag}`);
  await openFiles(page, b.path, a.path, 'left');
  // The mouse-down makes the pane the active one. Its cursor row (the first) was then scrolled into view, so the row had
  // left the pointer by the time the button came up, and nothing was picked.
  const last = row(page, 'right', 'File29');
  await last.scrollIntoViewIfNeeded();
  await last.click();
  await expect(last).toHaveAttribute('aria-selected', 'true');
  await expect(last).toBeInViewport();
  await expect(page.getByTestId('pane-right-title')).toHaveAttribute('data-role', 'source');
});

test('a disk in a drive is read-only', async ({ page, request }) => {
  const { orgId } = await signUpFresh(page);
  const tag = runTag();
  const held = await seedTitle(orgId, `Held-${tag}`);
  const free = await seedTitle(orgId, `Free-${tag}`, [{ op: 'add', parentPath: '', name: 'Other', bytes: enc('other\n') }]);
  const { deviceId } = await pairDevice(page, request, 'Held Bench');
  await getDb().update(devices).set({
    name: 'Held Bench', lastSeenAt: new Date(),
    desiredGameId: held.gameId, desiredDiskId: held.diskId, desiredSha256: held.sha256, desiredDiskNo: 1,
    mountedGameId: held.gameId, mountedDiskId: held.diskId, mountedSha256: held.sha256, mountedDiskNo: 1,
  }).where(eq(devices.id, deviceId));
  await openFiles(page, free.path, held.path, 'right');

  const reason = 'This disk is in a drive (mounted on "Held Bench"). Eject it to change it.';
  await expect(page.getByTestId('pane-right-readonly')).toHaveText(reason);
  await expect(page.getByTestId('pane-left-readonly')).toHaveCount(0);
  await expect(page.getByTestId('disk-strip-right').getByTestId('disk-strip-light')).toHaveAttribute('data-state', 'in');
  await expect(page.getByTestId('disk-strip-left').getByTestId('disk-strip-light')).toHaveAttribute('data-state', 'none');

  // Into it: refused before anything is sent, the reason on the button.
  await row(page, 'left', 'Other').click();
  const copy = page.getByTestId('files-copy');
  await expect(copy).toHaveText('Copy');
  await expect(page.getByTestId('pane-left-title')).toHaveAttribute('data-role', 'source');
  await expect(copy).toBeDisabled();
  await expect(copy).toHaveAttribute('title', reason);
  await expect(page.getByTestId('files-move')).toBeDisabled();

  // Inside it: nothing that writes; reading still works.
  await row(page, 'right', 'ReadMe').click();
  for (const id of ['files-move', 'files-delete', 'files-rename', 'files-protect']) {
    await expect(page.getByTestId(id), id).toBeDisabled();
  }
  await expect(page.getByTestId('files-info')).toBeEnabled();
  await expect(page.getByTestId('files-download')).toBeEnabled();

  // Out of it: a copy works, and the held disk is unchanged.
  await expect(copy).toHaveText('Copy');
  await expect(page.getByTestId('pane-right-title')).toHaveAttribute('data-role', 'source');
  await expect(copy).toBeEnabled();
  await copy.click();
  await expect(toast(page, /^Copied 1 item to .* — saved as version 1\./)).toBeVisible({ timeout: 15_000 });
  await expect(row(page, 'left', 'ReadMe')).toHaveCount(1);
  expect((await stored(held.diskId)).sha256).toBe(held.sha256);
  expect((await stored(free.diskId)).root.map((e) => e.name).sort()).toEqual(['Other', 'ReadMe']);
});

test('/disks/<id>/files redirects to Files; ?version=1 still shows the old page', async ({ page }) => {
  const { orgId } = await signUpFresh(page);
  const a = await seedTitle(orgId, `Ver-${runTag()}`);
  expect((await page.request.post(`/api/disks/${a.diskId}/files`, { multipart: { parentBlock: '880', name: 'Edited' } })).status()).toBe(200);

  // R3: a version of the History keeps today's read-only page.
  await page.goto(`/disks/${a.diskId}/files?version=1`);
  await expect(page).toHaveURL(new RegExp(`/disks/${a.diskId}/files\\?version=1$`));
  await expect(page.getByTestId('version-banner')).toHaveAttribute('data-version', '1');
  await expect(page.getByTestId('files-manager')).toHaveCount(0);

  // Without a version: Files, the disk on the right, its edit in the pane and the strip at v1.
  await page.goto(`/disks/${a.diskId}/files`);
  await expect.poll(() => {
    const u = new URL(page.url());
    return [u.pathname, u.searchParams.get('left'), u.searchParams.get('right'), u.searchParams.get('active')];
  }).toEqual(['/files', 'STASH:', a.path, 'right']);
  await expect(row(page, 'right', 'Edited')).toHaveCount(1);
  await expect(page.getByTestId('disk-strip-right').getByTestId('disk-strip-history-toggle')).toHaveText('History · v1 ▾');
});

test('Info edits a comment', async ({ page }) => {
  const { orgId } = await signUpFresh(page);
  const a = await seedTitle(orgId, `Info-${runTag()}`);
  await openFiles(page, 'STASH:', a.path, 'right');

  await row(page, 'right', 'ReadMe').click();
  await page.getByTestId('files-info').click();
  const dialog = page.getByTestId('files-info-dialog');
  await expect(dialog).toContainText('6 B (6 bytes)');
  await expect(dialog.getByTestId('files-info-comment')).toHaveValue('');
  await dialog.getByTestId('files-info-comment').fill('Read me before anything else');
  await expect(dialog.getByTestId('files-info-count')).toHaveText('28/79');
  await dialog.getByTestId('files-info-save').click();
  await expect(dialog).toHaveCount(0, { timeout: 15_000 });
  await expect(toast(page, /^Comment saved on ReadMe — saved as version 1\./)).toBeVisible();

  // Opened again (double-click opens a file's Info): the comment is there, and on the disk.
  await row(page, 'right', 'ReadMe').dblclick();
  await expect(page.getByTestId('files-info-comment')).toHaveValue('Read me before anything else');
  expect(at((await stored(a.diskId)).root, 'ReadMe')!.comment).toBe('Read me before anything else');
});

test('a download over the cap says so in words and saves nothing; a smaller one still saves (final review)', async ({ page }) => {
  const { orgId } = await signUpFresh(page);
  const tag = runTag();
  // A folder of 1,000 empty files is 1,001 entries: one over the zip's cap, on any server. An HD disk has the room.
  const many: BatchOp[] = [{ op: 'mkdir', parentPath: '', name: 'Many' },
    ...Array.from({ length: 1000 }, (_, i): BatchOp => ({ op: 'add', parentPath: 'Many', name: `F${i}`, bytes: new Uint8Array(0) }))];
  const a = await seedTitle(orgId, `Cap-${tag}`, [...STANDARD, ...many], 'hd');
  await openFiles(page, 'STASH:', a.path, 'right');
  const saved: string[] = [];
  page.on('download', (d) => saved.push(d.suggestedFilename()));

  await row(page, 'right', 'Many').click();
  const [res] = await Promise.all([page.waitForResponse((r) => r.url().includes('/api/files/download?')),
    page.getByTestId('files-download').click()]);
  expect(res.status()).toBe(413);
  await expect(toast(page, 'Too big to download at once — select fewer files (4 MB).')).toBeVisible();
  expect(saved).toEqual([]);

  await row(page, 'right', 'ReadMe').click();
  await row(page, 'right', 'C').click({ modifiers: ['ControlOrMeta'] });
  const [dl] = await Promise.all([page.waitForEvent('download'), page.getByTestId('files-download').click()]);
  expect(dl.suggestedFilename()).toMatch(/\.zip$/);
});

test('while an operation runs the bank says what runs: each command is described by the status row, a click toasts it (Task 8 review)', async ({ page }) => {
  const { orgId } = await signUpFresh(page);
  const tag = runTag();
  const a = await seedTitle(orgId, `BusyA-${tag}`);
  const b = await seedTitle(orgId, `BusyB-${tag}`, []);
  await openFiles(page, b.path, a.path, 'right');
  // The copy is held at the server's door until the checks are done.
  let release!: () => void;
  const held = new Promise<void>((r) => { release = r; });
  await page.route('**/api/files/ops', async (route) => { await held; await route.continue(); });
  await row(page, 'right', 'ReadMe').click();
  await page.getByTestId('files-copy').click();
  const status = page.getByTestId('files-busy');
  await expect(status).not.toHaveText('');
  const words = (await status.textContent())!;
  const info = page.getByTestId('files-info');
  await expect(info).toHaveAttribute('aria-disabled', 'true');
  await expect(info).toHaveAttribute('aria-describedby', /\bfiles-busy\b/);
  await expect(info).toHaveAccessibleDescription(words);
  await info.click({ force: true });   // aria-disabled: Playwright would wait for it to be enabled
  await expect(toast(page, words)).toBeVisible();
  await expect(page.getByRole('dialog')).toHaveCount(0);
  // Enter on a focused command says it too, never silently nothing.
  await page.getByTestId('files-rename').focus();
  await page.keyboard.press('Enter');
  // One toast: a repeat replaces it rather than stacking. Counted once, after the repeat has had time to draw: a
  // retrying count would also pass once the first of two stacked toasts timed out.
  await page.waitForTimeout(500);
  expect(await toast(page, words).count()).toBe(1);
  await expect(page.getByRole('dialog')).toHaveCount(0);
  release();
  await expect(toast(page, /^Copied 1 item/)).toBeVisible({ timeout: 15_000 });
  await expect(info).not.toHaveAttribute('aria-describedby', /files-busy/);
  await page.unroute('**/api/files/ops');
});

test('a pane showing an error still goes up: Parent and Root from its path (Task 8 review)', async ({ page }) => {
  await signUpFresh(page);
  await openFiles(page, 'STASH:/Nope/Deeper', 'LIBRARY:', 'left');
  await expect(page.getByTestId('pane-left-error')).toBeVisible();
  await expect(page.getByTestId('files-parent')).not.toHaveAttribute('aria-disabled', 'true');
  await expect(page.getByTestId('files-root')).not.toHaveAttribute('aria-disabled', 'true');
  await page.getByTestId('files-parent').click();
  await expect.poll(() => new URL(page.url()).searchParams.get('left')).toBe('STASH:/Nope');
  await expect(page.getByTestId('pane-left-error')).toBeVisible();
  await page.getByTestId('files-root').click();
  await expect(page.getByTestId('pane-left-crumb-0')).toHaveText('STASH:');
  await expect(page.getByTestId('pane-left-error')).toHaveCount(0);
});

