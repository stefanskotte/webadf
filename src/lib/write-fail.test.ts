import { describe, expect, it } from 'vitest';
import { describeWriteFail, writeFailSchema, WRITE_FAIL_SHOW_MS } from './write-fail';

const now = new Date('2026-12-20T20:00:00Z');

describe('writeFail', () => {
  it('takes what the firmware sends, at its widest', () => {
    expect(writeFailSchema.parse({ n: 65535, track: 159, why: 'wrong-track' })).toEqual({ n: 65535, track: 159, why: 'wrong-track' });
    expect(writeFailSchema.safeParse({ n: 0, track: 1, why: 'partial' }).success).toBe(false);
    expect(writeFailSchema.safeParse({ n: 1, track: 1, why: 'none' }).success).toBe(false);
  });

  it('says how many, where, why, and what to do', () => {
    expect(describeWriteFail({ count: 2, track: 133, why: 'partial', at: now }, now)).toBe(
      '2 disk writes were lost since the board last started, the newest on track 133 (cylinder 66, side 1): '
      + 'not every sector could be read back. The Amiga was not told, so check the files saved then.');
    expect(describeWriteFail({ count: 1, track: 0, why: 'queue', at: now }, now))
      .toMatch(/^A disk write was lost .* track 0 \(cylinder 0, side 0\): too many writes were waiting\./);
  });

  it('a reason this server does not know still shows the loss', () => {
    expect(describeWriteFail({ count: 1, track: 5, why: 'later', at: now }, now)).toContain('could not tell why');
  });

  it('is quiet with nothing lost, and after a week', () => {
    expect(describeWriteFail({ count: null, track: null, why: null, at: null }, now)).toBeNull();
    const old = new Date(now.getTime() - WRITE_FAIL_SHOW_MS - 1);
    expect(describeWriteFail({ count: 1, track: 5, why: 'partial', at: old }, now)).toBeNull();
  });
});
