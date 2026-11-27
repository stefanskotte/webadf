// What a refused or failed ROM job says, in words. Client-safe: no @/db (the ROM card and Files use it as the server does).

export type RomJobRefusal =
  | 'not_found' | 'not_rom' | 'offline' | 'no_report' | 'amiga_off' | 'adapter_error' | 'bus_mismatch' | 'no_room' | 'restart_32_later' | 'bad_args' | 'running';

export const JOB_WORDS: Record<RomJobRefusal, string> = {
  not_found: 'Board not found',
  not_rom: 'Not a ROM board',
  offline: 'Board is offline',
  no_report: "The board hasn't reported its ROMs yet",
  amiga_off: 'Amiga is off',
  adapter_error: "An adapter isn't answering properly",
  bus_mismatch: 'This ROM is for a different bus width than the board (16-bit and 32-bit boards cannot swap ROMs)',
  no_room: 'Not enough room left on the board',
  restart_32_later: 'Restart on 32-bit boards comes later',
  bad_args: 'The board cannot take that',
  running: 'That ROM is running now; restart into another one first',
};

/** A refusal code from the jobs route in words; anything unknown as itself. */
export function refusalWords(reason: string): string {
  return (JOB_WORDS as Record<string, string>)[reason] ?? reason.replace(/_/g, ' ');
}

/** What a ROM row in Files says while its job runs (job-rows.ts), and once it failed. */
export const ROW_WORDS = {
  waiting: 'Waiting for the board',
  copying: 'Copying…',
  removing: 'Removing…',
} as const;

/** A board image on its way to ROM: (a fetch job). */
export const fetchingWords = (board: string) => `Fetching from ${board}…`;

/** Why a job did not work: the 5-minute expiry, the board's own error in words, or that it said so. */
export function jobFailure(state: 'failed' | 'expired', error: string | null): string {
  if (state === 'expired') return 'the board did not answer within 5 minutes';
  return error ? refusalWords(error) : 'the board said it failed';
}

/** A failed row: "Failed: the board did not answer within 5 minutes". */
export const failedWords = (why: string) => `Failed: ${why}`;
