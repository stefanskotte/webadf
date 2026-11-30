// Board settings' live preview of the boot menu: the board's last report and a draft of its settings made into the
// model the adapter would open the menu with (menu-render.ts menuInit), from exactly what the `menu` job would send
// (buildMenuArgs), so the names, notes and hidden ROMs are the Amiga's. Client-safe.
import { buildMenuArgs, MENU_LOOK_DEFAULT, type RomMenuConfig } from './menu-config';
import { menuInit, menuRender, MENU_LAYOUT_ICONS, MENU_LAYOUT_LIST, type MenuEntry, type MenuModel } from './menu-render';
import type { RomState } from './state';
import type { RomRow } from './types';

export type MenuPreview = { model: MenuModel; title: string; colours: number[] };

/**
 * The menu as it opens (the default highlighted, the countdown at its full length), in the draft's look. A 16-bit
 * board's menu ends with the ROM: folder (the adapter adds it there: menu_run.c). Null without a report.
 */
export function menuPreview(st: RomState | null | undefined, library: RomRow[], cfg: RomMenuConfig): MenuPreview | null {
  if (!st) return null;
  const a = buildMenuArgs(st, library, cfg);
  const entries: MenuEntry[] = st.images.slice(0, a.i.length).map((im) => ({
    crc32: Number.parseInt(im.crc, 16), size: im.size, ver: im.ver ?? 0, rev: im.rev ?? 0, kick: im.ver != null && im.rev != null,
  }));
  const colours = a.P ?? MENU_LOOK_DEFAULT.colours;
  const model = menuInit(entries, {
    countdown: a.c,
    look: { layout: a.L === 1 ? MENU_LAYOUT_ICONS : MENU_LAYOUT_LIST, show: a.S ?? 3, colours },
    items: a.i.map((it) => ({ crc32: Number.parseInt(it.c, 16), size: it.s, flags: it.h ? 1 : 0, name: it.n, note: it.o })),
  }, st.default, st.running, st.default, st.bus === 16 ? { lib: [], cap: 1 } : null);
  return { model, title: a.t, colours: [...colours] };
}

/** The preview's planes (menuRender). */
export const previewPlanes = (p: MenuPreview) => menuRender(p.model, p.title);
