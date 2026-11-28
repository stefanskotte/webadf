// The boot menu's settings and what the main board is sent (the `menu` job). Client-safe: no @/db.
import type { RomState } from './state';
import { bootFits, romImageName } from './card-look';
import type { RomRow } from './types';

export const MENU_TITLE_MAX = 32;
export const MENU_NAME_MAX = 32;
export const MENU_NOTE_MAX = 24;
export const MENU_ITEMS_MAX = 32;
export const MENU_DEFAULT_TITLE = 'wifirom';
export const MENU_DEFAULT_COUNTDOWN = 10;
/** The card's choices (0 = off, wait for a key); the server takes 0 and 3..60. */
export const MENU_COUNTDOWN_CHOICES = [0, 5, 10, 15, 30, 60] as const;
/** Start-up trigger: 0 off, 1 right mouse button held, 2 Help key held, 3 either. */
export type MenuStartup = 0 | 1 | 2 | 3;
export const MENU_DEFAULT_STARTUP: MenuStartup = 1;
export const MENU_STARTUP_CHOICES: { value: MenuStartup; label: string }[] = [
  { value: 1, label: 'Right mouse button held (default)' },
  { value: 2, label: 'Help key held' },
  { value: 3, label: 'Either' },
  { value: 0, label: 'Off' },
];

export type RomMenuItem = { name?: string; note?: string; hidden?: boolean };
/** devices.rom_menu: items keyed "crc:size". */
export type RomMenuConfig = { title: string; countdown: number; startup: MenuStartup; items: Record<string, RomMenuItem> };

export const DEFAULT_MENU: RomMenuConfig = {
  title: '', countdown: MENU_DEFAULT_COUNTDOWN, startup: MENU_DEFAULT_STARTUP, items: {},
};

export const menuKey = (r: { crc: string; size: number }) => `${r.crc}:${r.size}`;
export const validCountdown = (n: unknown): n is number => Number.isInteger(n) && (n === 0 || ((n as number) >= 3 && (n as number) <= 60));

/** Characters the Amiga's menu can draw are 0x20-0x7E and 0xA0-0xFF (Latin-1); anything else becomes '?' (one per character). */
export function transliterate(s: string): string {
  let out = '';
  for (const ch of s) {
    const c = ch.codePointAt(0)!;
    out += (c >= 0x20 && c <= 0x7e) || (c >= 0xa0 && c <= 0xff) ? ch : '?';
  }
  return out;
}

/** Transliterated, cut to `max` characters. */
export const clampText = (s: string, max: number) => [...transliterate(s)].slice(0, max).join('');

/**
 * A card name made to fit the Amiga's menu (MENU_NAME_MAX), for the names the web sends when none is set. Library names
 * are often dump file names ("Kickstart v2.05 rev 37.300 (1991)(Commodore)(A600HD).rom"): an over-long one loses
 * its year and publisher tags, "vX rev Y" becomes "X (Y)", then trailing tags go, then it is cut at a word, never
 * mid-word (a single over-long word is cut). Names that fit are kept as they are.
 */
export function menuName(name: string): string {
  const max = MENU_NAME_MAX;
  const fits = (t: string) => [...transliterate(t)].length <= max;
  let t = name.trim().replace(/\s+/g, ' ');
  if (fits(t)) return transliterate(t);
  t = t.replace(/\.(rom|bin|a500|adf)$/i, '')
    .replace(/\[[^\]]*\]/g, ' ')
    .replace(/\((19|20)\d\d[^)]*\)/g, ' ')
    .replace(/\((Commodore|Amiga Technologies|Hyperion|Cloanto)[^)]*\)/gi, ' ')
    .replace(/\bv(\d+\.\d+) rev (\d+\.\d+)\b/i, '$1 ($2)')
    .replace(/\)\(/g, ') (').replace(/\s+/g, ' ').trim();
  while (!fits(t) && / \([^()]*\)$/.test(t)) t = t.replace(/ \([^()]*\)$/, '');
  if (fits(t)) return transliterate(t);
  const chars = [...transliterate(t)];
  const cut = chars.slice(0, max + 1).join('').lastIndexOf(' ');
  return (cut > 0 ? chars.slice(0, cut) : chars.slice(0, max)).join('').trim();
}

/** What the web keeps of a draft: text transliterated and clamped, empty fields and false flags dropped. */
export function normaliseMenu(c: { title?: string; countdown?: number; startup?: MenuStartup; items?: Record<string, RomMenuItem> }): RomMenuConfig {
  const items: Record<string, RomMenuItem> = {};
  for (const [k, v] of Object.entries(c.items ?? {})) {
    const name = clampText((v.name ?? '').trim(), MENU_NAME_MAX);
    const note = clampText((v.note ?? '').trim(), MENU_NOTE_MAX);
    const o: RomMenuItem = { ...(name ? { name } : {}), ...(note ? { note } : {}), ...(v.hidden ? { hidden: true } : {}) };
    if (Object.keys(o).length) items[k] = o;
  }
  return {
    title: clampText((c.title ?? '').trim(), MENU_TITLE_MAX),
    countdown: c.countdown ?? MENU_DEFAULT_COUNTDOWN,
    startup: c.startup ?? MENU_DEFAULT_STARTUP,
    items,
  };
}

/** The wire form of the `menu` job (poll romJob.args), short keys. */
export type MenuJobItem = { c: string; s: number; n: string; o: string; h: 0 | 1; l?: 1 };
export type MenuJobArgs = { t: string; c: number; k: MenuStartup; i: MenuJobItem[] };

/** Is this image the board's default (the one the Amiga boots with no choice; it cannot be hidden)? */
export const isDefaultImage = (st: Pick<RomState, 'images' | 'default'>, im: { crc: string; size: number }) => {
  const d = st.images[st.default];
  return !!d && d.crc === im.crc && d.size === im.size;
};

/**
 * The ROM: library's ROMs the Amiga can fetch from the menu: those confirmed for the board's bus (a guessed bus never
 * reaches a board) that are not on it (crc + size)
 * and fit it as a once image (bootFits, as the Boot once picker), in the library's order, each once. 16-bit boards only
 * (as Boot once); none for a 32-bit one.
 */
export function libraryMenuRoms(st: Pick<RomState, 'images' | 'bus' | 'free' | 'running'>, library: RomRow[]): RomRow[] {
  if (st.bus !== 16) return [];
  const seen = new Set(st.images.map(menuKey));
  const out: RomRow[] = [];
  for (const r of library) {
    const k = menuKey({ crc: r.crc32, size: r.size });
    if (!r.busConfirmed || r.bus !== st.bus || seen.has(k) || !bootFits(st, r.size)) continue;
    seen.add(k);
    out.push(r);
  }
  return out;
}

/**
 * The menu job's args for a board: one item per image on it, in the board's order. Name = the custom name, else the
 * name the card shows for the ROM (romImageName), so the Amiga matches the card. The default is never hidden. Then, on
 * a 16-bit board, the library's ROMs for its bus that are not on it and fit (`l: 1`: the Amiga fetches one when chosen), named
 * as in ROM: made to fit (menuName); at most MENU_ITEMS_MAX items in all, the board's first.
 */
export function buildMenuArgs(st: Pick<RomState, 'images' | 'default' | 'bus' | 'free' | 'running'>, library: RomRow[], cfg: RomMenuConfig | null): MenuJobArgs {
  const c = cfg ?? DEFAULT_MENU;
  const board: MenuJobItem[] = st.images.slice(0, MENU_ITEMS_MAX).map((im) => {
    const it = c.items[menuKey(im)] ?? {};
    return {
      c: im.crc, s: im.size,
      n: it.name?.trim() ? clampText(it.name.trim(), MENU_NAME_MAX) : menuName(romImageName(im, library)),
      o: clampText(it.note?.trim() ?? '', MENU_NOTE_MAX),
      h: it.hidden && !isDefaultImage(st, im) ? 1 : 0,
    };
  });
  const fromLibrary: MenuJobItem[] = libraryMenuRoms(st, library).slice(0, MENU_ITEMS_MAX - board.length)
    .map((r) => ({ c: r.crc32, s: r.size, n: menuName(r.name), o: '', h: 0, l: 1 }));
  return {
    t: clampText(c.title.trim(), MENU_TITLE_MAX) || MENU_DEFAULT_TITLE,
    c: c.countdown,
    k: c.startup,
    i: [...board, ...fromLibrary],
  };
}
