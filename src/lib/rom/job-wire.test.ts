import { describe, it, expect } from 'vitest';
import { canRescue, romJobArgsSchemas } from './job-wire';
import { BOARD_ERROR_WORDS, JOB_WORDS, refusalWords } from './job-words';

describe('rescue job (combined board rev D: the adapter written over SWD)', () => {
  it('names one adapter, always', () => {
    expect(romJobArgsSchemas.rescue.safeParse({ port: 'a' }).success).toBe(true);
    expect(romJobArgsSchemas.rescue.safeParse({ port: 'b' }).success).toBe(true);
    expect(romJobArgsSchemas.rescue.safeParse({}).success).toBe(false);
    expect(romJobArgsSchemas.rescue.safeParse({ port: 'c' }).success).toBe(false);
    expect(romJobArgsSchemas.rescue.safeParse({ port: 0 }).success).toBe(false);
    expect(romJobArgsSchemas.rescue.safeParse({ port: 'a', force: true }).success).toBe(false);
  });

  it('only a combined board takes it', () => {
    expect(canRescue('combo')).toBe(true);
    expect(canRescue('rom')).toBe(false);
    expect(canRescue('floppy')).toBe(false);
    expect(canRescue(null)).toBe(false);
  });

  it("the board's words read as words", () => {
    expect(refusalWords('no_swd')).toBe(JOB_WORDS.no_swd);
    expect(refusalWords('adapter not powered')).toBe(BOARD_ERROR_WORDS['adapter not powered']);
    expect(refusalWords('this board has no SWD to the adapters')).toMatch(/no SWD wires/);
  });
});
