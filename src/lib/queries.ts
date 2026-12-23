import { sql, desc, asc, eq, and, or, inArray, type SQL } from 'drizzle-orm';
import type { StoredLastBoot } from '@/lib/last-boot';
import { alias } from 'drizzle-orm/pg-core';
import { getDb } from '@/db';
import { games, disks, blobs, entitlements } from '@/db/schema/catalog';
import { devices } from '@/db/schema/devices';
import { collectionGames } from '@/db/schema/collections';
import { openretroEntries, openretroImages } from '@/db/schema/openretro';
import { pickCover, type CoverCandidate } from '@/lib/cover-pick';
import { effectiveCoverUrl } from '@/lib/cover-image';
import { kindFromSetName, pickKind } from '@/lib/game-kind';
import { tosecEntries } from '@/db/schema/tosec';
import { orgFilter } from '@/db/scope';
import { getGameDemozoo, demozooCovers, type GameDemozoo } from '@/lib/demozoo/queries';
import type { ImageFormat } from '@/lib/disk-format';
import { asSecondDriveMode, SECOND_DRIVE_NET_FW, type SecondDriveMode } from '@/lib/second-drive';
import { asOrigDriveMode, type OrigDriveMode } from '@/lib/orig-drive';
import { isHdAdfSql } from '@/lib/disk-format-sql';
import { firmwareAtLeast } from '@/lib/firmware-version';
import { asBootDisk, BOOT_DISK_FW, type BootDisk } from '@/lib/boot-disk';
import { asDriveBase, type DriveBase } from '@/lib/drive-numbers';
import { listRecentRomJobs } from '@/lib/rom/jobs';
import { listRoms } from '@/lib/rom/library';
import type { RomState } from '@/lib/rom/state';
import type { RomMenuConfig } from '@/lib/rom/menu-config';
import type { RomJobView, RomRow } from '@/lib/rom/types';
import {
  NFC_ELEMENT_FIRMWARE, ROTATION_FIRMWARE, STATUS_ICON_FIRMWARE, stripHeadRecords,
} from '@/lib/display-layout';
import { DEFAULT_PREFS, type LibrarySort } from '@/lib/user-prefs-schema';
import { isLocal, deviceTitle, linkableGameId } from '@/lib/remote-hidden';
import { asDeviceKind, hasRom, FLOPPY_KINDS, type DeviceKind } from '@/lib/device-kind';

export interface GameListItem {
  id: string; title: string; year: number | null; publisher: string | null;
  diskCount: number; coverAssetId: string | null;
  /**
   * Made here rather than uploaded. The grid offers an inline volume rename
   * only for these: renaming rewrites the disk's bytes, and "which disk?" has
   * no answer on a multi-disk title.
   */
  authored: boolean;
  /**
   * Aggregated with min() like sha256Prefix, so it means something only where
   * a title has ONE disk -- which is exactly the authored case the inline
   * rename uses it for. Do not reach for it on a multi-disk title.
   */
  diskId: string | null;
  /**
   * The device that holds (has mounted, or is polling toward) this title's
   * disk -- set only for an authored title, the one case the grid offers a
   * rename. A held disk cannot be renamed until it is ejected there
   * (findHolder, src/lib/disk-holder.ts), and the card says so rather than
   * offering a field the server will refuse.
   */
  holderName: string | null;
  /**
   * Our own image route, or null when nothing has been enriched for this
   * game -- which is the MAJORITY case (OpenRetro recognises 4 of 61 real
   * disks), so the grid's gradient stays the normal appearance, not an
   * error state.
   */
  coverUrl: string | null;
  /**
   * 'Game' | 'Demo' | 'App' | 'Educational' | 'Coverdisk', from the TOSEC set
   * that recognised the disks -- or null, which is the case for over half a
   * real library (TOSEC matches 45.9% of the operator's archive).
   */
  kind: string | null;
  sizeBytes: number; sha256Prefix: string | null;
  /** Any of its disks is HD (HD spec §4.2): the table tags the size. */
  hasHd: boolean;
  /** Any of its disks is an HFE image: spec §4 draws an HFE title's disk grey. */
  hasHfe: boolean;
}

/**
 * `opts.collectionId`, when set, filters to one collection's members and
 * orders by their position in it, ignoring `opts.sort`. The unfiltered and
 * uncategorized paths order by `opts.sort` (libraryOrderBy), whose default --
 * newest added first, ties by id -- is the order a library has always had.
 * The branches are written out separately rather than sharing a partial
 * query builder chain.
 *
 * The collection id is NOT trusted from the caller here: every route reaches
 * this through listCollections (src/lib/collections.ts) first, which is
 * itself org-scoped, so an id belonging to another tenant never arrives as
 * opts.collectionId. The join added below carries no org_id predicate of its
 * own, because collection_games has no such column by design (D-4-5) --
 * collections.org_id is what scopes it, and that check already happened
 * upstream of this function.
 */
export async function listGames(
  orgId: string,
  opts: { limit?: number | null; offset?: number; collectionId?: string; uncategorized?: boolean; sort?: LibrarySort } = {},
): Promise<GameListItem[]> {
  // One page of the view (library paging, 2026-10-22): `limit` titles from `offset`; null is every title. The
  // default stays 200, the cap this list always had, for a caller that names no page.
  const page = <T extends { limit: (n: number) => T; offset: (n: number) => T }>(q: T): T => {
    const limited = opts.limit === null ? q : q.limit(opts.limit ?? 200);
    return opts.offset ? limited.offset(opts.offset) : limited;
  };
  const db = getDb();
  // The whole library and the inbox take the person's chosen sort (user
  // prefs, library.sort); a collection keeps its own hand-made order below.
  const order = libraryOrderBy(opts.sort ?? DEFAULT_PREFS.library.sort);

  if (opts.uncategorized) {
    // Titles in no collection at all -- the library's inbox. NOT EXISTS
    // rather than a left join with a null check: the join form would have to
    // sit inside the GROUP BY that counts disks, and a title in two
    // collections would then fan the disk count out. `collection_games` has
    // no org_id column (D-4-5), so this subquery is scoped through the
    // collections table, or a title filed in ANOTHER tenant's collection
    // would wrongly read as uncategorized here.
    const rows = await page(db
      .select({
        id: games.id, title: games.title, year: games.year, publisher: games.publisher,
        coverAssetId: games.coverAssetId, authored: games.authored,
        diskCount: sql<number>`count(${disks.id})::int`,
        sizeBytes: sql<number>`coalesce(sum(${disks.sizeBytes}), 0)::bigint`,
        hasHd: sql<boolean>`coalesce(bool_or(${isHdAdfSql()}), false)`,
        hasHfe: sql<boolean>`coalesce(bool_or(${disks.imageFormat} = 'hfe'), false)`,
        sha256Prefix: sql<string | null>`min(${disks.sha256})`,
        diskId: sql<string | null>`min(${disks.id})`,
      })
      .from(games)
      .leftJoin(disks, and(eq(disks.gameId, games.id), eq(disks.orgId, orgId)))
      .where(and(orgFilter(games, orgId), isLocal(games), sql`not exists (
        select 1 from collection_games cg
        join collections co on co.id = cg.collection_id
        where cg.game_id = ${games.id} and co.org_id = ${orgId}
      )`))
      .groupBy(games.id)
      .orderBy(...order)
      .$dynamic());

    return withDerived(orgId, rows);
  }

  if (opts.collectionId) {
    const collectionId = opts.collectionId;
    const rows = await page(db
      .select({
        id: games.id, title: games.title, year: games.year, publisher: games.publisher,
        coverAssetId: games.coverAssetId, authored: games.authored,
        diskCount: sql<number>`count(${disks.id})::int`,
        sizeBytes: sql<number>`coalesce(sum(${disks.sizeBytes}), 0)::bigint`,
        hasHd: sql<boolean>`coalesce(bool_or(${isHdAdfSql()}), false)`,
        hasHfe: sql<boolean>`coalesce(bool_or(${disks.imageFormat} = 'hfe'), false)`,
        sha256Prefix: sql<string | null>`min(${disks.sha256})`,
        diskId: sql<string | null>`min(${disks.id})`,
      })
      .from(games)
      .leftJoin(disks, and(eq(disks.gameId, games.id), eq(disks.orgId, orgId)))
      .innerJoin(collectionGames, and(
        eq(collectionGames.gameId, games.id),
        eq(collectionGames.collectionId, collectionId),
      ))
      .where(orgFilter(games, orgId, isLocal(games)))
      // collectionGames.sortKey has to join the GROUP BY alongside games.id:
      // it isn't functionally dependent on games' own primary key, only on
      // the (collectionId, gameId) pair the inner join above already fixed
      // to at most one row per game, so grouping by both does not fan out.
      .groupBy(games.id, collectionGames.sortKey)
      .orderBy(collectionGames.sortKey, games.id)
      .$dynamic());

    return withDerived(orgId, rows);
  }

  const rows = await page(db
    .select({
      id: games.id, title: games.title, year: games.year, publisher: games.publisher,
      coverAssetId: games.coverAssetId, authored: games.authored,
      diskCount: sql<number>`count(${disks.id})::int`,
      sizeBytes: sql<number>`coalesce(sum(${disks.sizeBytes}), 0)::bigint`,
      hasHd: sql<boolean>`coalesce(bool_or(${isHdAdfSql()}), false)`,
      hasHfe: sql<boolean>`coalesce(bool_or(${disks.imageFormat} = 'hfe'), false)`,
      sha256Prefix: sql<string | null>`min(${disks.sha256})`,
      diskId: sql<string | null>`min(${disks.id})`,
    })
    .from(games)
    // Scoped on both columns, not just gameId -- belt and braces alongside the
    // WHERE below. Nothing in the schema (no CHECK, no composite FK) currently
    // guarantees disks.org_id matches its game's org_id; only the write path
    // (/api/ingest/complete) keeps that true today. Scoping the join itself
    // means a future write path that got that wrong can never leak another
    // tenant's disk into this count or its sha256Prefix.
    .leftJoin(disks, and(eq(disks.gameId, games.id), eq(disks.orgId, orgId)))
    .where(orgFilter(games, orgId, isLocal(games)))
    .groupBy(games.id)
    .orderBy(...order)     // default: recently added first (spec §10, D9)
    .$dynamic());

  return withDerived(orgId, rows);
}

/**
 * ORDER BY for the library's sort (user-prefs-schema.ts LIBRARY_SORT_KEYS),
 * in SQL rather than on the fetched rows: listGames caps at 200, and sorting
 * the capped page would show "A to Z of the newest 200", not the first 200 of
 * A to Z.
 *
 * Only for the GROUP BY games.id queries above: size and disks order by the
 * same aggregates the select computes. Title uses sort_title (lower case, a
 * leading article moved to the end -- makeSortTitle). An unknown year or
 * publisher goes last in BOTH directions; it is "not identified", not a value
 * that sorts before 1985. Ties fall back to newest added, then id, so the
 * order is stable from one load to the next.
 */
export function libraryOrderBy(sort: LibrarySort): SQL[] {
  const dir = sort.dir === 'asc' ? asc : desc;
  const nullsLast = (e: SQL) => sql`${e} ${sql.raw(sort.dir === 'asc' ? 'asc' : 'desc')} nulls last`;
  const tie = [desc(games.createdAt), asc(games.id)];
  switch (sort.key) {
    case 'added': return [dir(games.createdAt), asc(games.id)];
    case 'title': return [dir(games.sortTitle), ...tie];
    case 'year': return [nullsLast(sql`${games.year}`), ...tie];
    case 'publisher': return [nullsLast(sql`lower(${games.publisher})`), ...tie];
    case 'size': return [dir(sql`coalesce(sum(${disks.sizeBytes}), 0)`), ...tie];
    case 'disks': return [dir(sql`count(${disks.id})`), ...tie];
  }
}

/**
 * Titles and disks in one view of the library -- all of it, the inbox, or one collection -- for the page header and
 * the pager, which show the whole view while listGames returns one page of it. Scoped like listGames: a collection
 * counts only through this org's collections table (collection_games has no org_id, D-4-5).
 */
export async function countGames(
  orgId: string, opts: { collectionId?: string; uncategorized?: boolean },
): Promise<{ titles: number; disks: number }> {
  const db = getDb();
  const inView = opts.collectionId
    ? sql`exists (select 1 from collection_games cg join collections co on co.id = cg.collection_id
        where cg.game_id = ${games.id} and cg.collection_id = ${opts.collectionId} and co.org_id = ${orgId})`
    : opts.uncategorized
      ? sql`not exists (select 1 from collection_games cg join collections co on co.id = cg.collection_id
          where cg.game_id = ${games.id} and co.org_id = ${orgId})`
      : sql`true`;
  const [r] = await db
    .select({
      titles: sql<number>`count(distinct ${games.id})::int`,
      disks: sql<number>`count(${disks.id})::int`,
    })
    .from(games)
    .leftJoin(disks, and(eq(disks.gameId, games.id), eq(disks.orgId, orgId)))
    .where(and(orgFilter(games, orgId), isLocal(games), inView));
  return { titles: r?.titles ?? 0, disks: r?.disks ?? 0 };
}

/**
 * Whole-library totals, for the overview that replaces an empty inbox.
 *
 * Counted in the database rather than derived from listGames, which is capped
 * at 200 rows: a library past that cap would otherwise report its own page
 * size as its size.
 */
export async function countAllGames(orgId: string): Promise<{ titles: number; disks: number }> {
  const db = getDb();
  const [t] = await db.select({ n: sql<number>`count(*)::int` })
    .from(games).where(orgFilter(games, orgId, isLocal(games)));
  const [d] = await db.select({ n: sql<number>`count(*)::int` })
    .from(disks).where(orgFilter(disks, orgId, isLocal(disks)));
  return { titles: t?.n ?? 0, disks: d?.n ?? 0 };
}

/**
 * Attach each game's cover image and its kind, as SEPARATE queries rather
 * than more joins on the aggregate above.
 *
 * That aggregate already groups by games.id to count disks and sum sizes.
 * Reaching the images from there means two further joins (blobs, then
 * openretro_images) inside the same GROUP BY, and since a game can have
 * several disks and each entry several images, the fan-out would multiply the
 * very rows count() and sum() are computing -- silently inflating every disk
 * count and every size on the page. Aggregating over a fan-out is a classic
 * way to get quietly wrong numbers, and the page's subtitle is built from
 * exactly those sums.
 *
 * One extra round trip over at most `limit` games is the cheaper mistake.
 *
 * Covers and kinds are two queries rather than one for the same reason: a
 * game with five images and four TOSEC-matched disks would return twenty rows
 * from a single joined query, and each half would have to de-duplicate the
 * other's fan-out. Two narrow queries run concurrently are simpler and cost
 * one round trip, not two, in wall-clock terms.
 */
/**
 * The cover URL each of `gameIds` should show, by the ONE ranking the whole
 * library uses (`pickCover`: an OpenRetro front cover before a Demozoo
 * screenshot). Games with no image at all are simply absent from the map.
 *
 * Exported because the collection mosaics (src/lib/collections.ts) have to
 * arrive at the same answer the cards do -- two rankings would put a cover on
 * a collection's tile that the title's own card does not show, and the tile
 * is supposed to be a preview OF those cards.
 *
 * Two queries whatever the count, never one per game: the OpenRetro join is
 * batched over every id, and `demozooCovers` batches its own.
 */
export async function coverUrlsForGames(orgId: string, gameIds: string[]): Promise<Map<string, string>> {
  const out = new Map<string, string>();
  if (gameIds.length === 0) return out;
  const db = getDb();

  const [images, dzCovers, overrides] = await Promise.all([
    db.select({
      gameId: disks.gameId,
      sha1: openretroImages.sha1,
      kind: openretroImages.kind,
      ordinal: openretroImages.ordinal,
    })
      .from(disks)
      .innerJoin(blobs, eq(blobs.sha256, disks.sha256))
      // blobs and openretro_images are GLOBAL tables, so the org scope has to
      // come from the disks side.
      .innerJoin(openretroImages, eq(openretroImages.entryUuid, blobs.openretroEntryId))
      .where(and(inArray(disks.gameId, gameIds), eq(disks.orgId, orgId), isLocal(disks))),

    demozooCovers(orgId, gameIds),

    // A person's own cover beats every enriched one (effectiveCoverUrl). Read
    // from this org's games rows only: the choice is per-org by construction.
    db.select({ id: games.id, sha256: games.coverOverrideSha256 })
      .from(games)
      .where(orgFilter(games, orgId, and(inArray(games.id, gameIds), isLocal(games)))),
  ]);
  const overrideOf = new Map(overrides.map((o) => [o.id, o.sha256]));

  const byGame = new Map<string, CoverCandidate[]>();
  for (const f of images) {
    const list = byGame.get(f.gameId) ?? [];
    list.push({ sha1: f.sha1, kind: f.kind, ordinal: f.ordinal });
    byGame.set(f.gameId, list);
  }

  for (const id of new Set(gameIds)) {
    const chosen = pickCover([...(byGame.get(id) ?? []), ...(dzCovers.get(id) ?? [])]);
    const url = effectiveCoverUrl(id, overrideOf.get(id), chosen ? `/api/images/${chosen.sha1}` : null);
    if (url) out.set(id, url);
  }
  return out;
}

/**
 * Each title's kind by the library's rule: kindFromSetName per disk (its blob's TOSEC set), pickKind over a title's
 * disks. Scoped by BOTH the game ids and the org on the disk row (a drifted disk is never read). Shared by the list
 * queries (withDerived) and the header search (search.ts, C5 spec §5.5).
 */
export async function kindsForGames(orgId: string, ids: string[]): Promise<Map<string, string | null>> {
  const out = new Map<string, string | null>();
  if (ids.length === 0) return out;
  const sets = await getDb().select({ gameId: disks.gameId, setName: tosecEntries.setName })
    .from(disks)
    .innerJoin(blobs, eq(blobs.sha256, disks.sha256))
    .innerJoin(tosecEntries, eq(tosecEntries.id, blobs.tosecEntryId))
    .where(and(inArray(disks.gameId, ids), eq(disks.orgId, orgId), isLocal(disks)));
  const byGame = new Map<string, Array<string | null>>();
  for (const s of sets) {
    const list = byGame.get(s.gameId) ?? [];
    list.push(kindFromSetName(s.setName));
    byGame.set(s.gameId, list);
  }
  for (const id of ids) out.set(id, pickKind(byGame.get(id) ?? []));
  return out;
}

async function withDerived<T extends { id: string; authored: boolean; diskId: string | null }>(
  orgId: string, rows: T[],
): Promise<Array<T & { coverUrl: string | null; kind: string | null; holderName: string | null }>> {
  const ids = rows.map((r) => r.id);
  if (ids.length === 0) return [];
  const db = getDb();

  // Only authored titles offer the rename, so only their disks need a holder.
  const authoredDiskIds = rows.flatMap((r) => (r.authored && r.diskId ? [r.diskId] : []));

  const [coverUrls, kinds, held] = await Promise.all([
    coverUrlsForGames(orgId, ids),

    kindsForGames(orgId, ids),

    // ONE query for the page, not one per card: the same rule findHolder
    // (src/lib/disk-holder.ts) applies -- same org, and the disk's sha is a
    // device's mounted OR desired sha -- joined across every authored disk.
    authoredDiskIds.length === 0 ? Promise.resolve([]) : db
      .select({ diskId: disks.id, name: devices.name })
      .from(disks)
      .innerJoin(devices, and(
        eq(devices.orgId, orgId),
        or(eq(devices.mountedSha256, disks.sha256), eq(devices.desiredSha256, disks.sha256)),
      ))
      .where(and(inArray(disks.id, authoredDiskIds), eq(disks.orgId, orgId))),
  ]);

  // Any one holder names where to eject from; several boards on one disk is
  // rare, and the first found is as good an answer as findHolder's.
  const holderByDisk = new Map<string, string>();
  for (const h of held) if (!holderByDisk.has(h.diskId)) holderByDisk.set(h.diskId, h.name);

  return rows.map((r) => {
    return {
      ...r,
      coverUrl: coverUrls.get(r.id) ?? null,
      kind: kinds.get(r.id) ?? null,
      holderName: r.authored && r.diskId ? holderByDisk.get(r.diskId) ?? null : null,
    };
  });
}

export interface DeviceListItem {
  id: string; name: string;
  firmwareVersion: string | null; macAddress: string | null;
  // Firmware updates. updateProtocol is the capability gate -- null means the
  // board cannot be updated, so no control is offered for it at all.
  updateProtocol: number | null;
  desiredFirmwareVersion: string | null;
  /** When the target was set: a ROM board's transient update failure is offered again an hour after it. */
  desiredFirmwareSetAt: Date | null;
  firmwareUpdateState: string | null;
  firmwareUpdateError: string | null;
  rssi: number | null; psramFree: number | null;
  serverCustom: boolean | null; serverTls: string | null;
  lastSeenAt: Date | null; lastError: string | null; lastErrorAt: Date | null;
  desiredSha256: string | null; mountedSha256: string | null;
  // The exact disk ROWS, which the digests above cannot stand in for: two rows
  // can share one digest (identical bytes re-uploaded under a second title),
  // and the mount picker has to tell them apart or it lights up both.
  desiredDiskId: string | null; mountedDiskId: string | null;
  // The disk a human asked for, when one is asked for.
  desiredGame: string | null; desiredDiskNo: number | null; desiredDiskCount: number | null;
  /** The org-scoped game's id behind desiredGame (null when none, or when the row names another org's game). */
  desiredGameId: string | null;
  // The disk the device says it holds, when it says it holds one.
  mountedGame: string | null; mountedDiskNo: number | null;
  /** The org-scoped game's id behind mountedGame (null when none, or when the row names another org's game). */
  mountedGameId: string | null;
  /**
   * What the board's OLED was told about the mounted disk, so the card can
   * draw the same screen (live-display.ts): the disk row's label and how many
   * disks its title has. Null / 0 when nothing is mounted.
   */
  mountedLabel: string | null; mountedDiskCount: number | null;
  /** The org's uploaded file name for the mounted bytes: the label's fallback (disk-label.ts). */
  mountedSourceFilename: string | null;
  /**
   * The write-protect flag of the disk row `mountedDiskId` names -- not the
   * `disks` row's org, the DEVICE's, via an org-scoped join (see below). Null
   * whenever no disk is mounted, which the card renders as "--" rather than
   * guessing a protection state for a drive that is empty.
   */
  mountedWriteProtected: boolean | null;
  /**
   * Feeds readNextForDevices and its preload verdict (multi-disk plan R3,
   * nextInfo -- next-disk.ts), the same four fields liveStateRows carries.
   */
  trackMaxBytes: number | null;
  playsHd: boolean;
  preloadSha256: string | null;
  preloadState: string | null;
  // OLED layouts spec §7: what the Display editor needs.
  displayPanel: '128x32' | '128x64';
  /** The server's display cursor, raised by every save or reset. */
  displayVersion: number;
  /** The board's ack (applied OR rejected); null = never reported. */
  displayAppliedVersion: number | null;
  /** Why the board rejected displayAppliedVersion; null = applied. */
  displayError: string | null;
  /** The capability; false also for a board that never said (null in the row). */
  displayLayouts: boolean;
  /**
   * The board's layout validator knows the 'nfc' element (firmware 1.10.0+,
   * by its reported version). Older firmware refuses any layout that lists it.
   */
  displayNfcElement: boolean;
  /**
   * The board can draw the status element as an icon (firmware 1.15.0+, by its
   * reported version). Older firmware refuses a layout whose status opt is not 0.
   */
  displayStatusIcon: boolean;
  /**
   * The board can turn its panel 180 degrees (firmware 1.17.0+). 1.10.0-1.16.x
   * would ignore the setting and stay upright, older firmware refuses it.
   */
  displayRotation: boolean;
  /** The tag reader as the board last reported it; null = never said (or no NFC firmware). */
  nfcReader: 'present' | 'absent' | null;
  /** The boot I2C scan (fw 1.17.0+): addresses that answered, [] for none; null = the board sends none. */
  i2cAddrs: number[] | null;
  /** The previous boot as the board last reported it (fw 1.18.2 boot trail); null = never sent. */
  lastBoot: StoredLastBoot | null;
  /** Disk writes lost (src/lib/write-fail.ts): since the board started, the newest's track and reason, when. */
  writeFailCount: number | null;
  writeFailTrack: number | null;
  writeFailWhy: string | null;
  writeFailAt: Date | null;
  /** DF1 second drive readings; null = firmware before 1.7.6 (or never reported). */
  sel1Wired: boolean | null;
  df1Seen: boolean | null;
  /** What the user chose, the cursor, and the board's ack / reported mode / capability / DF1 contents. */
  secondDrive: SecondDriveMode;
  secondDriveVersion: number;
  secondDriveAppliedVersion: number | null;
  secondDriveReported: SecondDriveMode | null;
  secondDriveCapable: boolean;
  df1Sha256: string | null;
  /** DF1 any disk (spec 2026-10-14 §3.3): the disk mounted into DF1 -- its row, digest, title and number; null = none. */
  df1DiskId: string | null;
  df1PickSha256: string | null;
  df1PickTitle: string | null;
  df1PickDiskNo: number | null;
  /** Network mode (spec 2026-10-12 §5): the board can take it (firmware 1.11.0+), and its last net report. */
  secondDriveNetCapable: boolean;
  netDriverSeenAt: Date | null;
  netAmigaIp: string | null;
  netFramesIn: number | null;
  netFramesOut: number | null;
  /** The stored layout blob, base64; null = the panel's default. */
  displayLayout: string | null;
  /** Disk at startup (src/lib/boot-disk.ts): what the user chose, and whether the board's firmware can do "No disk". */
  bootDisk: BootDisk;
  /** Inside the Amiga (DF0) or in an external case (DF1): names the drive only (src/lib/drive-numbers.ts). */
  driveBase: DriveBase;
  bootDiskCapable: boolean;
  /** Original drive (rev C, 2026-11-19, src/lib/orig-drive.ts): the choice and its cursor, the board's ack and
   *  stored mode, the expander capability, and what it found at power-on (present) and uses now (active = DF0). */
  origDrive: OrigDriveMode;
  origDriveVersion: number;
  origDriveAppliedVersion: number;
  origDriveReported: OrigDriveMode | null;
  origDriveCapable: boolean;
  origDrivePresent: boolean;
  origDriveActive: boolean;
  /** Wi-Fi networks (2026-11-15, src/lib/wifi-networks.ts): the saved names in hex (null = firmware does not report
   *  them), the one the board is on, the setup page's close time, and the request cursor with the board's answer. */
  wifiNets: string[] | null;
  wifiCurrent: number | null;
  wifiSetupUntil: Date | null;
  wifiSeq: number;
  wifiOp: string;
  wifiOpSsid: string | null;
  wifiCancelled: string | null;
  wifiAck: number | null;
  wifiResult: string | null;
  /** The disk DF0 last held before a web eject (A4): offered as "Re-insert last disk" while the drive is empty. */
  lastDiskId: string | null;
  lastDiskTitle: string | null;
  lastDiskNo: number | null;
  /** Quick boot (spec 2026-12-01, src/lib/quick-boot.ts): the board's last `qb` (null = never sent: not capable), whether
   *  DF0 came from the slot at this power-on, the disk pinned (sha, row, title, number), whether the disk has moved on
   *  since, and the last bench timing. */
  quickBootReported: string | null;
  quickBootOn: boolean;
  quickBootSha256: string | null;
  quickBootDiskId: string | null;
  quickBootTitle: string | null;
  quickBootDiskNo: number | null;
  /** The slot's sha DF0 was loaded with at this power-on (bootPatch), null when the boot did not come from the slot. */
  quickBootBootSha256: string | null;
  quickBootNewer: boolean;
  quickBootTiming: string | null;
  /** 'floppy' | 'rom' | 'combo' (src/lib/device-kind.ts): a ROM board's card is the ROM card (rom-board-card.tsx); a
   *  combined board's is the floppy's card with the ROM board's section added. */
  kind: DeviceKind;
  /** A combined board's hardware as it reported it ('pim726' | 'revd'; null none): its firmware line (productOfDevice). */
  board: string | null;
  /** Rev D's floppy power (devices.floppy_power): false runs from the ROM socket; null a board without the sense. */
  floppyPower: boolean | null;
  /** One Amiga, two boards (amiga-link.ts): the other board on this board's Amiga, and which link serves the pair. */
  sameAmigaAs: string | null;
  linkPrefer: string;
  /** A ROM (or combined) board's last report and when it came; null for a floppy board or before the first report. */
  romState: RomState | null;
  romMenu: RomMenuConfig | null;
  romStateAt: Date | null;
  /** romnet from the web app (2026-12-02, src/lib/rom/net.ts): the switch as saved here, and its cursor (0: never saved). */
  romNet: boolean;
  romNetVersion: number;
  romNetPort: string;
  /** A ROM board's recent jobs, newest first (expired read-side); [] for a floppy board. */
  romJobs: RomJobView[];
  /** The org's ROM: library, for a ROM board's names and its "+ Add from ROM:" picker; [] for a floppy board. */
  romLibrary: RomRow[];
}

/**
 * Every paired device with both halves of its state.
 *
 * The desired disk and the mounted disk are joined SEPARATELY, through aliases,
 * because they are frequently different rows -- that difference is the whole
 * point of the devices page. Joining once and reusing the row would collapse
 * exactly the distinction the parent spec's §7 requires us to show.
 *
 * Both joins are keyed on the disk id rather than (gameId, diskNo): that pair
 * has no unique constraint, and a corrected re-upload creates a second row.
 */
/**
 * `withRomBoards`: ROM boards too (the Devices page). Every other caller lists the boards a disk can be mounted on, which a
 * ROM board is not, so they are left out by default (rom boards). A combined board has a drive: always listed.
 */
export async function listDevices(orgId: string, { withRomBoards = false }: { withRomBoards?: boolean } = {}): Promise<DeviceListItem[]> {
  // Only the game titles are needed, and devices already carries
  // desired_game_id / mounted_game_id, so join games directly. Aliasing disks
  // as well would add two joins nothing selects from.
  const desiredGame = alias(games, 'desired_game');
  const mountedGame = alias(games, 'mounted_game');
  // The mounted DISK row, for its write-protect flag -- the card's bottom tag
  // needs it and nothing above already carries it (mountedSha256 identifies
  // the bytes, not a specific disks row, and two rows can share one sha).
  const mountedDisk = alias(disks, 'mounted_disk');
  const mountedEnt = alias(entitlements, 'mounted_ent');
  // The disk mounted into DF1 and its title (spec 2026-10-14 §3.3), org-scoped like every join here.
  const df1Disk = alias(disks, 'df1_disk');
  const df1Game = alias(games, 'df1_game');
  // The disk DF0 last held before a web eject, and its title (A4, "Re-insert last disk").
  const lastDisk = alias(disks, 'last_disk');
  const lastGame = alias(games, 'last_game');
  // The quick boot disk and its title (spec 2026-12-01), org-scoped like every join here.
  const qbDisk = alias(disks, 'qb_disk');
  const qbGame = alias(games, 'qb_game');

  const rows = await getDb()
    .select({
      id: devices.id, name: devices.name,
      firmwareVersion: devices.firmwareVersion, macAddress: devices.macAddress,
      updateProtocol: devices.updateProtocol,
      desiredFirmwareVersion: devices.desiredFirmwareVersion,
      desiredFirmwareSetAt: devices.desiredFirmwareSetAt,
      firmwareUpdateState: devices.firmwareUpdateState,
      firmwareUpdateError: devices.firmwareUpdateError,
      rssi: devices.rssi, psramFree: devices.psramFree,
      serverCustom: devices.serverCustom, serverTls: devices.serverTls,
      lastSeenAt: devices.lastSeenAt,
      lastError: devices.lastError, lastErrorAt: devices.lastErrorAt,
      desiredSha256: devices.desiredSha256, mountedSha256: devices.mountedSha256,
      desiredDiskId: devices.desiredDiskId, mountedDiskId: devices.mountedDiskId,
      // Device state still shows a hidden remote disk, named "<title> (remote)" and with no link to its game,
      // whose page 404s (spec §4.1); the same for the mounted, DF1 and last-disk titles below.
      desiredGame: deviceTitle(desiredGame),
      desiredGameId: linkableGameId(desiredGame.id, desiredGame),
      desiredDiskNo: devices.desiredDiskNo,
      desiredDiskCount: sql<number | null>`(
        select count(*)::int from disks dc
        where dc.game_id = ${devices.desiredGameId} and dc.org_id = ${devices.orgId}
      )`,
      mountedGame: deviceTitle(mountedGame),
      mountedGameId: linkableGameId(mountedGame.id, mountedGame),
      mountedDiskNo: devices.mountedDiskNo,
      mountedLabel: mountedDisk.label,
      mountedSourceFilename: mountedEnt.sourceFilename,
      mountedDiskCount: sql<number | null>`(
        select count(*)::int from disks dc
        where dc.game_id = ${devices.mountedGameId} and dc.org_id = ${devices.orgId}
      )`,
      mountedWriteProtected: mountedDisk.writeProtected,
      trackMaxBytes: devices.trackMaxBytes, playsHd: devices.playsHd,
      preloadSha256: devices.preloadSha256, preloadState: devices.preloadState,
      displayPanel: devices.displayPanel,
      displayVersion: devices.displayVersion,
      displayAppliedVersion: devices.displayAppliedVersion,
      displayError: devices.displayError,
      displayLayouts: devices.displayLayouts,
      nfcReader: devices.nfcReader,
      i2cAddrs: devices.i2cAddrs,
      lastBoot: devices.lastBoot,
      writeFailCount: devices.writeFailCount,
      writeFailTrack: devices.writeFailTrack,
      writeFailWhy: devices.writeFailWhy,
      writeFailAt: devices.writeFailAt,
      sel1Wired: devices.sel1Wired,
      df1Seen: devices.df1Seen,
      secondDrive: devices.secondDrive,
      secondDriveVersion: devices.secondDriveVersion,
      secondDriveAppliedVersion: devices.secondDriveAppliedVersion,
      secondDriveReported: devices.secondDriveReported,
      secondDriveCapable: devices.secondDriveCapable,
      df1Sha256: devices.df1Sha256,
      df1DiskId: devices.df1DiskId,
      df1PickSha256: df1Disk.sha256,
      df1PickTitle: deviceTitle(df1Game),
      df1PickDiskNo: df1Disk.diskNo,
      netDriverSeenAt: devices.netDriverSeenAt,
      netAmigaIp: devices.netAmigaIp,
      netFramesIn: devices.netFramesIn,
      netFramesOut: devices.netFramesOut,
      displayLayout: devices.displayLayout,
      bootDisk: devices.bootDisk,
      driveBase: devices.driveBase,
      origDrive: devices.origDrive,
      origDriveVersion: devices.origDriveVersion,
      origDriveAppliedVersion: devices.origDriveAppliedVersion,
      origDriveReported: devices.origDriveReported,
      origDriveCapable: devices.origDriveCapable,
      origDrivePresent: devices.origDrivePresent,
      origDriveActive: devices.origDriveActive,
      wifiNets: devices.wifiNets,
      wifiCurrent: devices.wifiCurrent,
      wifiSetupUntil: devices.wifiSetupUntil,
      wifiSeq: devices.wifiSeq,
      wifiOp: devices.wifiOp,
      wifiOpSsid: devices.wifiOpSsid,
      wifiCancelled: devices.wifiCancelled,
      wifiAck: devices.wifiAck,
      wifiResult: devices.wifiResult,
      lastDiskId: lastDisk.id,
      lastDiskTitle: deviceTitle(lastGame),
      lastDiskNo: lastDisk.diskNo,
      quickBootReported: devices.quickBootReported,
      quickBootOn: devices.quickBootOn,
      quickBootSha256: devices.quickBootSha256,
      quickBootDiskId: devices.quickBootDiskId,
      quickBootTitle: deviceTitle(qbGame),
      // From the disk row (never stored on the device: a TOSEC merge or a renumbering moves it).
      quickBootDiskNo: qbDisk.diskNo,
      quickBootBootSha256: devices.quickBootBootSha256,
      // The disk row's bytes moved on from the pinned version (a save, a restore): offer Update.
      quickBootNewer: sql<boolean>`coalesce(${qbDisk.sha256} <> ${devices.quickBootSha256}, false)`,
      quickBootTiming: devices.quickBootTiming,
      kind: devices.kind,
      board: devices.board,
      floppyPower: devices.floppyPower,
      sameAmigaAs: devices.sameAmigaAs,
      linkPrefer: devices.linkPrefer,
      romState: devices.romState,
      romMenu: devices.romMenu,
      romStateAt: devices.romStateAt,
      romNet: devices.romNet,
      romNetVersion: devices.romNetVersion,
      romNetPort: devices.romNetPort,
    })
    .from(devices)
    // Every join here is org-scoped in the ON clause itself, not just
    // filtered afterwards: desired_game_id/mounted_game_id/mounted_disk_id
    // are plain text columns with no foreign key, so nothing at the database
    // level stops a device row from naming another org's row.
    .leftJoin(desiredGame, and(eq(desiredGame.id, devices.desiredGameId), eq(desiredGame.orgId, orgId)))
    .leftJoin(mountedGame, and(eq(mountedGame.id, devices.mountedGameId), eq(mountedGame.orgId, orgId)))
    .leftJoin(mountedDisk, and(eq(mountedDisk.id, devices.mountedDiskId), eq(mountedDisk.orgId, orgId)))
    // This org's file name for the mounted bytes, on the entitlement's whole key (never another tenant's).
    .leftJoin(mountedEnt, and(eq(mountedEnt.sha256, mountedDisk.sha256), eq(mountedEnt.orgId, orgId)))
    .leftJoin(df1Disk, and(eq(df1Disk.id, devices.df1DiskId), eq(df1Disk.orgId, orgId)))
    .leftJoin(df1Game, and(eq(df1Game.id, df1Disk.gameId), eq(df1Game.orgId, orgId)))
    .leftJoin(lastDisk, and(eq(lastDisk.id, devices.lastDiskId), eq(lastDisk.orgId, orgId)))
    .leftJoin(lastGame, and(eq(lastGame.id, lastDisk.gameId), eq(lastGame.orgId, orgId)))
    .leftJoin(qbDisk, and(eq(qbDisk.id, devices.quickBootDiskId), eq(qbDisk.orgId, orgId)))
    .leftJoin(qbGame, and(eq(qbGame.id, qbDisk.gameId), eq(qbGame.orgId, orgId)))
    .where(withRomBoards ? orgFilter(devices, orgId) : and(orgFilter(devices, orgId), inArray(devices.kind, [...FLOPPY_KINDS])))
    .orderBy(devices.name);
  // ROM boards (and combined boards): their recent jobs and the org's ROM: library, read only when there is one.
  const romIds = rows.filter((r) => hasRom(r.kind)).map((r) => r.id);
  const [romJobsById, romLibrary] = romIds.length
    ? await Promise.all([listRecentRomJobs(orgId, romIds), listRoms(orgId)])
    : [{} as Record<string, RomJobView[]>, [] as RomRow[]];
  // The layout crosses to the client component as base64 (a Uint8Array does
  // not survive the server -> client props boundary as bytes).
  return rows.map((r) => ({
    ...r,
    kind: asDeviceKind(r.kind),
    romState: hasRom(r.kind) ? r.romState ?? null : null,
    romMenu: hasRom(r.kind) ? r.romMenu ?? null : null,
    romJobs: romJobsById[r.id] ?? [],
    romLibrary: hasRom(r.kind) ? romLibrary : [],
    displayPanel: r.displayPanel === '128x64' ? '128x64' : '128x32',
    displayLayouts: r.displayLayouts === true,
    displayNfcElement: r.displayLayouts === true && firmwareAtLeast(r.firmwareVersion, NFC_ELEMENT_FIRMWARE),
    displayStatusIcon: r.displayLayouts === true && firmwareAtLeast(r.firmwareVersion, STATUS_ICON_FIRMWARE),
    displayRotation: r.displayLayouts === true && firmwareAtLeast(r.firmwareVersion, ROTATION_FIRMWARE),
    nfcReader: r.nfcReader === 'present' ? 'present' as const : r.nfcReader === 'absent' ? 'absent' as const : null,
    secondDrive: asSecondDriveMode(r.secondDrive) ?? 'off',
    secondDriveReported: asSecondDriveMode(r.secondDriveReported),
    secondDriveNetCapable: r.secondDriveCapable === true && firmwareAtLeast(r.firmwareVersion, SECOND_DRIVE_NET_FW),
    secondDriveCapable: r.secondDriveCapable === true,
    bootDisk: asBootDisk(r.bootDisk),
    driveBase: asDriveBase(r.driveBase),
    origDrive: asOrigDriveMode(r.origDrive) ?? 'auto',
    origDriveReported: asOrigDriveMode(r.origDriveReported),
    bootDiskCapable: firmwareAtLeast(r.firmwareVersion, BOOT_DISK_FW),
    displayLayout: r.displayLayout && r.displayLayout.length > 0
      ? Buffer.from(stripHeadRecords(r.displayLayout)).toString('base64')   // 1.17.0's head element is withdrawn; stored blobs are not migrated
      : null,
  }));
}

export interface GameDetailDisk {
  id: string; diskNo: number; label: string | null;
  sha256: string; sizeBytes: number; isBoot: boolean; writeProtected: boolean;
  /**
   * The best known name for the disk -- NOT necessarily TOSEC's, despite the
   * column name. /api/ingest/complete seeds it with the uploaded filename and
   * applyMatch overwrites it with the canonical rom name once the identity
   * scan matches these bytes. Equal to sourceFilename until then.
   */
  tosecName: string | null;
  /**
   * What THIS organization called the file when it uploaded it. Per-tenant on
   * purpose: the same bytes can be uploaded under different names by
   * different tenants, and `blobs` carries no filename at all.
   */
  sourceFilename: string | null;
  /** 'adf' | 'hfe' (HFE spec D2): an HFE is read-only and may be extractable. */
  imageFormat: ImageFormat;
  /** HFE only: every AmigaDOS sector decoded at ingest. Null on an ADF. */
  extractable: boolean | null;
  /** HFE only, when not extractable: which track failed and how. */
  extractReason: string | null;
}
export interface GameImage {
  sha1: string;
  /** Our own streaming route. Content-addressed, so it is derived, not stored. */
  url: string;
  kind: string; ordinal: number;
}
/** OpenRetro's outbound links, plus its own page, for the attribution row. */
export interface GameLinks {
  slug: string | null; holUrl: string | null; mobygamesUrl: string | null;
  lemonUrl: string | null; wikipediaUrl: string | null; longplayUrl: string | null;
}
export interface GameDetail {
  id: string; title: string; year: number | null; publisher: string | null;
  genre: string | null; chipset: string | null; coverAssetId: string | null;
  developer: string | null; players: string | null;
  description: string | null; history: string | null;
  factsSource: string | null; proseSource: string | null;
  /** Who owns title/year/publisher. Needed by the editor to say so, and to
   *  offer handing the group back. Never NULL in practice -- ingest writes
   *  'filename' -- so a NULL here really would mean a human took the row. */
  metadataSource: string | null;
  demozooProductionId: number | null; demozooLinkSource: string | null;
  demozoo: GameDemozoo;
  languages: string | null;
  front: GameImage | null; title_: GameImage | null; screenshots: GameImage[];
  /** The cover this org chose for the title, or null (then `front`/`title_` apply). */
  coverOverrideUrl: string | null;
  links: GameLinks | null;
  /** Game / App / Demo ..., from the TOSEC sets of the title's disks (the list's rule); null when none is recognised. */
  kind: string | null;
  /** Made here (Create ADF), not ingested from a file: it has no kind, and still gets a coloured disk. */
  authored: boolean;
  /** Library sharing D2: the remote library's name when this title is the person's own copy of one; else null. */
  copiedFrom: string | null;
  disks: GameDetailDisk[];
}

/**
 * One game and its disks. Null when the game does not exist OR belongs to
 * another organization -- deliberately indistinguishable, so the page 404s
 * either way and an id from another tenant reveals nothing.
 */
export async function getGameDetail(orgId: string, gameId: string): Promise<GameDetail | null> {
  const db = getDb();

  const gameRows = await db
    .select({
      id: games.id, title: games.title, year: games.year, publisher: games.publisher,
      genre: games.genre, chipset: games.chipset, coverAssetId: games.coverAssetId,
      developer: games.developer, players: games.players,
      description: games.description, history: games.history,
      factsSource: games.factsSource, proseSource: games.proseSource,
      metadataSource: games.metadataSource, authored: games.authored,
      demozooProductionId: games.demozooProductionId, demozooLinkSource: games.demozooLinkSource,
      coverOverrideSha256: games.coverOverrideSha256, copiedFrom: games.copiedFrom,
    })
    .from(games)
    // A hidden remote stand-in is not a title of this library: its page 404s like a foreign id (spec §4.1).
    .where(orgFilter(games, orgId, and(eq(games.id, gameId), isLocal(games))))
    .limit(1);

  const row = gameRows[0];
  if (!row) return null;
  const { coverOverrideSha256, ...game } = row;
  const coverOverrideUrl = effectiveCoverUrl(game.id, coverOverrideSha256, null);

  const diskRows = await db
    .select({
      id: disks.id, diskNo: disks.diskNo, label: disks.label,
      sha256: disks.sha256, sizeBytes: disks.sizeBytes,
      isBoot: disks.isBoot, writeProtected: disks.writeProtected,
      tosecName: disks.tosecName,
      sourceFilename: entitlements.sourceFilename,
      imageFormat: disks.imageFormat, extractable: disks.extractable, extractReason: disks.extractReason,
    })
    .from(disks)
    // Scoped on BOTH columns of the entitlement's primary key. Joining on
    // sha256 alone would pull in another tenant's filename for shared bytes,
    // and 26 blobs in this system are already shared across organizations.
    .leftJoin(entitlements, and(
      eq(entitlements.sha256, disks.sha256),
      eq(entitlements.orgId, orgId),
    ))
    // Scoped on orgId as well as gameId, matching listGames' reasoning: nothing
    // in the schema guarantees disks.org_id matches its game's org_id.
    .where(orgFilter(disks, orgId, eq(disks.gameId, gameId)))
    .orderBy(disks.diskNo);

  // The OpenRetro entry reached through this game's own disks: disk -> blob
  // -> the entry the sweeper decided those bytes are. Scoped through
  // diskRows, which is already org-filtered above, so no cross-tenant row can
  // be reached even though blobs and openretro_* are global tables.
  const shas = [...new Set(diskRows.map((d) => d.sha256))];
  let front: GameImage | null = null;
  let titleShot: GameImage | null = null;
  let screenshots: GameImage[] = [];
  let links: GameLinks | null = null;
  let languages: string | null = null;

  if (shas.length > 0) {
    const entryRows = await db
      .select({
        uuid: openretroEntries.uuid, slug: openretroEntries.slug,
        languages: openretroEntries.languages,
        holUrl: openretroEntries.holUrl, mobygamesUrl: openretroEntries.mobygamesUrl,
        lemonUrl: openretroEntries.lemonUrl, wikipediaUrl: openretroEntries.wikipediaUrl,
        longplayUrl: openretroEntries.longplayUrl,
      })
      .from(blobs)
      .innerJoin(openretroEntries, eq(openretroEntries.uuid, blobs.openretroEntryId))
      .where(inArray(blobs.sha256, shas))
      .limit(1);

    const entry = entryRows[0];
    if (entry) {
      languages = entry.languages;
      links = {
        slug: entry.slug, holUrl: entry.holUrl, mobygamesUrl: entry.mobygamesUrl,
        lemonUrl: entry.lemonUrl, wikipediaUrl: entry.wikipediaUrl,
        longplayUrl: entry.longplayUrl,
      };

      const rows = await db
        .select({
          sha1: openretroImages.sha1,
          kind: openretroImages.kind, ordinal: openretroImages.ordinal,
        })
        .from(openretroImages)
        .where(eq(openretroImages.entryUuid, entry.uuid))
        .orderBy(openretroImages.ordinal);
      const imgs: GameImage[] = rows.map((i) => ({ ...i, url: `/api/images/${i.sha1}` }));

      front = imgs.find((i) => i.kind === 'front') ?? null;
      titleShot = imgs.find((i) => i.kind === 'title') ?? null;
      screenshots = imgs.filter((i) => i.kind === 'screenshot');
    }
  }

  // Demozoo (spec §6.2): the org's confirmation, else the blob's automatic
  // link; suggestions only when there is no link. Scoped through shas, which
  // came from org-filtered disks, and through orgId directly (D-5-5), since
  // getGameDemozoo joins disks again inside linkInputs.
  const demozoo = await getGameDemozoo(orgId, game, shas);

  // The kind, by the list's own rule (kindFromSetName per disk, pickKind over them). Scoped through shas, which came
  // from org-filtered disks; tosec_entries is global.
  const kinds = shas.length === 0 ? [] : (await db
    .select({ setName: tosecEntries.setName })
    .from(blobs)
    .innerJoin(tosecEntries, eq(tosecEntries.id, blobs.tosecEntryId))
    .where(inArray(blobs.sha256, shas))).map((r) => kindFromSetName(r.setName));
  const kind = pickKind(kinds);

  return {
    ...game, languages, front, title_: titleShot, screenshots, coverOverrideUrl, links, kind, disks: diskRows, demozoo,
  };
}
