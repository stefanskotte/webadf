// What a refused or failed ROM job says, in words. Client-safe: no @/db (the ROM card and Files use it as the server does).

export type RomJobRefusal =
  | 'not_found' | 'not_rom' | 'offline' | 'no_report' | 'amiga_off' | 'adapter_error' | 'bus_mismatch' | 'bus_unconfirmed' | 'no_room' | 'restart_32_later' | 'bad_args' | 'running' | 'default_hidden' | 'key_taken'
  | 'fw_not_due' | 'no_swd';

export const JOB_WORDS: Record<RomJobRefusal, string> = {
  not_found: 'Board not found',
  not_rom: 'Not a ROM board',
  offline: 'Board is offline',
  no_report: "The board hasn't reported its ROMs yet",
  amiga_off: 'Amiga is off',
  adapter_error: "An adapter isn't answering properly",
  bus_mismatch: 'This ROM is for a different bus width than the board (16-bit and 32-bit boards cannot swap ROMs)',
  bus_unconfirmed: 'Set which Amiga this ROM is for in ROM: first',
  no_room: 'Not enough room left on the board',
  restart_32_later: 'Restart on 32-bit boards comes later',
  bad_args: 'The board cannot take that',
  running: 'That ROM is running now; restart into another one first',
  default_hidden: "The default ROM can't be hidden from the menu",
  key_taken: 'Another ROM on this board already has that start-up key',
  fw_not_due: 'The adapters have no firmware update waiting',
  no_swd: 'This board cannot rescue an adapter (it has no SWD wires to it)',
};

/** What the main board says when a job fails (its exact error strings), in words. */
export const BOARD_ERROR_WORDS: Record<string, string> = {
  // The banner, the start-up check and the boot menu: the adapter answers BUSY to changes while any of them runs.
  'busy: the Amiga is in the boot menu or ROM switch': 'Close the boot menu on the Amiga and try again',
  'busy: the boot menu is open on the Amiga': 'Close the boot menu on the Amiga and try again',   // older main boards
  'busy: the adapter is busy, try again': 'The adapter is busy: try again in a moment',
  "the adapter's firmware is too old for the boot menu": "The adapter's firmware is too old for the boot menu",
  "the menu settings don't fit": "The menu settings don't fit on the adapter",
  // Boot once (rom_jobs.c ERR_BOOT_32, ERR_BOOT_OLD, ERR_CRC, ERR_NO_ROOM, ERR_WRONG_BUS).
  'restart on 32-bit boards comes later': JOB_WORDS.restart_32_later,
  "the adapter's firmware is too old for Boot once": "The adapter's firmware is too old for Boot once: update the adapter",
  'crc mismatch': 'The ROM arrived damaged: try again',
  'no room': JOB_WORDS.no_room,
  'wrong bus': 'The board is now a different bus width than this ROM',
  'not found': 'That ROM is no longer on the board',
  // Update now for the adapters (fwadapter, the main board's adapter_update.c error words).
  'needs SWD install': 'This adapter needs a one-time SWD install before it can update over the link',
  'the firmware arrived damaged': 'The new firmware arrived damaged: try again',
  'the adapter refused the firmware': 'The adapter refused the new firmware',
  'the new firmware did not start': 'The new firmware did not start; the adapter went back to its old one',
  'no answer after the restart': 'The adapter did not answer after the restart: reset the Amiga and look again',
  'the new firmware did not keep itself': 'The new firmware did not keep itself; the adapter went back to its old one',
  'the adapter did not restart': 'The adapter did not restart into the new firmware',
  // Rescue adapter (rescue, the combined board's adapter_rescue.h and swd_rp2350.c words).
  'this board has no SWD to the adapters': 'This board cannot rescue an adapter (it has no SWD wires to it)',
  'this board has no SWD to that adapter': 'This board cannot rescue that adapter (it has no SWD wires to it)',
  'adapter not powered': 'That adapter has no power: switch the Amiga on and try again',
  'no SWD answer from the adapter': 'The adapter did not answer on SWD: check its cable and that the Amiga is on',
  'the adapter is not an RP2350': 'That is not a wifirom adapter on the cable',
  'the read-back failed': "The adapter's flash did not read back as written: try again",
};

/** A main board from before Boot once answers a boot job "bad job" (it does not know the kind). */
export const BOOT_OLD_MAIN_BOARD = "Update the main board's firmware to use Boot once";

/** A refusal code from the jobs route in words; anything unknown as itself. */
export function refusalWords(reason: string): string {
  return (JOB_WORDS as Record<string, string>)[reason] ?? BOARD_ERROR_WORDS[reason] ?? reason.replace(/_/g, ' ');
}

/** What a ROM row in Files says while its job runs (job-rows.ts), and once it failed. */
export const ROW_WORDS = {
  waiting: 'Waiting for the board',
  copying: 'Copying…',
  removing: 'Removing…',
} as const;

/** A Boot once in Files (job-rows.ts) and on the card (card-look.ts): on its way, and done. */
export const bootingWords = (name: string) => `Booting ${name} once…`;
export const bootedWords = (name: string) => `Booted ${name} once`;

/** A board image on its way to ROM: (a fetch job). */
export const fetchingWords = (board: string) => `Fetching from ${board}…`;

/**
 * Why a job did not work: the 5-minute expiry, the board's own error in words, or that it said so. `kind`: a boot job's
 * "bad job" is a main board too old for Boot once (other kinds keep the board's words).
 */
export function jobFailure(state: 'failed' | 'expired', error: string | null, kind?: string): string {
  if (state === 'expired') return 'the board did not answer within 5 minutes';
  if (kind === 'boot' && error === 'bad job') return BOOT_OLD_MAIN_BOARD;
  return error ? refusalWords(error) : 'the board said it failed';
}

/** A failed row: "Failed: the board did not answer within 5 minutes". */
export const failedWords = (why: string) => `Failed: ${why}`;
