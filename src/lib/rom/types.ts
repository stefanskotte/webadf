// Client-safe: no @/db here.
export type RomRow = {
  id: string;
  name: string;
  detectedName: string | null;
  kind: 'kickstart' | 'other';
  ver: number | null;
  rev: number | null;
  size: number;
  bus: 16 | 32;
  crc32: string;
  sha256: string;
  createdAt: string;
};
