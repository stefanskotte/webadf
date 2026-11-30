// The boot menu's settings and what the main board is sent (the `menu` job). Client-safe: no @/db.
import type { RomState } from './state';
import { romImageName } from './card-look';
import type { RomRow } from './types';

export const MENU_TITLE_MAX = 32;
export const MENU_NAME_MAX = 32;
export const MENU_NOTE_MAX = 24;
export const MENU_ITEMS_MAX = 32;
export const MENU_DEFAULT_TITLE = 'wifirom';
export const MENU_DEFAULT_COUNTDOWN = 10;
/** The card's choices (0 = off, wait for a key); the server takes 0 and 3..60. */
export const MENU_COUNTDOWN_CHOICES = [0, 5, 10, 15, 30, 60] as const;
/**
 * Start-up trigger, a bit set: bit 0 the right mouse button held, bit 1 Help held, bit 2 the left mouse button held,
 * bit 3 Del held, bit 4 a long reset (Ctrl+Amiga+Amiga held 2 s: the adapter times the reset, wifirom#25) (0 off; 0-3
 * mean what they always did). The main board takes 0-31; an adapter from before the left button and Del refuses a
 * whole config with a trigger above 3, one from before the long reset one above 15.
 */
export type MenuStartup = number;
export const MENU_STARTUP_MAX = 31;
export const MENU_DEFAULT_STARTUP: MenuStartup = 1;
export const validStartup = (n: unknown): n is MenuStartup => Number.isInteger(n) && (n as number) >= 0 && (n as number) <= MENU_STARTUP_MAX;
/** Board settings' choices (some cards use the right button, Help or Del at start-up themselves: pick one they don't). */
export const MENU_STARTUP_CHOICES: { value: MenuStartup; label: string }[] = [
  { value: 0, label: 'Off' },
  { value: 1, label: 'Right mouse button (default)' },
  { value: 4, label: 'Left mouse button' },
  { value: 2, label: 'Help key' },
  { value: 8, label: 'Del key' },
  { value: 3, label: 'Right mouse button or Help' },
  { value: 16, label: 'Long reset (hold Ctrl+Amiga+Amiga)' },
  { value: 17, label: 'Right mouse button or long reset' },
];

/**
 * The long reset's hold (wifirom#25): Ctrl+Amiga+Amiga held at least this long, in tenths of a second (the adapter's
 * MENU_HOLD_*: 10-100). Stored only when not the default; sent as the job's `r` only with the long reset in the trigger
 * (an adapter from before the hold refuses a config that carries one).
 */
export const MENU_RESET_HOLD_DEFAULT = 15;
export const MENU_RESET_HOLD_MIN = 10;
export const MENU_RESET_HOLD_MAX = 100;
export const MENU_RESET_HOLD_CHOICES = [10, 15, 20, 30, 50] as const;
export const validResetHold = (n: unknown): n is number =>
  Number.isInteger(n) && (n as number) >= MENU_RESET_HOLD_MIN && (n as number) <= MENU_RESET_HOLD_MAX;
/** "1.5 s" for 15. */
export const holdLabel = (tenths: number) => `${tenths / 10} s`;

/**
 * The card's "Boot menu" fact: what opens the menu at start-up (bit 0 right mouse, 1 Help, 2 left mouse, 3 Del, 4 a
 * long reset, held at least `hold` tenths of a second).
 */
export function startupSummary(startup: MenuStartup, hold: number = MENU_RESET_HOLD_DEFAULT): string {
  const held = ([[1, 'the right mouse button'], [4, 'the left mouse button'], [2, 'Help'], [8, 'Del']] as const)
    .filter(([bit]) => startup & bit).map(([, w]) => w);
  const long = startup & 16 ? `Ctrl+Amiga+Amiga for ${holdLabel(hold)}` : null;
  if (!held.length) return long ? `Hold ${long}` : 'Not opened at start-up';
  return `Hold ${held.join(' or ')} at start-up${long ? `, or ${long}` : ''}`;
}

/**
 * The boot menu's look (wifirom#8, #7): the layout (the list, or a row of ROM chip icons), what it shows (the list's
 * notes column, the key hints line) and its four colours, the Amiga's 12-bit $RGB (0-4095), by role: Background
 * (COLOR00), Text (01), Light (02: bevel highlights, highlighted text), Accent (03: the highlight bar, the title bar).
 * Stored only when not the default; sent as the job's L, S and P only for the parts that aren't (an adapter from
 * before the look refuses a config that carries one; the main board then builds 'WMN4').
 */
export type MenuLayout = 'list' | 'icons';
export type MenuColours = [number, number, number, number];
export type MenuLook = { layout: MenuLayout; show: { notes: boolean; hints: boolean }; colours: MenuColours };
export const MENU_COLOUR_MAX = 0xfff;
export const MENU_COLOUR_ROLES = ['Background', 'Text', 'Light', 'Accent'] as const;
export const MENU_LOOK_DEFAULT: MenuLook = {
  layout: 'list', show: { notes: true, hints: true }, colours: [0xaaa, 0x000, 0xfff, 0x68b],
};
/** The colour presets Board settings offers (Custom: four pickers). The first is the default. */
export const MENU_COLOUR_PRESETS: { id: string; label: string; colours: MenuColours }[] = [
  { id: 'ks20', label: 'Kickstart 2.0', colours: [0xaaa, 0x000, 0xfff, 0x68b] },
  { id: 'wb13', label: 'Workbench 1.3', colours: [0x05a, 0xfff, 0x002, 0xf80] },
  { id: 'dark', label: 'Dark', colours: [0x222, 0xccc, 0xfff, 0x47c] },
];
export const validColour = (n: unknown): n is number => Number.isInteger(n) && (n as number) >= 0 && (n as number) <= MENU_COLOUR_MAX;
const sameColours = (a: readonly number[], b: readonly number[]) => a.length === b.length && a.every((v, i) => v === b[i]);
/** The preset these colours are, or null (Custom). */
export const colourPresetOf = (c: readonly number[]) => MENU_COLOUR_PRESETS.find((p) => sameColours(p.colours, c)) ?? null;
/** "$68B" for 0x68b. */
export const colourHex = (n: number) => `$${n.toString(16).toUpperCase().padStart(3, '0')}`;
/** A CSS colour (#6688bb) for a 12-bit $RGB: each 4-bit channel times 17, as the Amiga's DAC shows it. */
export const colourCss = (n: number) => `#${[8, 4, 0].map((s) => ((n >> s) & 15).toString(16).repeat(2)).join('')}`;
/** A CSS #rrggbb rounded to the nearest 12-bit $RGB (a colour picker's value). */
export function colourFromCss(css: string): number | null {
  const m = /^#?([0-9a-f]{6})$/i.exec(css.trim());
  if (!m) return null;
  const v = parseInt(m[1], 16);
  return [16, 8, 0].reduce((acc, s) => (acc << 4) | Math.round(((v >> s) & 255) / 17), 0);
}
/** The show bits of a look, as the job's S: bit 0 the notes column, bit 1 the key hints line. */
export const lookShowBits = (l: MenuLook) => (l.show.notes ? 1 : 0) | (l.show.hints ? 2 : 0);
export const lookIsDefault = (l: MenuLook) => l.layout === MENU_LOOK_DEFAULT.layout && lookShowBits(l) === 3 &&
  sameColours(l.colours, MENU_LOOK_DEFAULT.colours);
/** A look as the web keeps it: undefined for the default one, or anything malformed (parts out of range). */
export function normaliseLook(l: unknown): MenuLook | undefined {
  if (!l || typeof l !== 'object') return undefined;
  const o = l as Partial<MenuLook>;
  if (o.layout !== 'list' && o.layout !== 'icons') return undefined;
  if (!o.show || typeof o.show.notes !== 'boolean' || typeof o.show.hints !== 'boolean') return undefined;
  if (!Array.isArray(o.colours) || o.colours.length !== 4 || !o.colours.every(validColour)) return undefined;
  const look: MenuLook = { layout: o.layout, show: { notes: o.show.notes, hints: o.show.hints }, colours: [...o.colours] as MenuColours };
  return lookIsDefault(look) ? undefined : look;
}
/** The look of a stored config: its own, else the default. */
export const lookOf = (c: Pick<RomMenuConfig, 'look'> | null | undefined): MenuLook => c?.look ?? MENU_LOOK_DEFAULT;
/** The look in the menu job: L, S, P only for the parts that aren't the default (P always all four). */
export function lookArgs(look: MenuLook | undefined): Pick<MenuJobArgs, 'L' | 'S' | 'P'> {
  const l = normaliseLook(look);
  if (!l) return {};
  const s = lookShowBits(l);
  return {
    ...(l.layout === 'icons' ? { L: 1 as const } : {}),
    ...(s !== 3 ? { S: s } : {}),
    ...(!sameColours(l.colours, MENU_LOOK_DEFAULT.colours) ? { P: [...l.colours] as MenuColours } : {}),
  };
}
/** The card's words for a look other than the default ("Icons, Dark colours"), null for the default. */
export function lookSummary(look: MenuLook | undefined): string | null {
  const l = normaliseLook(look);
  if (!l) return null;
  const preset = colourPresetOf(l.colours);
  const parts = [
    l.layout === 'icons' ? 'Icons' : 'List',
    preset ? `${preset.label} colours` : 'custom colours',
    ...(!l.show.notes && l.layout === 'list' ? ['no notes'] : []),
    ...(!l.show.hints ? ['no key hints'] : []),
  ];
  return parts.join(', ');
}

/** A ROM's start-up key: 1-10 = F1-F10 (held at power-on or reset, it boots that ROM once). Unique on a board. */
export const MENU_KEY_MAX = 10;
export const validKey = (n: unknown): n is number => Number.isInteger(n) && (n as number) >= 1 && (n as number) <= MENU_KEY_MAX;
export const keyLabel = (k: number) => `F${k}`;

export type RomMenuItem = { name?: string; note?: string; hidden?: boolean; key?: number };
/** devices.rom_menu: items keyed "crc:size". */
export type RomMenuConfig = {
  title: string; countdown: number; startup: MenuStartup;
  /** The long reset's hold, tenths of a second; absent: MENU_RESET_HOLD_DEFAULT. */
  resetHold?: number;
  /** The look; absent: MENU_LOOK_DEFAULT. */
  look?: MenuLook;
  items: Record<string, RomMenuItem>;
};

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
export function normaliseMenu(c: { title?: string; countdown?: number; startup?: MenuStartup; resetHold?: number; look?: MenuLook; items?: Record<string, RomMenuItem> }): RomMenuConfig {
  const look = normaliseLook(c.look);
  const items: Record<string, RomMenuItem> = {};
  for (const [k, v] of Object.entries(c.items ?? {})) {
    const name = clampText((v.name ?? '').trim(), MENU_NAME_MAX);
    const note = clampText((v.note ?? '').trim(), MENU_NOTE_MAX);
    const o: RomMenuItem = {
      ...(name ? { name } : {}), ...(note ? { note } : {}), ...(v.hidden ? { hidden: true } : {}), ...(validKey(v.key) ? { key: v.key } : {}),
    };
    if (Object.keys(o).length) items[k] = o;
  }
  return {
    title: clampText((c.title ?? '').trim(), MENU_TITLE_MAX),
    countdown: c.countdown ?? MENU_DEFAULT_COUNTDOWN,
    startup: c.startup ?? MENU_DEFAULT_STARTUP,
    ...(validResetHold(c.resetHold) && c.resetHold !== MENU_RESET_HOLD_DEFAULT ? { resetHold: c.resetHold } : {}),
    ...(look ? { look } : {}),
    items,
  };
}

/** The wire form of the `menu` job (poll romJob.args), short keys. */
export type MenuJobItem = { c: string; s: number; n: string; o: string; h: 0 | 1; f?: number };
/** L: the layout (1 icons; absent the list), S: the show bits (absent 3), P: the four colours (absent the default). */
export type MenuJobArgs = { t: string; c: number; k: MenuStartup; r?: number; L?: 1; S?: number; P?: MenuColours; i: MenuJobItem[] };

/** Is this image the board's default (the one the Amiga boots with no choice; it cannot be hidden)? */
export const isDefaultImage = (st: Pick<RomState, 'images' | 'default'>, im: { crc: string; size: number }) => {
  const d = st.images[st.default];
  return !!d && d.crc === im.crc && d.size === im.size;
};

/**
 * The menu job's args for a board: one item per image on it, in the board's order. Name = the custom name, else the
 * name the card shows for the ROM (romImageName), so the Amiga matches the card. The default is never hidden. At most
 * MENU_ITEMS_MAX. Board items only: the ROM: library reaches the Amiga's menu as its ROM: folder, page by page
 * (/api/device/rom/library), never in this job (a firmware still taking `l: 1` items finds none). A ROM's start-up
 * key rides as `f` (boardKeys: unique on the wire).
 */
/**
 * Each board image's start-up key as the Amiga gets it (menuKey -> 1-10): in the board's order, the first image with a
 * key keeps it (a ROM removed with a key and added back can meet another that took it meanwhile; the adapter, too,
 * takes the first).
 */
export function boardKeys(st: Pick<RomState, 'images'>, cfg: RomMenuConfig | null): Map<string, number> {
  const out = new Map<string, number>();
  const used = new Set<number>();
  for (const im of st.images.slice(0, MENU_ITEMS_MAX)) {
    const k = cfg?.items[menuKey(im)]?.key;
    if (validKey(k) && !used.has(k) && !out.has(menuKey(im))) { out.set(menuKey(im), k); used.add(k); }
  }
  return out;
}

/**
 * The start-up keys after a save (`merged`, over `stored`) that changed the items `changed`: a key newly given to a ROM
 * that another ROM on the board holds is refused ('key_taken'); one only a ROM no longer on the board holds moves (that
 * ROM loses it). A key an item already had is not checked again (renaming it never fails over keys).
 */
export function settleKeys(
  st: Pick<RomState, 'images'>, stored: RomMenuConfig | null, merged: RomMenuConfig, changed: string[],
): RomMenuConfig | 'key_taken' {
  const onBoard = new Set(st.images.map(menuKey));
  const items = { ...merged.items };
  for (const k of changed) {
    const key = items[k]?.key;
    if (!validKey(key) || stored?.items[k]?.key === key) continue;
    for (const [o, it] of Object.entries(items)) {
      if (o === k || it.key !== key) continue;
      if (onBoard.has(o)) return 'key_taken';
      const rest: RomMenuItem = { ...it };
      delete rest.key;
      items[o] = rest;
    }
  }
  return normaliseMenu({ ...merged, items });
}

export function buildMenuArgs(st: Pick<RomState, 'images' | 'default'>, library: RomRow[], cfg: RomMenuConfig | null): MenuJobArgs {
  const c = cfg ?? DEFAULT_MENU;
  const keys = boardKeys(st, c);
  const board: MenuJobItem[] = st.images.slice(0, MENU_ITEMS_MAX).map((im) => {
    const it = c.items[menuKey(im)] ?? {};
    return {
      c: im.crc, s: im.size,
      n: it.name?.trim() ? clampText(it.name.trim(), MENU_NAME_MAX) : menuName(romImageName(im, library)),
      o: clampText(it.note?.trim() ?? '', MENU_NOTE_MAX),
      h: it.hidden && !isDefaultImage(st, im) ? 1 : 0,
      // f only when set: the job stays as it was for a board without start-up keys.
      ...(keys.has(menuKey(im)) ? { f: keys.get(menuKey(im))! } : {}),
    };
  });
  return {
    t: clampText(c.title.trim(), MENU_TITLE_MAX) || MENU_DEFAULT_TITLE,
    c: c.countdown,
    k: c.startup,
    // r only with the long reset on and a hold other than the default: the job stays as it was otherwise.
    ...(c.startup & 16 && validResetHold(c.resetHold) && c.resetHold !== MENU_RESET_HOLD_DEFAULT ? { r: c.resetHold } : {}),
    // L, S, P only for a look that isn't the default: the job stays as it was otherwise.
    ...lookArgs(c.look),
    i: board,
  };
}
