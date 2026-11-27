// The ROM card's Arrange draft: a new menu order and default, pending until "Save to adapter" sends one `arrange`
// job. Pure and client-safe. Images are identified by crc + size (indices shift as images come and go).
import type { RomState } from './state';

export type RomRef = { crc: string; size: number };

/**
 * `order` and `default` are what the arrange job carries. `base` is the reported list the draft was made from, so
 * `reconcile` can tell the board changing under the draft from the person changing the draft.
 */
export type ArrangeDraft = { order: RomRef[]; default: RomRef | null; base: { order: RomRef[]; default: RomRef | null } };

const refOf = (i: { crc: string; size: number }): RomRef => ({ crc: i.crc, size: i.size });
const same = (a: RomRef | null, b: RomRef | null) => a === b || (!!a && !!b && a.crc === b.crc && a.size === b.size);
const sameList = (a: RomRef[], b: RomRef[]) => a.length === b.length && a.every((r, i) => same(r, b[i]));

function reported(state: RomState): { order: RomRef[]; default: RomRef | null } {
  const order = state.images.map(refOf);
  return { order, default: order[state.default] ?? null };
}

export function draftFrom(state: RomState): ArrangeDraft {
  const r = reported(state);
  return { order: r.order, default: r.default, base: r };
}

/** Move the entry at `from` to `to` (clamped to the list). Out of range `from`: unchanged. */
export function moveTo(d: ArrangeDraft, from: number, to: number): ArrangeDraft {
  if (from < 0 || from >= d.order.length) return d;
  const order = [...d.order];
  const [moved] = order.splice(from, 1);
  order.splice(Math.max(0, Math.min(to, order.length)), 0, moved);
  return { ...d, order };
}

/** ★ the entry at `i` of the draft's order. Out of range: unchanged. */
export function makeDefault(d: ArrangeDraft, i: number): ArrangeDraft {
  const r = d.order[i];
  return r ? { ...d, default: r } : d;
}

/** The draft says something the board does not: the blue bar shows. */
export function isDirty(d: ArrangeDraft, state: RomState): boolean {
  const r = reported(state);
  return !sameList(d.order, r.order) || !same(d.default, r.default);
}

/**
 * Keep the draft while the board still reports the list it was made from; null (drop it) once the reported images,
 * their order or the default changed under it -- someone else arranged, an add or remove landed, or the save itself
 * arrived (Review Focus 3).
 */
export function reconcile(d: ArrangeDraft, state: RomState): ArrangeDraft | null {
  const r = reported(state);
  return sameList(d.base.order, r.order) && same(d.base.default, r.default) ? d : null;
}
