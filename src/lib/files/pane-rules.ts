// What a pane's place allows, now that panes show STASH: and NET: as well as LIBRARY: (Files increment 2, Task 7;
// increment 3, Task 2). CLIENT-SAFE: no database import.
import { libraryEligible } from '@/lib/from-amiga-ui';
import { isActiveTransferText } from '@/lib/send-ui';
import { formatPath, parsePath } from './path';
import { isNetVolume, netBoardRoot, NET_COPY_OUT, NET_OPEN_VOLUME, NET_READ_ONLY } from './net-rules';
import { QUEUE_FOLDER } from '@/lib/remote-limits';
import type { FsEntry, Listing } from './types';
import { machineFromName } from '@/lib/rom/bus-name';

const inStash = (path: string) => parsePath(path)?.device === 'STASH';
const inNet = (path: string) => parsePath(path)?.device === 'NET';

/**
 * A place files and folders live in: inside a disk, or anywhere in STASH: (an archive too, read-only). Above the disks
 * (LIBRARY:, a title) the rows are titles and disks, which are not copied, moved or dropped into.
 */
export function holdsFiles(l: Listing | null): boolean {
  return !!l && (l.disk !== null || inStash(l.path));
}

/**
 * The board a NET:/<board>/Queue listing is the queue of (NET: volumes, spec 2026-10-30 §4.3); null for NET: itself, a
 * board's root, its volumes and anywhere else.
 */
export function netBoardOf(l: Listing | null): string | null {
  const p = l ? parsePath(l.path) : null;
  return p?.device === 'NET' && p.segments.length === 2 && p.segments[1] === QUEUE_FOLDER ? p.segments[0] : null;
}

/**
 * Where a copy or a drop may land (C2): a place that holds files, or a board under NET: (a copy into it queues the files
 * for the Amiga). NET:/<board> is not a folder: nothing is made in it, dragged out of it or committed to STASH: from it,
 * so holdsFiles stays false there.
 */
export function acceptsCopies(l: Listing | null): boolean {
  // A volume a board can write to takes copies too (phase 2, spec 2026-10-31 §4.1). ROM: takes ROMs, and a ROM board
  // takes copies from ROM: (each an `add` job; rom boards).
  const rom = romPlace(l);
  return holdsFiles(l) || netBoardOf(l) !== null || (isNetVolume(l) && l!.writable) || rom === 'rom' || rom === 'board';
}

/**
 * Where a pane is among the ROM devices (rom boards): 'rom' the ROM: library, 'boards' WIFIROM: (the board list), 'board'
 * one board's images; null anywhere else. Neither holds files: ROMs are copied in and out whole, never into folders.
 */
export function romPlace(l: Listing | null): 'rom' | 'boards' | 'board' | null {
  const p = l ? parsePath(l.path) : null;
  if (p?.device === 'ROM') return 'rom';
  if (p?.device === 'WIFIROM') return p.segments.length === 0 ? 'boards' : 'board';
  return null;
}

/**
 * The Boot once on <board> buttons a ROM: row shows (rom boards): one per board it can boot on now (the listing's
 * `rom.bootOn`), less the boards a Boot once of it is on its way to; none on a stand-in row or anywhere but ROM:.
 */
export function bootOnceButtons(l: Listing | null, e: FsEntry): { id: string; name: string }[] {
  if (romPlace(l) !== 'rom' || e.romJob?.placeholder) return [];
  const busy = new Set(e.romBooting ?? []);
  return (e.rom?.bootOn ?? []).filter((b) => !busy.has(b.id));
}

/** Which Amiga a ROM is for, as a ROM: row offers it (the PATCH /api/roms/<id> `bus`). */
export const ROM_BUS_CHOICES: { bus: 16 | 32; label: string }[] = [
  { bus: 16, label: '16-bit (A500/A600/A2000/A1000/CDTV)' },
  { bus: 32, label: '32-bit (A1200/A3000/A4000/CD32)' },
];
export const ROM_BUS_UNSET = 'Machine: not set';

/**
 * A ROM: row whose machine is not set: the control to set it, nothing chosen (the person picks; Set waits for that), and
 * what its name suggests as words only ("looks like: 32-bit (A4000)"), worked out from the name as shown now (the stored
 * guess may be an old blanket default); null when the name says nothing. Null for a confirmed row, a stand-in row, or
 * anywhere but ROM:. The words of a row: its bus once set, 'not set' until then.
 */
export function romBusChoice(l: Listing | null, e: FsEntry): { looksLike: string | null } | null {
  if (romPlace(l) !== 'rom' || e.romJob?.placeholder || !e.rom || e.rom.busConfirmed !== false) return null;
  const m = machineFromName(e.name);
  return { looksLike: m ? `looks like: ${m.bus}-bit (${m.machine})` : null };
}
export const romBusWords = (e: FsEntry) => (!e.rom ? '—' : e.rom.busConfirmed === false ? 'not set' : `${e.rom.bus}-bit`);

/** The ROM: id a ROM: row's path names (ROM:/<id>), or null. */
export function romIdOf(e: FsEntry): string | null {
  const p = parsePath(e.path);
  return p?.device === 'ROM' && p.segments.length === 1 ? p.segments[0] : null;
}

/** A ROM board's image has no bytes here: only ROM: takes a copy of it (a fetch job); anywhere else says this. */
export const ROM_COPY_TO_ROM_FIRST = 'Copy it to ROM: first';

/** Why a copy of a board's images (`src` a board) may not land in `dst`: only ROM: takes them. */
export function romCopyReason(src: Listing | null, dst: Listing | null): string | null {
  return romPlace(src) === 'board' && romPlace(dst) !== 'rom' ? ROM_COPY_TO_ROM_FIRST : null;
}

/**
 * The board a ROM operation's jobs run on (a copy onto a board adds, a copy off one fetches, a delete on one removes):
 * the board `dest` is, else the board of the first source; null when no board is involved. The pane follows that
 * board's job list (one job id stands for every job of the op).
 */
export function romBoardOfOp(dest: string, sources: string[]): string | null {
  for (const x of [dest, ...sources]) {
    const p = parsePath(x);
    if (p?.device === 'WIFIROM' && p.segments.length >= 1) return p.segments[0];
  }
  return null;
}

/**
 * R5: nothing is copied, moved or downloaded out of a board's queue or NET: itself. A volume's files are (NET: volumes,
 * spec 2026-10-30 §4.5); a board's root lists places, so it asks for one.
 */
export function copyOutReason(l: Listing | null): string | null {
  if (!l || !inNet(l.path) || isNetVolume(l)) return null;
  return netBoardRoot(l.path) !== null ? NET_OPEN_VOLUME : NET_COPY_OUT;
}

/**
 * A pane on its way to another place: `load` has set its path, while its listing is still the place it left. Copy and a
 * drop on the pane must not aim at that listing. Refreshing the place it shows is not this, nor is a place it could not read.
 */
export const unsettled = (p: { loading: boolean; listing: Listing | null; path: string }) => p.loading && !!p.listing && p.listing.path !== p.path;
export const OTHER_PANE_OPENING = 'The other pane is still opening its place';
export const PANE_OPENING = 'This pane is still opening its place';

/**
 * What every command that would write to a volume says when the board cannot write (spec 2026-10-31 §4.2: "Writing is
 * off in Transfer", the Transfer or firmware it needs); null for a volume it can write to, and anywhere else.
 */
export function netVolumeReason(l: Listing | null): string | null {
  return isNetVolume(l) && !l!.writable ? l!.readOnlyReason ?? NET_READ_ONLY : null;
}

/** NET: rows outside a volume are queue rows: nothing renames them, makes folders, sets protection or edits a comment there. */
export function netReadOnly(l: Listing | null): boolean {
  return !!l && inNet(l.path) && !isNetVolume(l);
}

/** A STASH: row the board or a commit has not finished, or one that failed: not a stored file yet (stash-driver marksOf). */
const unfinished = (e: FsEntry) => e.marks.some((m) => m.startsWith('arriving') || m.startsWith('failed'));

/** The reason a STASH: file that failed to arrive is not copied, moved or downloaded: it holds no bytes (Delete clears it). */
export const FAILED_ROW = 'It did not arrive whole — nothing to copy; delete it and send it again';

/** FAILED_ROW when any picked row failed to arrive (its `failed — …` mark), else null. */
export function failedReason(picked: FsEntry[]): string | null {
  return picked.some((e) => e.marks.some((m) => m.startsWith('failed'))) ? FAILED_ROW : null;
}

/** What Add to library (and filing onto a shelf) says when something picked is no disk image. */
export const SELECT_IMAGES = 'Select disk images (ADF, ADZ, DMS, DMZ, HFE) to add them';

/** Add to library takes stored disk images in STASH: itself (R8), never members of an archive. */
/** `filing`: Copy or Move onto LIBRARY: (Files 2 R4), which also files a disk image the library already has. */
export function addToLibraryReason(l: Listing | null, picked: FsEntry[], opts: { filing?: boolean } = {}): string | null {
  if (!l || !inStash(l.path)) return 'Open STASH: to add its disk images to the library';
  if (picked.length === 0) return 'Select something first';
  if (l.readOnlyReason === 'archive') return 'Copy it out of the archive first';
  if (!opts.filing && picked.some((e) => e.marks.includes('in the library'))) return 'Already in the library';
  const image = (e: FsEntry) => (e.kind === 'file' || e.kind === 'archive') && !unfinished(e) && libraryEligible(e.name, e.size ?? 0);
  return picked.every(image) ? null : SELECT_IMAGES;
}

/**
 * Undo puts a disk back a version; STASH: keeps no versions. So a copy or move that writes into STASH:, or a move that
 * takes files out of it, is never offered Undo: restoring the disk alone would leave half of it done (or, for a move
 * out of STASH:, lose the files).
 */
export function offersUndo(op: 'copy' | 'move', sources: readonly string[], dest: string): boolean {
  // A send to the Amiga is no disk version either (increment 3): Delete in NET: cancels it.
  if (inStash(dest) || inNet(dest)) return false;
  return op === 'copy' || !sources.some(inStash);
}

/**
 * The place a toast names: the disk's label, a LIBRARY: shelf or title by its last crumb ("Demos", "LIBRARY:"),
 * STASH:, a board by its name (the last crumb), else "the other side".
 */
export function placeOf(l: Listing | null): string {
  if (l?.disk) return l.disk.label;
  if (l?.library) return l.crumbs.at(-1)?.label ?? 'LIBRARY:';
  // The board's crumb, before its Queue crumb (NET: volumes, spec 2026-10-30 §4.3).
  if (netBoardOf(l)) return l!.crumbs.at(-2)?.label ?? 'the board';
  return l && inStash(l.path) ? 'STASH:' : 'the other side';
}

/**
 * Exactly where a new file lands, for a dialog that must say so before it writes: an Amiga volume by its Amiga path
 * ("Work:Devs"), a disk by its label and drawers ("Boot/Devs"), a STASH: folder by its path; anywhere else placeOf.
 */
export function exactPlaceOf(l: Listing | null): string {
  if (l?.net?.amigaPath) return l.net.amigaPath;
  if (l?.disk) {
    const at = l.crumbs.findLastIndex((c) => c.label === l.disk!.label);
    return [l.disk.label, ...(at < 0 ? [] : l.crumbs.slice(at + 1).map((c) => c.label))].join('/');
  }
  return l && inStash(l.path) ? l.path : placeOf(l);
}

const plural = (n: number, word: string) => `${n} ${word}${n === 1 ? '' : 's'}`;

/**
 * Where Up one level goes from a place: the crumb before the last, passing over a title that opens straight into its
 * one disk (`through`, ruling 2026-11-16) -- going up from that disk is going up from the title. Null at a root.
 */
export function upCrumb<C extends { path: string; through?: boolean }>(crumbs: C[]): C | null {
  for (let i = crumbs.length - 2; i >= 0; i--) if (!crumbs[i].through) return crumbs[i];
  return null;
}

/**
 * Where a pane is once `listing` lands for the path it asked: a title with one disk answers with that disk's root
 * (ruling 2026-11-16), and the pane, its address and its Up are then the disk's. Any other answer is where it asked.
 */
export function landedPath(asked: string, listing: Pick<Listing, 'path' | 'crumbs' | 'diskBase'>): string {
  if (listing.path === asked) return asked;
  const p = parsePath(asked);
  const want = p ? formatPath(p) : asked;
  // Only the disk's ROOT answers for its title: a folder inside it (a stale listing still on screen, review 2026-11-16)
  // is not where the title's address is, though its crumbs pass through the title too.
  const title = listing.crumbs[listing.crumbs.length - 2];
  return listing.path === listing.diskBase && title?.through === true && title.path === want ? listing.path : asked;
}

/** "Disk 1" or "SysInfo · Disk 1": the place a disk-side dialog names. */
export function placeName(where: { title: string; label: string } | null): string {
  return where ? `${where.title} · ${where.label}` : 'this disk';
}

/**
 * Inside a disk, the place the phone's Add files button names (tester report 2026-11-14: a crumb "Disk 1" did not read
 * as the inside of the ADF he had made): the title and the disk, then the folders shown -- "Empty · Disk 1",
 * "Empty · Disk 1/Docs". A label that already names the title ("Turrican (Disk 1)") is said alone. Null outside a disk.
 */
export function insideDiskPlace(l: Listing | null): string | null {
  if (!l?.disk) return null;
  const at = l.crumbs.findLastIndex((c) => c.label === l.disk!.label);
  return [diskPlace(l.disk), ...(at < 0 ? [] : l.crumbs.slice(at + 1).map((c) => c.label))].join('/');
}

/**
 * A disk as a person reads it: "Empty · Disk 1"; a label that already names its title ("Turrican (Disk 1)") alone.
 * With `folder` (from the disk's root, names joined by '/', '' for the root), the place inside it: "Empty · Disk 1/Docs"
 * -- the drop review's destination says this, not "/" (follow-up to the phone's Add files, 2026-11-15).
 */
export function diskPlace(disk: { title: string; label: string }, folder = ''): string {
  const { title, label } = disk;
  const named = title && !label.includes(title) ? placeName(disk) : label;
  return folder ? `${named}/${folder}` : named;
}

/**
 * Whether a crumb is the disk image itself, not a folder (tester report 2026-11-15: "LIBRARY: Empty / Disk 1" read as
 * a folder, "I have to upload them to disk1/"): the crumb at the listing's diskBase. The pane and the Copy to picker
 * mark it with a disk glyph.
 */
export function isDiskCrumb(l: Pick<Listing, 'diskBase'> | null, path: string): boolean {
  return !!l?.diskBase && l.diskBase === path;
}

/**
 * What a delete of `entries` removes, counting everything inside a folder (the Browse page's bulk-delete words):
 * "“ReadMe”", "“C” and the 2 files in it", "3 files and 1 folder".
 */
export function deleteWhat(entries: FsEntry[]): string {
  let files = 0; let folders = 0;
  for (const e of entries) {
    if (e.kind === 'file') { files++; continue; }
    folders += 1 + (e.inside?.folders ?? 0); files += e.inside?.files ?? 0;
  }
  const counted = [files ? plural(files, 'file') : '', folders ? plural(folders, 'folder') : ''].filter(Boolean).join(' and ');
  if (entries.length !== 1) return counted;
  const e = entries[0];
  const within = e.inside ? [e.inside.files ? plural(e.inside.files, 'file') : '', e.inside.folders ? plural(e.inside.folders, 'folder') : '']
    .filter(Boolean).join(' and ') : '';
  return within ? `“${e.name}” and the ${within} in it` : `“${e.name}”`;
}

/**
 * Delete in NET: (R4) cancels what still waits or is on its way and clears what finished, by each row's state mark
 * (transferState's words). No versions are kept, and the words promise none.
 */
function netDeleteText(entries: FsEntry[]): string {
  const active = entries.filter((e) => e.marks[0] !== undefined && isActiveTransferText(e.marks[0])).length;
  const done = entries.length - active;
  if (active && done) return `Cancel ${plural(active, 'waiting file')} and clear ${done} finished?`;
  return active ? `Cancel ${plural(active, 'waiting file')}?` : `Clear ${plural(done, 'finished file')}?`;
}

/**
 * The delete confirm's sentence. A disk keeps every version, so its delete can be undone from History; STASH: keeps no
 * versions (ruling 8), so it says so and counts the items picked (a STASH: folder does not say what it holds); NET:
 * cancels or clears; LIBRARY: above the disks deletes collections, never their titles.
 */
export type DeleteWhere = { title: string; label: string } | 'STASH:' | 'NET:' | 'LIBRARY:' | 'AMIGA' | 'ROM:' | 'WIFIROM:' | null;

/** A delete on a volume (spec 2026-10-31 W3): always confirmed, names what goes, and says it cannot be undone. */
function amigaDeleteText(entries: FsEntry[]): string {
  const drawers = entries.filter((e) => e.kind === 'dir').length;
  const tail = 'from the Amiga? This cannot be undone.';
  if (entries.length === 1) return drawers ? `Delete the drawer “${entries[0].name}” and everything in it ${tail}` : `Delete “${entries[0].name}” ${tail}`;
  const inside = drawers === 0 ? '' : ` (${plural(drawers, 'drawer')}, with everything in ${drawers === 1 ? 'it' : 'them'})`;
  return `Delete ${entries.length} items${inside} ${tail}`;
}

export function deleteText(entries: FsEntry[], where: DeleteWhere): string {
  // Above the disks only collections are deleted (Files 2 §3.2): their titles stay.
  if (where === 'LIBRARY:') {
    return entries.length === 1 ? `Delete the collection “${entries[0].name}”? Its titles stay in the library.`
      : `Delete ${entries.length} collections? Their titles stay in the library.`;
  }
  if (where === 'NET:') return netDeleteText(entries);
  if (where === 'AMIGA') return amigaDeleteText(entries);
  if (where === 'ROM:') {
    const what = entries.length === 1 ? `“${entries[0].name}”` : `${entries.length} ROMs`;
    return `Delete ${what} from ROM:? Copies on boards stay. This cannot be undone.`;
  }
  if (where === 'WIFIROM:') {
    const what = entries.length === 1 ? `“${entries[0].name}”` : `${entries.length} ROMs`;
    return `Remove ${what} from the board? The board does it when it can; ROM: keeps any copy it has.`;
  }
  if (where === 'STASH:') {
    const what = entries.length === 1 ? `“${entries[0].name}”` : `${entries.length} items`;
    return `Delete ${what} from STASH:? This cannot be undone.`;
  }
  return `Delete ${deleteWhat(entries)} from ${placeName(where)}? A new version keeps the old ones.`;
}

/** What a delete in the place `l` shows (deleteText's `where` from the listing). */
export function deleteWhere(l: Listing | null): DeleteWhere {
  if (!l) return null;
  const rom = romPlace(l);
  if (rom) return rom === 'rom' ? 'ROM:' : 'WIFIROM:';
  if (isNetVolume(l)) return 'AMIGA';
  if (inNet(l.path)) return 'NET:';
  if (l.library && !l.disk) return 'LIBRARY:';
  return inStash(l.path) ? 'STASH:' : l.disk;
}

export function deleteWords(entries: FsEntry[], l: Listing): string {
  return deleteText(entries, deleteWhere(l));
}
