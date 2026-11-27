import { describe, it, expect } from 'vitest';
import { draftFrom, isDirty, makeDefault, moveTo, reconcile } from './arrange';
import type { RomState } from './state';

const img = (crc: string, size: 262144 | 524288 = 524288) => ({ crc, size, ver: 40, rev: 63 });
const state = (over: Partial<RomState> = {}): RomState => ({
  bus: 16, adapters: ['ok'], free: 1_000_000, running: 0, default: 1,
  images: [img('aaaaaaaa'), img('bbbbbbbb', 262144), img('cccccccc')],
  jobAck: 0, job: null, ...over,
});
const ref = (crc: string, size: number = 524288) => ({ crc, size });

describe('draftFrom', () => {
  it('takes the reported menu order and default', () => {
    const d = draftFrom(state());
    expect(d.order).toEqual([ref('aaaaaaaa'), ref('bbbbbbbb', 262144), ref('cccccccc')]);
    expect(d.default).toEqual(ref('bbbbbbbb', 262144));
  });
  it('a default index past the list is no default', () => {
    expect(draftFrom(state({ default: 7 })).default).toBeNull();
    expect(draftFrom(state({ images: [] })).order).toEqual([]);
  });
});

describe('moveTo', () => {
  it('moves one entry and keeps the rest in order', () => {
    const d = draftFrom(state());
    expect(moveTo(d, 2, 0).order.map((r) => r.crc)).toEqual(['cccccccc', 'aaaaaaaa', 'bbbbbbbb']);
    expect(moveTo(d, 0, 2).order.map((r) => r.crc)).toEqual(['bbbbbbbb', 'cccccccc', 'aaaaaaaa']);
  });
  it('does not change the draft it was given, nor the default', () => {
    const d = draftFrom(state());
    const m = moveTo(d, 2, 0);
    expect(d.order.map((r) => r.crc)).toEqual(['aaaaaaaa', 'bbbbbbbb', 'cccccccc']);
    expect(m.default).toEqual(d.default);
  });
  it('out of range or the same place is the same order', () => {
    const d = draftFrom(state());
    expect(moveTo(d, 1, 1).order).toEqual(d.order);
    expect(moveTo(d, 5, 0).order).toEqual(d.order);
    expect(moveTo(d, 0, 9).order.map((r) => r.crc)).toEqual(['bbbbbbbb', 'cccccccc', 'aaaaaaaa']);
  });
});

describe('makeDefault', () => {
  it('sets the default to the entry at i in the draft order', () => {
    const d = moveTo(draftFrom(state()), 2, 0);
    expect(makeDefault(d, 0).default).toEqual(ref('cccccccc'));
    expect(makeDefault(d, 9).default).toEqual(d.default);
  });
});

describe('isDirty', () => {
  it('false for a fresh draft, true after a move or a new default, false again when moved back', () => {
    const s = state();
    const d = draftFrom(s);
    expect(isDirty(d, s)).toBe(false);
    expect(isDirty(moveTo(d, 0, 1), s)).toBe(true);
    expect(isDirty(makeDefault(d, 2), s)).toBe(true);
    expect(isDirty(moveTo(moveTo(d, 0, 1), 1, 0), s)).toBe(false);
    expect(isDirty(makeDefault(d, 1), s)).toBe(false);
  });
});

describe('reconcile', () => {
  it('keeps the draft while the board reports what it was made from', () => {
    const s = state();
    const d = makeDefault(moveTo(draftFrom(s), 2, 0), 0);
    expect(reconcile(d, state())).toEqual(d);
    // what the board reports beyond the list does not matter
    expect(reconcile(d, state({ free: 5, jobAck: 3, running: 2 }))).toEqual(d);
  });
  it('drops the draft when the reported default changed under it', () => {
    const d = moveTo(draftFrom(state()), 2, 0);
    expect(reconcile(d, state({ default: 0 }))).toBeNull();
  });
  it('drops the draft when an image was added or removed', () => {
    const d = moveTo(draftFrom(state()), 2, 0);
    expect(reconcile(d, state({ images: [img('aaaaaaaa'), img('bbbbbbbb', 262144)] }))).toBeNull();
    expect(reconcile(d, state({ images: [...state().images, img('dddddddd')] }))).toBeNull();
  });
  it('drops the draft when the board reports a new order (it was saved, or changed elsewhere)', () => {
    const d = moveTo(draftFrom(state()), 2, 0);
    const saved = state({ images: [img('cccccccc'), img('aaaaaaaa'), img('bbbbbbbb', 262144)], default: 2 });
    expect(reconcile(d, saved)).toBeNull();
  });
});
