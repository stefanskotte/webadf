// Browser side of adding a ROM to the library: normalise to the canonical image here (an early, friendly refusal, and
// the warnings to show), then POST that image to /api/roms, which normalises and stores it again itself. A ROM always
// goes up with its bytes, never by its hash alone. No @/db, no Node-only imports.
import { normaliseRom } from './layout';
import type { RomRow } from './types';

export async function ingestRomFiles(
  files: File[], io: { fetch: typeof fetch },
): Promise<{ rom: RomRow; existed: boolean; warnings: string[] }> {
  const inputs = await Promise.all(files.map(async (f) => ({ name: f.name, bytes: new Uint8Array(await f.arrayBuffer()) })));
  // RomLayoutError propagates unchanged; a lone file that is no Kickstart in any layout is refused (strict).
  const { image, warnings } = normaliseRom(inputs, { strict: true });
  const sourceName = files.map((f) => f.name).join(' + ');
  const res = await io.fetch(`/api/roms?name=${encodeURIComponent(sourceName)}`, {
    method: 'POST', headers: { 'content-type': 'application/octet-stream' }, body: new Blob([image as BlobPart]),
  });
  if (!res.ok) {
    const body = await res.json().catch(() => null) as { error?: string; detail?: string } | null;
    throw new Error(body?.detail ?? (res.status === 413 ? 'too large to be a ROM' : `could not be added (${body?.error ?? res.status})`));
  }
  const out = await res.json() as { rom: RomRow; existed: boolean; warnings?: string[] };
  // The browser's layout warnings (a tie between layouts is only known here) and the server's, each said once.
  return { rom: out.rom, existed: out.existed, warnings: [...new Set([...warnings, ...(out.warnings ?? [])])] };
}
