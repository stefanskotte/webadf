// The 0064 backfill names the official Kickstarts by crc32, generated from known-roms.ts: the two must agree, bus for bus.
import { readFileSync } from 'node:fs';
import { describe, expect, it } from 'vitest';
import { KNOWN_ROMS } from './known-roms';

const sql = readFileSync('drizzle/0064_rom_bus_confirmed.sql', 'utf8');
const group = (bus: 16 | 32) => {
  const m = new RegExp(`SET "bus" = ${bus}, "bus_confirmed" = true WHERE "crc32" IN \\(([^)]*)\\)`).exec(sql);
  return m ? [...m[1].matchAll(/'([0-9a-f]{8})'/g)].map((x) => x[1]).sort() : null;
};
const known = (bus: 16 | 32) => Object.entries(KNOWN_ROMS).filter(([, v]) => v.bus === bus).map(([k]) => k).sort();

describe('0064_rom_bus_confirmed backfill', () => {
  it('adds bus_confirmed, false by default', () => {
    expect(sql).toContain('ALTER TABLE "roms" ADD COLUMN "bus_confirmed" boolean DEFAULT false NOT NULL;');
  });
  it('confirms exactly the 32-bit and the 16-bit official Kickstarts of KNOWN_ROMS', () => {
    expect(group(32)).toEqual(known(32));
    expect(group(16)).toEqual(known(16));
    expect(known(32).length + known(16).length).toBe(Object.keys(KNOWN_ROMS).length);
  });
});
