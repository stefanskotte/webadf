// The TypeScript port of the adapter's boot menu renderer against the C (wifi-rom/firmware/sim/test/menu_fixtures.c):
// every fixture case drawn here must be the planes the C drew, byte for byte.
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { crc32 } from 'node:zlib';
import { describe, it, expect } from 'vitest';
import {
  menuInit, menuRender, menuRgba, planesBytes, MENU_SCREEN_H, MENU_SCREEN_W,
  type MenuEntry, type MenuLibEntry, type MenuModel, type MenuRenderConfig,
} from './menu-render';

type Case = {
  name: string; title: string | null; entries: MenuEntry[]; config: MenuRenderConfig | null;
  init: { default: number; running: number; start: number; folder: { lib: MenuLibEntry[] } | null; keys: number[];
    lib: unknown; set: { counting?: boolean; remaining_ms?: number } };
  model: Omit<MenuModel, 'e' | 'c' | 'lib'>;
  planes_crc32: number; planes: string;
};
const fixtures = JSON.parse(readFileSync(join(process.cwd(), 'src/lib/rom/__fixtures__/menu-render.json'), 'utf8')) as { format: string; cases: Case[] };

const modelOf = (k: Case): MenuModel => ({ ...k.model, e: k.entries, c: k.config, lib: k.init.folder?.lib ?? null });

describe('menu-render.ts draws what menu_render.c draws (menu-render.json)', () => {
  it('reads the format it was written for, all 16 cases', () => {
    expect(fixtures.format).toBe('wifirom-menu-render/1');
    expect(fixtures.cases).toHaveLength(16);
  });
  for (const k of fixtures.cases) {
    it(`${k.name}: the same planes, byte for byte`, () => {
      const want = Buffer.from(k.planes, 'base64');
      expect(want).toHaveLength(32000);
      expect(crc32(want) >>> 0).toBe(k.planes_crc32);
      const got = Buffer.from(planesBytes(menuRender(modelOf(k), k.title)));
      expect(crc32(got) >>> 0).toBe(k.planes_crc32);
      // On a mismatch: the first line that differs, rather than 32,000 bytes.
      if (!got.equals(want)) {
        const at = got.findIndex((b, i) => b !== want[i]);
        throw new Error(`plane ${at >= 16000 ? 1 : 0}, line ${Math.floor((at % 16000) / 80)} differs`);
      }
    });
  }
  it('menuInit opens the model the C opened (the cases made with no keys or library pages)', () => {
    const plain = fixtures.cases.filter((k) => !k.init.keys.length && !k.init.lib);
    expect(plain.length).toBeGreaterThanOrEqual(10);
    for (const k of plain) {
      const f = k.init.folder ? { lib: k.init.folder.lib, cap: k.init.folder.lib.length } : null;
      const m = menuInit(k.entries, k.config, k.init.default, k.init.running, k.init.start, f);
      if (k.init.set.counting) { m.counting = true; m.remaining_ms = k.init.set.remaining_ms!; }
      expect({ ...m, e: undefined, c: undefined, lib: undefined }, k.name).toEqual(k.model);
    }
  });
  it('colours the planes with the look\'s palette, 4 bits a channel times 17', () => {
    const k = fixtures.cases.find((x) => x.name === 'list-wb13')!;
    const planes = menuRender(modelOf(k), k.title);
    const px = menuRgba(planes, k.config!.look.colours);
    expect(px).toHaveLength(MENU_SCREEN_W * MENU_SCREEN_H * 4);
    // (0, 0) is the title bar: COLOR03, the accent ($F80); (0, 199) the background ($05A).
    expect([...px.slice(0, 4)]).toEqual([0xff, 0x88, 0x00, 255]);
    const o = (199 * MENU_SCREEN_W) * 4;
    expect([...px.slice(o, o + 4)]).toEqual([0x00, 0x55, 0xaa, 255]);
  });
});
