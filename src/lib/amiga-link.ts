// One Amiga, two boards (docs/superpowers/specs/2026-11-30-romnet-design.md, phase 5, rule 2): a WiFiFloppy and a
// wifirom the person said are on the same Amiga. Transfer answers one board at a time, so one of the pair serves it
// (NET: browse and write, sends) and the other stands back (`xfer.standby` in its poll: it lets go of Transfer).
import { and, eq, inArray, or, sql } from 'drizzle-orm';
import type { Db } from '@/db';
import { devices } from '@/db/schema/devices';
import { isOnline } from '@/lib/device-state';
import { asDeviceKind, isRomOnly } from '@/lib/device-kind';

import { asLinkPrefer, type LinkPrefer } from '@/lib/amiga-link-words';
export { LINK_PREFERS, asLinkPrefer, type LinkPrefer } from '@/lib/amiga-link-words';

export type LinkSide = { id: string; kind: string; online: boolean; rx: string | null };

/**
 * Which board of a linked pair serves the Amiga. The preferred one ('auto': the wifirom, romnet being the faster link,
 * ~100 KB/s against PaulaNET's ~47) unless it can't and the other can: offline, or Transfer not connected to it while it
 * is to the other (a board that doesn't stand back, e.g. a floppy before standby, may hold Transfer's one connection).
 */
export function servingBoard(a: LinkSide, b: LinkSide, prefer: LinkPrefer): string {
  const want = prefer === 'auto' ? 'rom' : prefer;
  const [first, second] = a.kind === want ? [a, b] : b.kind === want ? [b, a] : [a, b];
  const holds = (s: LinkSide) => s.online && s.rx === 'c';
  if (!first.online && second.online) return second.id;
  if (!holds(first) && holds(second)) return second.id;
  return first.id;
}

/** The words for the pair's row: "via wifirom; Bench standing by". */
export const linkWords = (servingName: string, otherName: string) => `via ${servingName}; ${otherName} standing by`;

export type LinkRow = { id: string; name: string; kind: string; lastSeenAt: Date | null; sendRx: string | null; sameAmigaAs: string | null; linkPrefer: string };
const sideOf = (r: LinkRow, now: number): LinkSide => ({ id: r.id, kind: r.kind, online: isOnline(r.lastSeenAt, now), rx: r.sendRx });

/** For one board: whether it stands back now (its pair is served by the other), and the other board. */
export async function standbyOf(db: Db, deviceId: string, now = Date.now()): Promise<{ standby: boolean; other: LinkRow | null }> {
  const sel = { id: devices.id, name: devices.name, kind: devices.kind, lastSeenAt: devices.lastSeenAt, sendRx: devices.sendRx,
    sameAmigaAs: devices.sameAmigaAs, linkPrefer: devices.linkPrefer };
  const [me] = await db.select(sel).from(devices).where(eq(devices.id, deviceId));
  if (!me?.sameAmigaAs) return { standby: false, other: null };
  const [other] = await db.select(sel).from(devices).where(and(eq(devices.id, me.sameAmigaAs), eq(devices.sameAmigaAs, me.id)));
  if (!other) return { standby: false, other: null };
  return { standby: servingBoard(sideOf(me, now), sideOf(other, now), asLinkPrefer(me.linkPrefer)) !== me.id, other };
}

/**
 * Links a wifirom (romId) and a floppy (floppyId, or null to unlink) of one org as one Amiga, with the link preferred.
 * Either board's earlier partner is let go. Both boards' send cursors move, so their polls carry the new standing.
 * False when the boards aren't this org's, or aren't one of each kind.
 */
export async function linkBoards(db: Db, orgId: string, romId: string, floppyId: string | null, prefer: LinkPrefer): Promise<boolean> {
  return db.transaction(async (tx) => {
    const ids = floppyId ? [romId, floppyId] : [romId];
    const rows = await tx.select({ id: devices.id, kind: devices.kind, sameAmigaAs: devices.sameAmigaAs }).from(devices)
      .where(and(eq(devices.orgId, orgId), inArray(devices.id, ids)));
    const rom = rows.find((r) => r.id === romId), floppy = floppyId ? rows.find((r) => r.id === floppyId) : null;
    // One of each ONLY kind: a combined board (device-kind.ts) is one Amiga's both boards already, never linked.
    if (!rom || !isRomOnly(rom.kind) || (floppyId && (!floppy || asDeviceKind(floppy.kind) !== 'floppy'))) return false;
    // let go of earlier partners (of either board), and anything pointing at these two
    const touched = new Set<string>(ids);
    for (const r of rows) if (r.sameAmigaAs) touched.add(r.sameAmigaAs);
    await tx.update(devices).set({ sameAmigaAs: null, linkPrefer: 'auto', sendVersion: sql`${devices.sendVersion} + 1` })
      .where(and(eq(devices.orgId, orgId), or(inArray(devices.id, [...touched]), inArray(devices.sameAmigaAs, ids))));
    if (floppyId) {
      await tx.update(devices).set({ sameAmigaAs: floppyId, linkPrefer: prefer }).where(eq(devices.id, romId));
      await tx.update(devices).set({ sameAmigaAs: romId, linkPrefer: prefer }).where(eq(devices.id, floppyId));
    }
    return true;
  });
}
