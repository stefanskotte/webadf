// Port of wifi-rom/firmware/tools/romslot.py `normalise`: finds the layout of
// a Kickstart dump (byte-swapped, word-swapped, split pairs ...) and returns
// the one canonical form (big-endian, whole image). Pure and client-safe: the
// browser runs this before upload. No zip and no Cloanto decryption here.

export type RomInput = { name: string; bytes: Uint8Array };

export class RomLayoutError extends Error {
  constructor(message: string) {
    super(message);
    this.name = 'RomLayoutError';
  }
}

const SIZES = [256 * 1024, 512 * 1024];
const CLOANTO_MAGIC = 'AMIROMTYPE1';

function swap16(b: Uint8Array): Uint8Array {
  const o = new Uint8Array(b.length);
  for (let i = 0; i + 1 < b.length; i += 2) {
    o[i] = b[i + 1];
    o[i + 1] = b[i];
  }
  return o;
}

/** ABCD -> CDAB */
function swapWords32(b: Uint8Array): Uint8Array {
  const o = new Uint8Array(b.length);
  for (let i = 0; i + 3 < b.length; i += 4) {
    o[i] = b[i + 2];
    o[i + 1] = b[i + 3];
    o[i + 2] = b[i];
    o[i + 3] = b[i + 1];
  }
  return o;
}

/** ABCD -> DCBA */
function reverse32(b: Uint8Array): Uint8Array {
  const o = new Uint8Array(b.length);
  for (let i = 0; i + 3 < b.length; i += 4) {
    o[i] = b[i + 3];
    o[i + 1] = b[i + 2];
    o[i + 2] = b[i + 1];
    o[i + 3] = b[i];
  }
  return o;
}

export const SINGLE_LAYOUTS: ReadonlyArray<readonly [string, (b: Uint8Array) => Uint8Array]> = [
  ['as is', (b) => b],
  ['byte-swapped', swap16],
  ['word-swapped (32-bit)', swapWords32],
  ['byte-reversed (32-bit)', reverse32],
];

/** a's units first, then b's: unit 2 joins 32-bit hi/lo halves, unit 1 joins even/odd bytes. */
function interleave(a: Uint8Array, b: Uint8Array, unit: number): Uint8Array {
  const out = new Uint8Array(a.length + b.length);
  const step = 2 * unit;
  for (let i = 0, o = 0; i < a.length; i += unit, o += step) {
    for (let k = 0; k < unit; k++) {
      out[o + k] = a[i + k];
      out[o + unit + k] = b[i + k];
    }
  }
  return out;
}

/** Sum of all big-endian 32-bit words with end-around carry must be 0xFFFFFFFF. */
export function kickChecksumOk(rom: Uint8Array): boolean {
  if (rom.length < 4) return false;
  const dv = new DataView(rom.buffer, rom.byteOffset, rom.byteLength);
  let s = 0;
  for (let i = 0; i + 3 < rom.length; i += 4) {
    s += dv.getUint32(i);
    if (s > 0xffffffff) s = (s % 0x100000000) + 1;
  }
  return s === 0xffffffff;
}

/** The 68k reset signature at the start: 11 1x 4E F9. */
export function hasResetSignature(rom: Uint8Array): boolean {
  return rom.length >= 4 && rom[0] === 0x11 && (rom[1] & 0xf0) === 0x10 && rom[2] === 0x4e && rom[3] === 0xf9;
}

function score(rom: Uint8Array): number {
  return (kickChecksumOk(rom) ? 2 : 0) + (hasResetSignature(rom) ? 1 : 0);
}

function sameBytes(a: Uint8Array, b: Uint8Array): boolean {
  if (a.length !== b.length) return false;
  for (let i = 0; i < a.length; i++) if (a[i] !== b[i]) return false;
  return true;
}

function isEncrypted(bytes: Uint8Array): boolean {
  if (bytes.length < CLOANTO_MAGIC.length) return false;
  for (let i = 0; i < CLOANTO_MAGIC.length; i++) if (bytes[i] !== CLOANTO_MAGIC.charCodeAt(i)) return false;
  return true;
}

function baseName(n: string): string {
  return n.split(/[\\/]/).pop() ?? n;
}

type Candidate = { score: number; desc: string; img: Uint8Array };

/** What a single file that is no Kickstart in any layout says when it is refused (`strict`). */
export const notAKickstartAlone = (name: string) =>
  `${baseName(name)}: not a Kickstart image on its own — if it is one half of a split ROM, copy both halves together`;

/**
 * `strict` (every way into the library but the board's copy-back): a single file that scores 0 in every layout is
 * refused (notAKickstartAlone) rather than kept as is -- a lone half of a split pair is the usual case.
 */
export function normaliseRom(inputs: RomInput[], opts: { strict?: boolean } = {}): { image: Uint8Array; layout: string; warnings: string[] } {
  for (const f of inputs) {
    if (isEncrypted(f.bytes)) throw new RomLayoutError('Encrypted Amiga Forever ROM: decrypt it first');
  }
  const candidates: Candidate[] = [];

  if (inputs.length === 1) {
    const { name, bytes } = inputs[0];
    if (!SIZES.includes(bytes.length)) {
      throw new RomLayoutError(
        `${name}: ${bytes.length} bytes; only 256 KB and 512 KB images are supported` +
          (bytes.length === 1 << 20 ? ' (1 MB images are for 32-bit machines with extended ROMs)'
            : bytes.length === 128 * 1024 ? ' (a 128 KB file is one half of a split ROM: copy both halves together)' : ''),
      );
    }
    for (const [desc, f] of SINGLE_LAYOUTS) {
      const img = f(bytes);
      candidates.push({ score: score(img), desc, img });
    }
  } else if (inputs.length === 2) {
    const [fa, fb] = inputs;
    if (fa.bytes.length !== fb.bytes.length || !SIZES.includes(fa.bytes.length * 2)) {
      throw new RomLayoutError(
        `a split pair must be two files of the same size, 128 or 256 KB each ` +
          `(got ${fa.bytes.length} and ${fb.bytes.length} bytes)`,
      );
    }
    const orders: Array<[Uint8Array, Uint8Array, string]> = [
      [fa.bytes, fb.bytes, `${baseName(fa.name)} first`],
      [fb.bytes, fa.bytes, `${baseName(fb.name)} first`],
    ];
    for (const [first, second, order] of orders) {
      for (const [unit, kind] of [
        [2, '32-bit hi/lo pair'],
        [1, 'even/odd byte pair'],
      ] as const) {
        for (const [desc, f] of SINGLE_LAYOUTS) {
          if (unit === 1 && desc !== 'as is') continue; // byte pairs have no swaps inside a file
          if (unit === 2 && desc !== 'as is' && desc !== 'byte-swapped') continue;
          const img = unit === 2 ? interleave(f(first), f(second), 2) : interleave(first, second, 1);
          candidates.push({
            score: score(img),
            desc: `${kind}, ${order}` + (desc === 'as is' ? '' : `, halves ${desc}`),
            img,
          });
        }
      }
    }
  } else {
    throw new RomLayoutError('give one ROM file, or two files of a split pair');
  }

  // Array.prototype.sort is stable, like Python's: ties keep generation order.
  candidates.sort((x, y) => y.score - x.score);
  const best = candidates[0];
  const warnings: string[] = [];

  if (best.score === 0) {
    if (inputs.length === 1) {
      if (opts.strict) throw new RomLayoutError(notAKickstartAlone(inputs[0].name));
      return {
        image: inputs[0].bytes,
        layout: 'as is',
        warnings: ['no Kickstart checksum or reset signature found in any layout; kept as is'],
      };
    }
    throw new RomLayoutError('no ordering of the pair gives a valid Kickstart');
  }
  if (best.score >= 2) {
    const ver = new DataView(best.img.buffer, best.img.byteOffset, best.img.byteLength).getUint16(12);
    if (ver < 34) {
      warnings.push(
        'Kickstart older than 1.3 is not supported: it may not boot, and can leave the machine in a state its next Kickstart trips over',
      );
    }
  }
  if (best.score < 3) {
    warnings.push(best.score === 1 ? 'Kickstart checksum does not add up' : 'no reset signature');
  }
  const tie = candidates.find((c) => c.score === best.score && !sameBytes(c.img, best.img));
  if (tie) warnings.push(`also matches ${tie.desc}; check the result`);

  return { image: best.img, layout: best.desc, warnings };
}
