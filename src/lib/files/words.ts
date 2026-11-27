// The words for a refused Files operation. Client-safe: types only.
import { isMountedReason } from '../mount-wording';
import { amigaNameProblem } from './path';
import type { RefusalCode } from './types';
import { isNetWords, NET_COPY_OUT, NET_DROP_TO_STASH, NET_MOVE_IN, NET_OPEN_VOLUME, NET_PICK_BOARD, NET_READ_ONLY } from './net-rules';
import { isKeptWords } from '../remote-browse';
import { queueFullWords } from '../send-limits';
import { ADDED_UNFILED, COLLECTION_EXISTS, SHELF_WORDS } from './shelf-rules';

const REMOVE_FAILED = 'copied, but the original could not be removed';
/** = StashBusy's message (stash.ts, server-only): a STASH: file the board has not finished sending. */
const STILL_ARRIVING = 'still arriving from the Amiga';

/** The detail of a refusal of two sources with one name: refusalWords says it with the name. */
export const twoSourcesNamed = (name: string) => `two sources are named ${name}`;
const TWO_NAMED = /^two sources are named (.+)$/;
/** An entry's name inside a disk: amigaNameProblem's word, then where (disks-as-folders.ts). */
const NAME_AT = /^(empty|too-long|bad-char) at (.+)$/;

/** `detail` is whatever the engine sent (ops.ts); every code reads naturally with or without it. */
export function refusalWords(code: RefusalCode, detail?: string): string {
  // A move whose copy landed but whose removal was refused: the code is the removal's.
  if (detail === REMOVE_FAILED) return `Copied, but the original could not be removed — ${refusalWords(code)}`;
  // Why a board's Amiga cannot be read or written now, and NET: volumes' own refusals: the sentence as it is.
  if (detail && (isNetWords(detail) || detail === NET_DROP_TO_STASH || isKeptWords(detail))) return `${detail}.`;
  switch (code) {
    case 'disk_full': return detail ? `Not enough room on the disk — ${detail}` : 'Not enough room on the disk.';
    case 'read_only':
      if (detail === 'hfe_read_only' || detail === 'no_filesystem') return refusalWords(detail);
      if (detail === 'archive') return 'Archives are read-only — copy files out of them.';
      // WIFIROM: (rom boards, wifirom-driver.ts): the board list, and a board that cannot take jobs.
      if (detail && detail in ROM_READ_ONLY) return ROM_READ_ONLY[detail];
      if (detail === NET_PICK_BOARD || detail === NET_READ_ONLY || detail === NET_OPEN_VOLUME) return `${detail}.`;
      if (detail && !isMountedReason(detail)) return 'This disk is read-only.';
      return refusalWords('mounted', detail);
    case 'mounted': return detail
      ? `This disk is in a drive (${detail}). Eject it to change it.` : 'This disk is in a drive. Eject it to change it.';
    case 'conflict': return 'The disk changed — the pane has been refreshed.';
    case 'cycle': return 'A folder cannot go inside itself.';
    case 'bad_name': {
      const at = detail && NAME_AT.exec(detail);
      if (at) return `${at[2]}: ${refusalWords('bad_name', at[1])}`;
      if (detail === 'comment') return 'Comments can only use Latin-1 characters.';
      if (detail === 'empty') return 'Type a name.';
      if (detail === 'too-long') return 'AmigaDOS names are at most 30 characters.';
      if (detail === 'collection-too-long') return 'Collection names are at most 80 characters.';
      if (detail === 'bad-char') return 'Names cannot contain : or /, or characters an Amiga cannot show.';
      return 'AmigaDOS names are at most 30 characters, without : or /.';
    }
    case 'name_exists': {
      if (detail === 'same file') return 'That is the same file.';
      const twin = detail && TWO_NAMED.exec(detail);
      if (twin) return `Two of the chosen items are named ${twin[1]}.`;
      if (detail === COLLECTION_EXISTS) return `${COLLECTION_EXISTS}.`;
      return 'Something with that name is already there.';
    }
    case 'comment_too_long': return 'Comments are at most 79 characters.';
    case 'not_found': return detail === ADDED_UNFILED ? `${ADDED_UNFILED}.` : 'That is no longer there.';
    case 'hfe_read_only': return 'HFE disks are read-only.';
    case 'no_filesystem': return 'This disk has no AmigaDOS filesystem.';
    case 'unsupported':
      if (detail === STILL_ARRIVING) return 'That is still arriving from the Amiga.';
      if (detail === NET_COPY_OUT || detail === NET_MOVE_IN) return `${detail}.`;
      if (detail && /^.+ is empty$/.test(detail)) return `${detail} — nothing was sent.`;
      if (detail && SHELF_WORDS.includes(detail)) return detail.endsWith('.') ? detail : `${detail}.`;
      return detail ? `Not supported: ${detail}.` : 'That is not supported.';
    case 'blob_unavailable': return 'The disk image could not be read. Try again in a moment.';
    case 'failed': return detail ? `Something went wrong: ${detail}.` : 'Something went wrong.';
    case 'stash_full': return 'STASH: holds 500 files / 256 MB; delete some first.';
    case 'queue_full': return queueFullWords();
    case 'too_large': return detail ? `Too large — ${detail}.` : 'That file is too large.';
    case 'archive_unreadable': return "Can't open this archive. You can still download it.";
    case 'not_a_disk_image': return detail
      ? `Not a disk image the library takes — ${detail}.` : 'Only disk images (ADF, ADZ, DMS, DMZ, HFE) go into the library.';
  }
}

/**
 * Why `name` (trimmed, as the server trims it) cannot be an AmigaDOS volume name, in words, or null: what a rename or a
 * Create ADF says before it sends anything (review 2026-11-16), as the Create ADF dialog does.
 */
export function volumeNameWords(name: string): string | null {
  const problem = amigaNameProblem(name.trim());
  return problem ? refusalWords('bad_name', problem) : null;
}

/** What WIFIROM:'s read-only reasons say (wifirom-driver.ts). */
const ROM_READ_ONLY: Record<string, string> = {
  'pick a board': 'Open a board to see its ROMs.',
  'Board is offline': 'Board is offline — nothing can change on it until it is back.',
  'Amiga is off': 'Amiga is off — switch it on to change the board’s ROMs.',
};
