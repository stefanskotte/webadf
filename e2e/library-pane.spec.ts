import { test, expect, type Page } from '@playwright/test';
import { createHash } from 'node:crypto';
import { eq } from 'drizzle-orm';
import { getDb } from '@/db';
import { collectionGames } from '@/db/schema/collections';
import { signUpFresh, runTag } from './helpers';
import { seedDisk, cleanupSeeded, hydrated } from './device-helpers';

// The header and the collections stay in place and only the titles scroll (operator 2026-12-29), so a title can be
// dragged to a collection from anywhere in a long list.

test.describe.configure({ timeout: 120_000 });
test.afterAll(async () => { await cleanupSeeded(); });

const pane = (page: Page) => page.getByTestId('library-pane');
const top = (page: Page) => pane(page).evaluate((el) => el.scrollTop);
const y = async (page: Page, testId: string) => (await page.getByTestId(testId).boundingBox())!.y;

async function seed(page: Page, titles: number, collections: number) {
  const run = runTag();
  const { orgId } = await signUpFresh(page);
  const games: string[] = [];
  for (let i = 1; i <= titles; i++) {
    const title = `Pane ${String(i).padStart(2, '0')} ${run}`;
    const sha256 = createHash('sha256').update(`pane-${run}-${i}`).digest('hex');
    games.push((await seedDisk(orgId, { title, diskNo: 1, sha256 })).gameId);
  }
  const shelves: string[] = [];
  for (let i = 1; i <= collections; i++) {
    const res = await page.request.post('/api/collections', { data: { name: `Shelf ${String(i).padStart(2, '0')} ${run}` } });
    expect(res.ok()).toBe(true);
    shelves.push((await res.json()).id);
  }
  const res = await page.request.patch('/api/me/prefs', { data: { library: { pageSize: 24, sort: { key: 'title', dir: 'asc' } } } });
  expect(res.status()).toBe(200);
  return { games, shelves };
}

for (const view of ['grid', 'table'] as const) {
  test(`${view}: only the titles scroll, and the last one can be dragged onto the first collection`, async ({ page }) => {
    const { games, shelves } = await seed(page, 24, 2);
    await page.goto(`/library?view=${view}`);
    const cards = page.getByTestId(view === 'grid' ? 'game-card' : 'game-row');
    await expect(cards).toHaveCount(24);
    await hydrated(page, 'library-select-toggle');
    const before = { header: await y(page, 'app-header'), rail: await y(page, 'collection-uncategorized'), toggle: await y(page, 'library-select-toggle') };

    const box = (await pane(page).boundingBox())!;
    await page.mouse.move(box.x + box.width / 2, box.y + box.height / 2);
    await page.mouse.wheel(0, 20_000);
    const last = cards.last();
    await expect(last).toBeInViewport({ ratio: 0.9 });
    expect(await top(page)).toBeGreaterThan(100);
    expect(await page.evaluate(() => [window.scrollY, document.documentElement.scrollHeight - window.innerHeight])).toEqual([0, 0]);
    expect({ header: await y(page, 'app-header'), rail: await y(page, 'collection-uncategorized'), toggle: await y(page, 'library-select-toggle') }).toEqual(before);

    const from = (await last.boundingBox())!;
    const target = page.locator(`[data-testid="collection-row"][data-collection-id="${shelves[0]}"]`);
    const to = (await target.boundingBox())!;
    const sx = from.x + 60; const sy = from.y + Math.min(60, from.height / 2);
    const tx = to.x + to.width / 2; const ty = to.y + to.height / 2;
    await page.mouse.move(sx, sy);
    await page.mouse.down();
    await page.mouse.move(sx - 14, sy - 4, { steps: 6 });
    await page.mouse.move(tx, ty, { steps: 15 });
    await page.mouse.move(tx, ty, { steps: 2 });
    await expect(target).toHaveAttribute('data-drop-target', 'true');
    // What is dragged is seen over the collections, not cut off at the list's edge.
    const ghost = (await page.getByTestId(view === 'grid' ? 'card-drag-overlay' : 'row-drag-overlay').boundingBox())!;
    expect(ghost.x).toBeLessThan(box.x);
    expect(await page.getByTestId(view === 'grid' ? 'card-drag-overlay' : 'row-drag-overlay')
      .evaluate((el) => !!el.closest('[data-scroll-pane]'))).toBe(false);
    await page.mouse.up();
    await expect.poll(async () => (await getDb().select({ id: collectionGames.gameId }).from(collectionGames)
      .where(eq(collectionGames.collectionId, shelves[0]))).map((r) => r.id), { timeout: 10_000 }).toEqual([games[23]]);
  });
}

test('Back returns to the same place in the list; another page starts at the top', async ({ page }) => {
  await seed(page, 30, 1);
  await page.goto('/library');
  const cards = page.getByTestId('game-card');
  await expect(cards).toHaveCount(24);
  await hydrated(page, 'library-select-toggle');
  // Scrolled to the card first, so the click itself does not move the list again.
  await cards.nth(12).evaluate((el) => el.scrollIntoView({ block: 'center' }));
  const place = await top(page);
  expect(place).toBeGreaterThan(200);
  await cards.nth(12).click();
  await expect(page).toHaveURL(/\/games\//);
  await page.goBack();
  await expect(cards).toHaveCount(24);
  await expect.poll(() => top(page)).toBe(place);

  await page.reload();
  await expect(cards).toHaveCount(24);
  await expect.poll(() => top(page)).toBe(place);

  await page.getByTestId('pager-next').click();
  await expect(cards).toHaveCount(6);
  await expect.poll(() => top(page)).toBe(0);
});

test('more collections than fit scroll in their own column', async ({ page }) => {
  const { shelves } = await seed(page, 1, 25);
  await page.goto('/library');
  const last = page.locator(`[data-testid="collection-row"][data-collection-id="${shelves[24]}"]`);
  await expect(last).toBeAttached();
  await expect(last).not.toBeInViewport();
  const rail = (await page.getByTestId('collection-rail').boundingBox())!;
  await page.mouse.move(rail.x + rail.width / 2, rail.y + rail.height / 2);
  await page.mouse.wheel(0, 5_000);
  await expect(page.getByTestId('collection-all')).toBeInViewport();
  expect(await page.evaluate(() => window.scrollY)).toBe(0);
  // Nothing spills sideways: a second scroll bar would lie under the last row.
  expect(await page.getByTestId('collection-rail').evaluate((el) => el.scrollLeft)).toBe(0);
});

test('a very low window scrolls as a whole page', async ({ page }) => {
  await page.setViewportSize({ width: 1280, height: 560 });
  await seed(page, 12, 1);
  await page.goto('/library');
  await expect(page.getByTestId('game-card')).toHaveCount(12);
  await expect(page.getByTestId('game-card').last()).toBeVisible();   // counted is not shown: the cards stream in hidden
  await page.evaluate(() => window.scrollTo(0, 100));
  await expect.poll(() => page.evaluate(() => window.scrollY)).toBe(100);
  expect(await pane(page).evaluate((el) => getComputedStyle(el).overflowY)).toBe('visible');
});
