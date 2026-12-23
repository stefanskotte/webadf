import { describe, expect, it } from 'vitest';
import { describeJoinFail, joinFailSchema, JOIN_FAIL_SHOW_MS, type StoredJoinFail } from './join-fail';

const now = new Date('2026-12-23T20:00:00Z');
// The firmware's own string (test_join_log.c a_refused_start).
const WIRE = '{"n":3,"s":131,"page":true,"nets":[{"ssid":"77617966617274","n":2,"why":"timeout","at":"keys"},'
  + '{"ssid":"536b6f7474656e73","n":1,"why":"not-found","at":"air"}]}';
const stored = (over: Partial<StoredJoinFail> = {}): StoredJoinFail =>
  ({ ...joinFailSchema.parse(JSON.parse(WIRE)), seenAt: now.toISOString(), ...over });

describe('joinFail', () => {
  it('takes what the firmware sends and refuses what it cannot send', () => {
    expect(joinFailSchema.parse(JSON.parse(WIRE)).nets).toHaveLength(2);
    expect(joinFailSchema.safeParse({ n: 0, s: 1, page: false, nets: [] }).success).toBe(false);
    expect(joinFailSchema.safeParse({ n: 1, s: 1, page: false, nets: [{ ssid: 'zz', n: 1, why: 'timeout', at: 'air' }] }).success).toBe(false);
  });
  it('names each network, how often and why', () => {
    expect(describeJoinFail(stored(), now)).toBe('Wi-Fi trouble: it took the board 2 minutes to get online, and it '
      + 'opened its setup page. wayfart failed 2 times (last time it let the board in but never finished the key '
      + 'exchange, as a router does that still holds the board\u2019s old connection); Skottens failed once (last time it was not in range).');
  });
  it('is quiet for a start that only needed another try, and after a week', () => {
    expect(describeJoinFail(null, now)).toBeNull();
    expect(describeJoinFail(stored({ page: false, n: 2 }), now)).toBeNull();
    expect(describeJoinFail(stored({ page: false, n: 3 }), now)).not.toBeNull();
    expect(describeJoinFail(stored({ seenAt: new Date(+now - JOIN_FAIL_SHOW_MS - 1).toISOString() }), now)).toBeNull();
  });
});
