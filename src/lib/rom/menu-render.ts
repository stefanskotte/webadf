// The Amiga's boot menu drawn in the browser: a port of the adapter's renderer (wifi-rom/firmware/adapter/src/
// menu_render.c, with the parts of menu_model.c it reads and menu_geometry.h), for Board settings' live preview of the
// look. It must draw exactly what the adapter draws: menu-render.test.ts checks every case of the C host test's
// fixtures (src/lib/rom/__fixtures__/menu-render.json, made by wifi-rom/firmware/sim/test/menu_fixtures.c) byte for
// byte. Change the C first, regenerate the fixtures, then follow here.
//
// The screen: 640x200 hires, 2 bitplanes, plane 0 then plane 1, 40 words a line: planes[plane * 8000 + y * 40 + x / 16],
// the leftmost pixel of a word in bit 15. Colour n is bit 0 in plane 0 and bit 1 in plane 1. The planes don't depend on
// the colours: those are the 68000's palette (COLOR00-03), applied when the planes are shown (menuRgba).
// Text is Latin-1: a string's char codes are its bytes (0-255; anything above shows as '?'). Client-safe.
import { menuFont8Row } from './menu-font8';

// ---- menu_geometry.h
export const MENU_SCREEN_W = 640;
export const MENU_SCREEN_H = 200;
export const MENU_PLANE_WORDS = 8000;
export const MENU_PLANES_WORDS = 2 * MENU_PLANE_WORDS;
const LINE_WORDS = 40;
const CHAR_W = 8;
const ROWS_VISIBLE = 12;
const TITLE_Y = 0, TITLE_W = 640, TITLE_H = 16;
const LIST_X = 8, LIST_Y = 20, LIST_W = 488, LIST_H = 128;
const ROW_X = 12, ROW_Y = 24, ROW_W = 456, ROW_H = 10;
const MARK_X = ROW_X, NAME_X = ROW_X + 8, NOTE_X = ROW_X + 8 + 32 * CHAR_W;
const ARROW_X = 472, ARROW_W = 20, ARROW_H = 20;
const ARROW_UP_Y = ROW_Y, ARROW_DOWN_Y = ROW_Y + ROWS_VISIBLE * ROW_H - ARROW_H;
const SLIDER_Y = ARROW_UP_Y + ARROW_H, SLIDER_H = ARROW_DOWN_Y - SLIDER_Y, KNOB_MIN = 8;
const BTN_X = 504, BTN_W = 120, BTN_H = 20, BTN_BOOT_Y = 28, BTN_DEFAULT_Y = 60, BTN_CANCEL_Y = 92;
const STATUS_X = 8, STATUS_Y = 156;
const HINT_X = 8, HINT_Y = 176, HINT_W = 624;
const ICONS_VISIBLE = 4;
const CELL_X = 16, CELL_Y = 22, CELL_W = 152, CELL_H = 78;
const CHIP_W = 64, CHIP_H = 40, CHIP_DX = (CELL_W - CHIP_W) / 2, CHIP_DY = 6;
const ICON_MARK_DX = CHIP_DX - 14, ICON_MARK_DY = CHIP_DY + (CHIP_H - 8) / 2;
const ICON_NAME_DY = 52, ICON_NAME_CHARS = 18, ICON_FRAME = 2;
const IARROW_W = 14, IARROW_H = CHIP_H, IARROW_Y = CELL_Y + CHIP_DY;
const IARROW_LEFT_X = 1, IARROW_RIGHT_X = CELL_X + ICONS_VISIBLE * CELL_W + 1;
const IBTN_Y = 112, IBTN_BOOT_X = 116, IBTN_DEFAULT_X = 260, IBTN_CANCEL_X = 404;

// ---- menu_config.h
const TITLE_MAX = 32, NAME_MAX = 32, NOTE_MAX = 24, ITEMS_MAX = 32;
const TITLE_DEF = 'wifirom';
const COUNTDOWN_DEF = 10;
const FLAG_HIDDEN = 0x01, FLAG_LIBRARY = 0x02;
const SHOW_NOTES = 1, SHOW_HINTS = 2, SHOW_ALL = 3;
export const MENU_LAYOUT_LIST = 0;
export const MENU_LAYOUT_ICONS = 1;
const ROW_FOLDER = 0xff;
const ROM_STORE_MAX = 32;

const COL_BG = 0, COL_BLACK = 1, COL_WHITE = 2, COL_BLUE = 3;

/** An image on the board (rom_entry_t): every one is taken to be servable. */
export type MenuEntry = { crc32: number; size: number; ver: number; rev: number; kick: boolean };
/** A config item (menu_item_t); flags bit 0 hidden, bit 1 a library item (never names an entry). */
export type MenuItem = { crc32: number; size: number; flags: number; name: string; note: string };
/** The look as the adapter holds it: layout 0 list / 1 icons, show bits (1 notes, 2 key hints), 4 x $RGB. */
export type MenuRenderLook = { layout: number; show: number; colours: number[] };
export type MenuRenderConfig = { countdown: number; look: MenuRenderLook; items: MenuItem[] };
export type MenuLibEntry = { crc32: number; size: number; name: string };

/** The menu_t fields the renderer reads (menu_fixtures.c "model"), with what they point at. */
export type MenuModel = {
  e: MenuEntry[];
  c: MenuRenderConfig | null;
  lib: MenuLibEntry[] | null;
  layout: number; in_folder: boolean; nrows: number; ntop: number; hl: number; top: number; row: number[];
  default_idx: number; running_idx: number; counting: boolean; remaining_ms: number;
  lib_n: number; lib_more: boolean; lib_failed: boolean; lib_total: number; lib_cap: number;
  fetch: number; fetch_pct: number; fetch_keep: boolean; fetch_failed: boolean;
};

// ---------------------------------------------------------------------------------------------------
// menu_model.c, the parts the renderer reads

const TAIL_NONE = 0, TAIL_LOADING = 1, TAIL_FAILED = 2, TAIL_END = 3;
const RK_BOARD = 0, RK_FOLDER = 1, RK_BACK = 2, RK_LIB = 3, RK_TAIL = 4;

/** rom_store.c rom_kickstart_name. */
export function kickstartName(ver: number, rev: number): string | null {
  switch (ver) {
    case 30: return 'Kickstart 1.0';
    case 31: return 'Kickstart 1.1';
    case 33: return 'Kickstart 1.2';
    case 34: return 'Kickstart 1.3';
    case 35: return 'Kickstart 1.3';
    case 36: return 'Kickstart 2.0';
    case 37: return rev < 200 ? 'Kickstart 2.04' : 'Kickstart 2.05';
    case 39: return 'Kickstart 3.0';
    case 40: return 'Kickstart 3.1';
    case 45: return 'Kickstart 3.9';
    case 46: return 'Kickstart 3.1.4';
    case 47: return rev >= 115 ? 'Kickstart 3.2.3' : rev >= 111 ? 'Kickstart 3.2.2' : rev >= 102 ? 'Kickstart 3.2.1' : 'Kickstart 3.2';
  }
  return null;
}

function itemFor(c: MenuRenderConfig | null, e: MenuEntry): MenuItem | null {
  if (!c) return null;
  for (let i = 0; i < c.items.length && i < ITEMS_MAX; i++) {
    const it = c.items[i];
    if (!(it.flags & FLAG_LIBRARY) && it.crc32 === e.crc32 && it.size === e.size) return it;
  }
  return null;
}

function entryName(c: MenuRenderConfig | null, e: MenuEntry): string {
  const it = itemFor(c, e);
  if (it && it.name) return it.name;
  const k = e.kick ? kickstartName(e.ver, e.rev) : null;
  return k ?? (e.kick ? 'Kickstart' : 'ROM image');
}

const menuIcons = (m: MenuModel) => m.layout === MENU_LAYOUT_ICONS && !m.in_folder;
const menuVisible = (m: MenuModel) => (menuIcons(m) ? ICONS_VISIBLE : ROWS_VISIBLE);

function libTail(m: MenuModel): number {
  if (m.lib_failed) return TAIL_FAILED;
  if (m.lib_more) return m.lib_n >= m.lib_cap ? TAIL_END : TAIL_LOADING;
  return TAIL_NONE;
}

function rowKind(m: MenuModel, row: number): number {
  if (!m.in_folder) return m.row[row] === ROW_FOLDER ? RK_FOLDER : RK_BOARD;
  if (row === 0) return RK_BACK;
  return row <= m.lib_n ? RK_LIB : RK_TAIL;
}

function libOnBoard(m: MenuModel, k: number): number {
  if (!m.lib || k < 0 || k >= m.lib_n) return -1;
  const l = m.lib[k];
  for (let i = 0; i < m.e.length; i++) if (m.e[i].crc32 === l.crc32 && m.e[i].size === l.size) return i;
  return -1;
}

function rowEntry(m: MenuModel, row: number): number {
  if (row < 0 || row >= m.nrows) return -1;
  switch (rowKind(m, row)) {
    case RK_BOARD: return m.row[row];
    case RK_LIB: return libOnBoard(m, row - 1);
    default: return -1;
  }
}

const entryNameOf = (m: MenuModel, idx: number) => entryName(m.c, m.e[idx]);

function rowName(m: MenuModel, row: number): string {
  switch (rowKind(m, row)) {
    case RK_BOARD: return entryNameOf(m, m.row[row]);
    case RK_FOLDER: return 'ROM:';
    case RK_BACK: return 'Back';
    case RK_TAIL: {
      const t = libTail(m);
      return t === TAIL_FAILED ? "Couldn't load ROM:" : t === TAIL_END ? '...' : 'Loading...';
    }
    default: { const n = m.lib![row - 1].name; return n || 'Kickstart'; }
  }
}

function rowNote(m: MenuModel, row: number): string {
  switch (rowKind(m, row)) {
    case RK_BOARD: { const it = itemFor(m.c, m.e[m.row[row]]); return it ? it.note : ''; }
    case RK_FOLDER: return 'folder';
    case RK_LIB: return libOnBoard(m, row - 1) >= 0 ? 'on board' : '';
    case RK_TAIL: return libTail(m) === TAIL_FAILED ? 'Return: retry' : '';
    default: return '';
  }
}

const rowIsDefault = (m: MenuModel, row: number) => { const i = rowEntry(m, row); return i >= 0 && i === m.default_idx; };
const rowIsRunning = (m: MenuModel, row: number) => { const i = rowEntry(m, row); return i >= 0 && i === m.running_idx; };
const moreAbove = (m: MenuModel) => m.top > 0;
const moreBelow = (m: MenuModel) => m.top + menuVisible(m) < m.nrows;

function extent(m: MenuModel): number {
  if (m.in_folder && m.lib_more && 1 + m.lib_total > m.nrows) return 1 + m.lib_total;
  return m.nrows;
}
const scrollable = (m: MenuModel) => extent(m) > ROWS_VISIBLE;

function slider(m: MenuModel): [number, number] {
  const ext = extent(m);
  let h = SLIDER_H, y = SLIDER_Y;
  if (ext > ROWS_VISIBLE) {
    h = Math.trunc((SLIDER_H * ROWS_VISIBLE) / ext);
    if (h < KNOB_MIN) h = KNOB_MIN;
    const span = ext - ROWS_VISIBLE, top = m.top < span ? m.top : span;
    y += Math.trunc(((SLIDER_H - h) * top) / span);
  }
  return [y, h];
}

const countdownSecs = (m: MenuModel) => (m.counting ? Math.trunc((m.remaining_ms + 999) / 1000) : 0);

function rowFetchable(m: MenuModel): boolean {
  return m.in_folder && m.fetch < 0 && m.hl < m.nrows && rowKind(m, m.hl) === RK_LIB && libOnBoard(m, m.hl - 1) < 0;
}

/**
 * menu_init (and menu_folder, with `folder`): the model a menu opens with, before any key. The entries are all
 * servable; `start` is the entry to highlight first (else the default's row, else the first); the countdown counting
 * from its full length (as at the first tick). A folder: the ROM: row after the board's, its cache `folder.cap` long.
 */
export function menuInit(e: MenuEntry[], c: MenuRenderConfig | null, defaultIdx: number, runningIdx: number, start: number,
  folder: { lib: MenuLibEntry[]; cap: number } | null = null): MenuModel {
  const n = Math.max(0, Math.min(e.length, ROM_STORE_MAX));
  const ents = e.slice(0, n);
  const m: MenuModel = {
    e: ents, c, lib: null,
    layout: c && c.look.layout <= MENU_LAYOUT_ICONS ? c.look.layout : MENU_LAYOUT_LIST,
    in_folder: false, nrows: 0, ntop: 0, hl: 0, top: 0, row: [],
    default_idx: defaultIdx >= 0 && defaultIdx < n ? defaultIdx : -1,
    running_idx: runningIdx >= 0 && runningIdx < n ? runningIdx : -1,
    counting: false, remaining_ms: 0, lib_n: 0, lib_more: false, lib_failed: false, lib_total: 0, lib_cap: 0,
    fetch: -1, fetch_pct: -1, fetch_keep: false, fetch_failed: false,
  };
  const hidden = (i: number) => {
    const it = itemFor(c, ents[i]);
    return !!it && (it.flags & FLAG_HIDDEN) !== 0 && i !== m.default_idx && i !== m.running_idx;
  };
  for (let i = 0; i < n; i++) if (!hidden(i)) m.row.push(i);
  m.nrows = m.ntop = m.row.length;
  let hl = -1, def = -1;
  for (let r = 0; r < m.nrows; r++) {
    if (m.row[r] === start) hl = r;
    if (m.row[r] === m.default_idx) def = r;
  }
  m.hl = hl >= 0 ? hl : def >= 0 ? def : 0;
  const vis = menuVisible(m);
  m.top = m.hl >= vis ? m.hl - vis + 1 : 0;
  const secs = c ? c.countdown : COUNTDOWN_DEF;
  m.remaining_ms = secs * 1000;
  m.counting = secs > 0 && m.nrows > 0;
  if (folder) {
    m.lib = folder.lib;
    m.lib_cap = Math.max(0, Math.min(folder.cap, 0xffff));
    m.lib_more = true;
    m.row.push(ROW_FOLDER);
    m.nrows = m.ntop = m.row.length;
  }
  return m;
}

// ---------------------------------------------------------------------------------------------------
// menu_render.c

type Ctx = { p: Uint16Array };

function putPixel(c: Ctx, x: number, y: number, col: number) {
  if (x < 0 || x >= MENU_SCREEN_W || y < 0 || y >= MENU_SCREEN_H) return;
  const bit = 0x8000 >>> (x & 15), i = y * LINE_WORDS + (x >> 4);
  c.p[i] = col & 1 ? c.p[i] | bit : c.p[i] & ~bit;
  c.p[i + MENU_PLANE_WORDS] = col & 2 ? c.p[i + MENU_PLANE_WORDS] | bit : c.p[i + MENU_PLANE_WORDS] & ~bit;
}

function fill(c: Ctx, x: number, y: number, w: number, h: number, col: number) {
  if (x < 0) { w += x; x = 0; }
  if (y < 0) { h += y; y = 0; }
  if (x + w > MENU_SCREEN_W) w = MENU_SCREEN_W - x;
  if (y + h > MENU_SCREEN_H) h = MENU_SCREEN_H - y;
  if (w <= 0) return;
  for (let yy = y; yy < y + h; yy++) {
    for (let wd = x >> 4; wd <= (x + w - 1) >> 4; wd++) {
      const lo = wd * 16 > x ? wd * 16 : x, hi = wd * 16 + 16 < x + w ? wd * 16 + 16 : x + w;
      const mask = (0xffff >>> (lo - wd * 16)) & ~(0xffff >>> (hi - wd * 16)) & 0xffff;
      const i = yy * LINE_WORDS + wd;
      c.p[i] = col & 1 ? c.p[i] | mask : c.p[i] & ~mask;
      c.p[i + MENU_PLANE_WORDS] = col & 2 ? c.p[i + MENU_PLANE_WORDS] | mask : c.p[i + MENU_PLANE_WORDS] & ~mask;
    }
  }
}

function bevel(c: Ctx, x: number, y: number, w: number, h: number, t: number) {
  fill(c, x, y, w, t, COL_WHITE);
  fill(c, x, y, t, h, COL_WHITE);
  fill(c, x, y + h - t, w, t, COL_BLACK);
  fill(c, x + w - t, y, t, h, COL_BLACK);
}

/** A character's byte: its char code, '?' past Latin-1. */
const byteOf = (s: string, i: number) => { const v = s.charCodeAt(i); return v > 0xff ? 0x3f : v; };
const strLen = (s: string, max: number) => Math.min(s.length, max);

function text(c: Ctx, x: number, y: number, s: string, n: number, col: number, clip0: number, clip1: number): number {
  for (let i = 0; i < n; i++, x += CHAR_W) {
    const ch = byteOf(s, i);
    for (let r = 0; r < 8; r++) {
      const g = menuFont8Row(ch, r);
      for (let b = 0; b < 8; b++) if (g & (0x80 >> b) && x + b >= clip0 && x + b < clip1) putPixel(c, x + b, y + r, col);
    }
  }
  return x;
}

const lineText = (c: Ctx, x: number, y: number, s: string, max: number, col: number) =>
  text(c, x, y, s, strLen(s, max), col, 0, MENU_SCREEN_W);

const MARK_DEFAULT = [0x20, 0x20, 0xf8, 0x70, 0x70, 0xd8, 0x88, 0x00];
const MARK_RUNNING = [0x40, 0x60, 0x70, 0x78, 0x70, 0x60, 0x40, 0x00];
const MARK_FOLDER = [0x00, 0x70, 0x88, 0xfe, 0x82, 0x82, 0xfe, 0x00];
const MARK_BACK = [0x04, 0x0c, 0x1c, 0x3c, 0x1c, 0x0c, 0x04, 0x00];

function mark(c: Ctx, x: number, y: number, bm: number[], col: number) {
  for (let r = 0; r < 8; r++) for (let b = 0; b < 8; b++) if (bm[r] & (0x80 >> b)) putPixel(c, x + b, y + r, col);
}

const TEXT_DY = 1;
const MIDDOT = '·';

const shows = (m: MenuModel, what: number) => ((m.c ? m.c.look.show & SHOW_ALL : SHOW_ALL) & what) !== 0;

function drawRow(c: Ctx, m: MenuModel, r: number, row: number) {
  const y = ROW_Y + r * ROW_H;
  const hl = row === m.hl;
  const fg = hl ? COL_WHITE : COL_BLACK;
  fill(c, ROW_X, y, ROW_W, ROW_H, hl ? COL_BLUE : COL_BG);
  const kind = rowKind(m, row);
  if (kind === RK_FOLDER) mark(c, MARK_X, y + TEXT_DY, MARK_FOLDER, fg);
  else if (kind === RK_BACK) mark(c, MARK_X, y + TEXT_DY, MARK_BACK, fg);
  else if (rowIsDefault(m, row)) mark(c, MARK_X, y + TEXT_DY, MARK_DEFAULT, fg);
  else if (rowIsRunning(m, row)) mark(c, MARK_X, y + TEXT_DY, MARK_RUNNING, fg);
  const name = rowName(m, row);
  let note = rowNote(m, row);
  if (!m.in_folder && !shows(m, SHOW_NOTES)) note = '';
  const nn = strLen(name, NAME_MAX), nl = strLen(note, NOTE_MAX);
  text(c, NAME_X, y + TEXT_DY, name, nn, fg, NAME_X, NOTE_X);
  text(c, ROW_X + ROW_W - nl * CHAR_W, y + TEXT_DY, note, nl, fg, NOTE_X, ROW_X + ROW_W);
}

function drawArrow(c: Ctx, y: number, up: boolean) {
  bevel(c, ARROW_X, y, ARROW_W, ARROW_H, 2);
  for (let r = 0; r < 6; r++) {
    const w = 2 + 2 * r, yy = up ? y + 7 + r : y + ARROW_H - 8 - r;
    fill(c, ARROW_X + (ARROW_W - w) / 2, yy, w, 1, COL_BLACK);
  }
}

function drawScroller(c: Ctx, m: MenuModel) {
  drawArrow(c, ARROW_UP_Y, true);
  drawArrow(c, ARROW_DOWN_Y, false);
  fill(c, ARROW_X, SLIDER_Y, ARROW_W, 1, COL_BLACK);
  fill(c, ARROW_X, SLIDER_Y, 1, SLIDER_H, COL_BLACK);
  fill(c, ARROW_X, SLIDER_Y + SLIDER_H - 1, ARROW_W, 1, COL_WHITE);
  fill(c, ARROW_X + ARROW_W - 1, SLIDER_Y, 1, SLIDER_H, COL_WHITE);
  const [ky, kh] = slider(m);
  const y0 = ky < SLIDER_Y + 1 ? SLIDER_Y + 1 : ky;
  const y1 = ky + kh > SLIDER_Y + SLIDER_H - 1 ? SLIDER_Y + SLIDER_H - 1 : ky + kh;
  bevel(c, ARROW_X + 2, y0, ARROW_W - 4, y1 - y0, 2);
}

function drawButton(c: Ctx, y: number, label: string) {
  bevel(c, BTN_X, y, BTN_W, BTN_H, 2);
  const n = strLen(label, 14);
  text(c, BTN_X + Math.trunc((BTN_W - n * CHAR_W) / 2), y + (BTN_H - 8) / 2, label, n, COL_BLACK, BTN_X + 2, BTN_X + BTN_W - 2);
}

function drawFetch(c: Ctx, m: MenuModel, x: number, y: number) {
  const name = m.lib ? m.lib[m.fetch].name : '';
  x = lineText(c, x, y, 'Fetching ', 9, COL_BLACK);
  x = lineText(c, x, y, name || 'Kickstart', NAME_MAX, COL_BLACK);
  x = m.fetch_keep ? lineText(c, x, y, ' to keep...', 11, COL_BLACK) : lineText(c, x, y, ' over Wi-Fi...', 14, COL_BLACK);
  if (m.fetch_pct >= 0) {
    const p = m.fetch_pct;
    let d = ' ';
    if (p >= 100) d += '1';
    if (p >= 10) d += String(Math.trunc(p / 10) % 10);
    d += String(p % 10) + '%';
    x = text(c, x, y, d, d.length, COL_BLACK, 0, MENU_SCREEN_W);
  }
  lineText(c, x, y, ` ${MIDDOT} Esc cancel`, 14, COL_BLACK);
}

function drawPosition(c: Ctx, m: MenuModel, x: number, y: number): number {
  if (!m.nrows) return lineText(c, x, y, 'Waiting', 7, COL_BLACK);
  if (rowKind(m, m.hl) === RK_FOLDER) return lineText(c, x, y, 'ROM: folder', 11, COL_BLACK);
  const images = m.ntop - (m.lib ? 1 : 0);
  const d = `ROM ${m.hl + 1} of ${images}`;
  return text(c, x, y, d, d.length, COL_BLACK, 0, MENU_SCREEN_W);
}

function drawStatus(c: Ctx, m: MenuModel) {
  let x = STATUS_X;
  const y = STATUS_Y + TEXT_DY, secs = countdownSecs(m), icons = menuIcons(m);
  if (m.fetch >= 0) { drawFetch(c, m, x, y); return; }
  if (m.fetch_failed) {
    x = lineText(c, x, y, 'Fetch failed', 12, COL_BLACK);
  } else if (secs > 0) {
    x = lineText(c, x, y, 'Boots in ', 9, COL_BLACK);
    const d = String(secs % 100);   // the C writes at most two digits (the countdown is at most 60 s)
    x = text(c, x, y, d, d.length, COL_BLACK, 0, MENU_SCREEN_W);
    x = lineText(c, x, y, ' s', 2, COL_BLACK);
  } else if (icons) {
    x = drawPosition(c, m, x, y);
  } else {
    x = lineText(c, x, y, 'Waiting', 7, COL_BLACK);
  }
  x = lineText(c, x, y, icons ? ` ${MIDDOT} Left/Right choose ${MIDDOT} Return boot` : ` ${MIDDOT} Up/Down choose ${MIDDOT} Return boot`, 40, COL_BLACK);
  if (rowFetchable(m)) x = lineText(c, x, y, ` once ${MIDDOT} K keep`, 15, COL_BLACK);
  if (m.in_folder) lineText(c, x, y, ` ${MIDDOT} Esc back`, 11, COL_BLACK);
}

function drawHint(c: Ctx, m: MenuModel) {
  const y = HINT_Y + TEXT_DY;
  const keys = `Esc cancel ${MIDDOT} D default ${MIDDOT} 1-9 pick`;
  const n = keys.length, kx = HINT_X + HINT_W - n * CHAR_W;
  if (m.running_idx >= 0) {
    const x = lineText(c, HINT_X, y, 'Running: ', 9, COL_BLACK);
    const room = Math.trunc((kx - 2 * CHAR_W - x) / CHAR_W);
    lineText(c, x, y, entryNameOf(m, m.running_idx), room < NAME_MAX ? room : NAME_MAX, COL_BLACK);
  }
  lineText(c, kx, y, keys, n, COL_BLACK);
}

// ---- the icon layout

function chipLabel(e: MenuEntry): string {
  if (!e.kick) return 'ROM';
  let k = kickstartName(e.ver, e.rev);
  if (k) {
    if (k.startsWith('Kickstart ')) k = k.slice(10);
    return k.slice(0, 6);
  }
  return `${e.ver}.${e.rev}`.slice(0, 6);
}

function drawChip(c: Ctx, x: number, y: number, e: MenuEntry) {
  for (let k = 0; k < 8; k++) {
    fill(c, x + 4 + 8 * k, y, 4, 6, COL_WHITE);
    fill(c, x + 4 + 8 * k, y + CHIP_H - 6, 4, 6, COL_WHITE);
  }
  fill(c, x, y + 6, CHIP_W, CHIP_H - 12, COL_BLACK);
  fill(c, x, y + 16, 2, 8, COL_BG);
  fill(c, x + 2, y + 17, 1, 6, COL_BG);
  fill(c, x + 3, y + 18, 1, 4, COL_BG);
  fill(c, x + 8, y + 13, 48, 14, COL_BG);
  const l = chipLabel(e);
  text(c, x + 8 + Math.trunc((48 - l.length * CHAR_W) / 2), y + 16, l, l.length, COL_BLACK, x + 8, x + 56);
}

function drawFolderIcon(c: Ctx, x: number, y: number) {
  fill(c, x + 2, y + 4, 24, 8, COL_BLACK);
  fill(c, x + 4, y + 6, 20, 4, COL_WHITE);
  fill(c, x, y + 9, CHIP_W, CHIP_H - 9, COL_BLACK);
  fill(c, x + 2, y + 11, CHIP_W - 4, CHIP_H - 13, COL_WHITE);
  fill(c, x + 2, y + 17, CHIP_W - 4, 2, COL_BLACK);
}

/** split_name: [first line's length, where the second starts, its length]. */
function splitName(s: string): [number, number, number] {
  const n = strLen(s, NAME_MAX), w = ICON_NAME_CHARS;
  if (n <= w) return [n, 0, 0];
  let br = -1;
  for (let i = w; i > 0; i--) if (s[i] === ' ') { br = i; break; }
  let n1: number, s2: number;
  if (br > 0) { n1 = br; s2 = br + 1; } else { n1 = w; s2 = w; }
  while (s2 < n && s[s2] === ' ') s2++;
  const n2 = n - s2 < w ? n - s2 : w;
  while (n1 > 0 && s[n1 - 1] === ' ') n1--;
  return [n1, s2, n2];
}

function drawCell(c: Ctx, m: MenuModel, i: number, row: number) {
  const x = CELL_X + i * CELL_W, y = CELL_Y;
  const hl = row === m.hl;
  const kind = rowKind(m, row);
  if (hl) {
    const t = ICON_FRAME;
    fill(c, x, y, CELL_W, t, COL_BLUE);
    fill(c, x, y + CELL_H - t, CELL_W, t, COL_BLUE);
    fill(c, x, y, t, CELL_H, COL_BLUE);
    fill(c, x + CELL_W - t, y, t, CELL_H, COL_BLUE);
  }
  if (kind === RK_FOLDER) drawFolderIcon(c, x + CHIP_DX, y + CHIP_DY);
  else drawChip(c, x + CHIP_DX, y + CHIP_DY, m.e[m.row[row]]);
  const mx = x + ICON_MARK_DX, my = y + ICON_MARK_DY;
  if (rowIsDefault(m, row)) mark(c, mx, my, MARK_DEFAULT, COL_BLACK);
  else if (rowIsRunning(m, row)) mark(c, mx, my, MARK_RUNNING, COL_BLACK);
  const name = rowName(m, row);
  const [n1, s2, n2] = splitName(name);
  for (let l = 0; l < 2; l++) {
    const s = l ? name.slice(s2) : name;
    const n = l ? n2 : n1, ly = y + ICON_NAME_DY + l * ROW_H;
    if (!n) continue;
    const tx = x + Math.trunc((CELL_W - n * CHAR_W) / 2);
    if (hl) fill(c, tx - 2, ly, n * CHAR_W + 4, ROW_H, COL_BLUE);
    text(c, tx, ly + TEXT_DY, s, n, hl ? COL_WHITE : COL_BLACK, x + ICON_FRAME, x + CELL_W - ICON_FRAME);
  }
}

function drawIArrow(c: Ctx, x: number, left: boolean) {
  bevel(c, x, IARROW_Y, IARROW_W, IARROW_H, 2);
  for (let k = 0; k < 5; k++) {
    const h = 2 + 2 * k, xx = left ? x + 4 + k : x + IARROW_W - 5 - k;
    fill(c, xx, IARROW_Y + (IARROW_H - h) / 2, 1, h, COL_BLACK);
  }
}

function drawIButton(c: Ctx, x: number, label: string) {
  bevel(c, x, IBTN_Y, BTN_W, BTN_H, 2);
  const n = strLen(label, 14);
  text(c, x + Math.trunc((BTN_W - n * CHAR_W) / 2), IBTN_Y + (BTN_H - 8) / 2, label, n, COL_BLACK, x + 2, x + BTN_W - 2);
}

function drawIcons(c: Ctx, m: MenuModel) {
  for (let i = 0; i < ICONS_VISIBLE && m.top + i < m.nrows; i++) drawCell(c, m, i, m.top + i);
  if (moreAbove(m)) drawIArrow(c, IARROW_LEFT_X, true);
  if (moreBelow(m)) drawIArrow(c, IARROW_RIGHT_X, false);
  drawIButton(c, IBTN_BOOT_X, 'Boot');
  drawIButton(c, IBTN_DEFAULT_X, 'Set default');
  drawIButton(c, IBTN_CANCEL_X, 'Cancel');
}

/** menu_render_full: the whole screen. title: null or '' = "wifirom". Writes into `planes` when given. */
export function menuRender(m: MenuModel, title: string | null, planes: Uint16Array = new Uint16Array(MENU_PLANES_WORDS)): Uint16Array {
  const c: Ctx = { p: planes };
  fill(c, 0, 0, MENU_SCREEN_W, MENU_SCREEN_H, COL_BG);
  fill(c, 0, TITLE_Y, TITLE_W, TITLE_H, COL_BLUE);
  const t = title || TITLE_DEF;
  const tn = strLen(t, TITLE_MAX);
  text(c, 8, TITLE_Y + (TITLE_H - 8) / 2, t, tn, COL_WHITE, 8, 8 + TITLE_MAX * CHAR_W);
  const right = 'Boot ROM menu';
  lineText(c, TITLE_W - 8 - right.length * CHAR_W, TITLE_Y + (TITLE_H - 8) / 2, right, right.length, COL_WHITE);
  if (menuIcons(m)) {
    drawIcons(c, m);
  } else {
    bevel(c, LIST_X, LIST_Y, LIST_W, LIST_H, 2);
    for (let r = 0; r < ROWS_VISIBLE && m.top + r < m.nrows; r++) drawRow(c, m, r, m.top + r);
    if (scrollable(m)) drawScroller(c, m);
    drawButton(c, BTN_BOOT_Y, 'Boot');
    drawButton(c, BTN_DEFAULT_Y, 'Set default');
    drawButton(c, BTN_CANCEL_Y, 'Cancel');
  }
  drawStatus(c, m);
  if (shows(m, SHOW_HINTS)) drawHint(c, m);
  return planes;
}

/** The planes as the Amiga's bus reads them: every word big-endian, plane 0 then plane 1 (32,000 bytes). */
export function planesBytes(planes: Uint16Array): Uint8Array {
  const b = new Uint8Array(planes.length * 2);
  for (let i = 0; i < planes.length; i++) { b[2 * i] = planes[i] >> 8; b[2 * i + 1] = planes[i] & 0xff; }
  return b;
}

/**
 * The screen in colours, 640x200 RGBA (an ImageData's data): pixel (x, y) is colours[n], n its two plane bits, each
 * 12-bit $RGB channel times 17 (as the Amiga shows it). Hires pixels are tall: show it at 640x400.
 */
export function menuRgba(planes: Uint16Array, colours: readonly number[], out = new Uint8ClampedArray(MENU_SCREEN_W * MENU_SCREEN_H * 4)): Uint8ClampedArray {
  const rgb = colours.map((v) => [((v >> 8) & 15) * 17, ((v >> 4) & 15) * 17, (v & 15) * 17]);
  for (let y = 0; y < MENU_SCREEN_H; y++) {
    for (let x = 0; x < MENU_SCREEN_W; x++) {
      const i = y * LINE_WORDS + (x >> 4), bit = 0x8000 >>> (x & 15);
      const n = (planes[i] & bit ? 1 : 0) | (planes[i + MENU_PLANE_WORDS] & bit ? 2 : 0);
      const o = (y * MENU_SCREEN_W + x) * 4, [r, g, b] = rgb[n];
      out[o] = r; out[o + 1] = g; out[o + 2] = b; out[o + 3] = 255;
    }
  }
  return out;
}
