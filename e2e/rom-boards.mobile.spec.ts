import { test, expect } from '@playwright/test';
import { signUpFresh } from './helpers';
import { cleanupSeeded } from './device-helpers';
import { pairRomBoard, reportRom, rom, romReport } from './rom-board';
import { swap16 } from '@/lib/rom/test-rom';

/** The ROM board card at 390 x 844 with touch: the list, its marks and the controls fit the width and stay reachable. */

test.afterAll(cleanupSeeded);
test.setTimeout(60_000);

const A = rom(40, 63);
const B = rom(39, 106);
const C = rom(45, 57);

test('the ROM board card fits a phone: rows, star, running, row menu and Arrange', async ({ page, request }) => {
  await signUpFresh(page);
  const { deviceId, token } = await pairRomBoard(page, request, 'ROM board');
  await reportRom(request, token, romReport([A, B, C]));
  await page.goto('/devices');
  const card = page.getByTestId(`rom-card-${deviceId}`);
  const rows = card.getByTestId('rom-row');
  await expect(rows).toHaveCount(3, { timeout: 20_000 });
  await expect(rows.nth(0)).toHaveAttribute('data-default', 'true');
  await expect(rows.nth(0)).toContainText('running');

  // Taps before hydration reach no handler: wait for the card's own React props.
  await page.waitForFunction((id) => {
    const el = document.querySelector(`[data-testid="rom-arrange-${id}"]`);
    return !!el && Object.keys(el).some((k) => k.startsWith('__reactProps$'));
  }, deviceId);

  // No horizontal scroll, and the card sits inside the viewport.
  expect(await page.evaluate(() => document.documentElement.scrollWidth <= window.innerWidth)).toBe(true);
  const box = await card.boundingBox();
  expect(box!.x).toBeGreaterThanOrEqual(0);
  expect(box!.x + box!.width).toBeLessThanOrEqual(390);

  // The row menu opens on a tap and holds the job controls; the running image has no restart.
  await rows.nth(1).getByTestId('rom-row-menu').tap();
  await expect(page.getByTestId('rom-restart')).toBeVisible();
  await expect(page.getByTestId('rom-make-default')).toBeVisible();
  await page.keyboard.press('Escape');

  // Arrange shows the arrows (the drag handle is for the mouse) and every control is a 44 px target.
  await card.getByTestId(`rom-arrange-${deviceId}`).tap();
  const up = card.getByRole('button', { name: /Move .* up/ }).nth(1);
  await expect(up).toBeVisible();
  expect((await up.boundingBox())!.height).toBeGreaterThanOrEqual(44);
  await up.tap();
  await expect(page.getByTestId(`rom-pending-${deviceId}`)).toContainText('moved to 1');
  expect(await page.evaluate(() => document.documentElement.scrollWidth <= window.innerWidth)).toBe(true);
});

test('ROM: on a phone: Browse files adds a Kickstart from the phone, in any layout', async ({ page }) => {
  await signUpFresh(page);
  await page.goto(`/files?${new URLSearchParams({ left: 'ROM:', right: 'STASH:', active: 'left' })}`);
  await page.waitForFunction(() => {
    const el = document.querySelector('[data-testid="pane-left-add-files"]');
    return !!el && Object.keys(el).some((k) => k.startsWith('__reactProps$'));
  });
  const browse = page.getByTestId('pane-left-add-files');
  await expect(browse).toHaveText('Browse files');
  await expect(page.getByTestId('pane-left-add-files-hint')).toContainText('both halves of a split ROM');
  const box = await browse.boundingBox();
  expect(box!.height).toBeGreaterThanOrEqual(44);

  // A byte-swapped dump, picked on the phone: normalised in the browser like a drop, listed once.
  await page.getByTestId('pane-left-add-files-input').setInputFiles({ name: 'kick.rom', mimeType: 'application/octet-stream', buffer: Buffer.from(swap16(A.bytes)) });
  const row = page.getByTestId('pane-left').locator('[data-testid="pane-row"][data-name="kick"]');
  await expect(row).toBeVisible({ timeout: 20_000 });
  await expect(row.getByTestId('pane-row-sub')).toContainText('40.63');
  expect(await page.evaluate(() => document.documentElement.scrollWidth <= window.innerWidth)).toBe(true);
});
