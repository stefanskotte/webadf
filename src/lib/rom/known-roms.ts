// crc32 (8 lowercase hex) of the canonical image -> name and CPU bus width.
// Only entries the project can vouch for; anything else is shown by ver.rev.

export type KnownRom = { name: string; bus: 16 | 32 };

export const KNOWN_ROMS: Record<string, KnownRom> = {
  c4f0f55f: { name: 'Kickstart 1.3 (A500)', bus: 16 },
  c3bdb240: { name: 'Kickstart 2.04 (A500+)', bus: 16 },
  '83028fb5': { name: 'Kickstart 2.05 (A600)', bus: 16 },
  fc24ae0d: { name: 'Kickstart 3.1 (A500/A600/A2000)', bus: 16 },
  '1483a091': { name: 'Kickstart 3.1 (A1200)', bus: 32 },
  d6bae334: { name: 'Kickstart 3.1 (A4000)', bus: 32 },
  '8173d7b6': { name: 'Kickstart 3.2 (47.96)', bus: 16 },
  '4f078456': { name: 'Kickstart 3.2.1 (47.102)', bus: 16 },
};
