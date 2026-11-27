// What a refused or failed ROM job says, in words. Client-safe: no @/db (the ROM card and Files use it as the server does).

export type RomJobRefusal =
  | 'not_found' | 'not_rom' | 'offline' | 'amiga_off' | 'bus_mismatch' | 'no_room' | 'restart_32_later' | 'bad_args' | 'running';

export const JOB_WORDS: Record<RomJobRefusal, string> = {
  not_found: 'Board not found',
  not_rom: 'Not a ROM board',
  offline: 'Board is offline',
  amiga_off: 'Amiga is off',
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
