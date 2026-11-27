// Browser side of adding a ROM to the library: normalise to the canonical image, hash that, then
// check -> presign -> PUT -> POST /api/roms. No @/db, no Node-only imports.
import { hashBlob } from '@/lib/browser-hash';
import { putPresigned } from '@/lib/blob-upload';
import { normaliseRom } from './layout';
import type { RomRow } from './types';

export async function ingestRomFiles(
  files: File[], io: { fetch: typeof fetch },
): Promise<{ rom: RomRow; existed: boolean; warnings: string[] }> {
  const inputs = await Promise.all(files.map(async (f) => ({ name: f.name, bytes: new Uint8Array(await f.arrayBuffer()) })));
  // RomLayoutError propagates unchanged.
  const { image, warnings } = normaliseRom(inputs);
  const blob = new Blob([image as BlobPart]);
  const sha256 = await hashBlob(blob);

  async function post(path: string, body: unknown) {
    const res = await io.fetch(path, {
      method: 'POST', headers: { 'content-type': 'application/json' }, body: JSON.stringify(body),
    });
    if (!res.ok) throw new Error(`${path} -> ${res.status} ${await res.text()}`);
    return res.json();
  }

  const { missing } = await post('/api/ingest/check', { hashes: [sha256] }) as { missing: string[] };
  if (missing.includes(sha256)) {
    const presign = () => post('/api/ingest/presign', { files: [{ sha256, sizeBytes: image.length }] })
      .then((r: { uploads: Array<{ url: string }> }) => r.uploads[0]?.url ?? null, () => null);
    const url = await presign();
    if (!url) throw new Error('could not get an upload URL');
    const outcome = await putPresigned(url, blob, presign, io.fetch);
    if (outcome === 'failed') throw new Error('upload failed');
  }

  const sourceName = files.map((f) => f.name).join(' + ');
  const { rom, existed } = await post('/api/roms', { sha256, size: image.length, sourceName });
  return { rom, existed, warnings };
}
