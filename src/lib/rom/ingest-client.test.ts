import { describe, it, expect } from 'vitest';
import { ingestRomFiles } from './ingest-client';
import { makeTestRom, swap16, splitWords } from './test-rom';
import { RomLayoutError } from './layout';

const file = (name: string, b: Uint8Array) => new File([b as BlobPart], name);

function fakeFetch() {
  const posts: Array<{ path: string; body: any }> = [];
  const puts: number[] = [];
  const fetch = (async (url: string, init?: RequestInit) => {
    if (init?.method === 'PUT') { puts.push((init.body as Blob).size); return new Response('', { status: 200 }); }
    const body = JSON.parse(init!.body as string);
    posts.push({ path: url, body });
    if (url === '/api/ingest/check') return Response.json({ missing: body.hashes });
    if (url === '/api/ingest/presign') return Response.json({ uploads: body.files.map((f: any) => ({ sha256: f.sha256, url: 'http://blob/put' })) });
    return Response.json({ rom: { id: 'r1' }, existed: false });
  }) as unknown as typeof globalThis.fetch;
  return { fetch, posts, puts };
}
const romPost = (f: ReturnType<typeof fakeFetch>) => f.posts.find((p) => p.path === '/api/roms')!.body;

describe('ingestRomFiles', () => {
  const rom = makeTestRom({ ver: 40, rev: 68, size: 524288 });

  it('a byte-swapped and a split upload of the same ROM post the same sha256', async () => {
    const a = fakeFetch(); await ingestRomFiles([file('k.rom', rom)], a);
    const b = fakeFetch(); await ingestRomFiles([file('k.swapped', swap16(rom))], b);
    const [hi, lo] = splitWords(rom);
    const c = fakeFetch(); await ingestRomFiles([file('k-hi.bin', hi), file('k-lo.bin', lo)], c);
    expect(romPost(b).sha256).toBe(romPost(a).sha256);
    expect(romPost(c).sha256).toBe(romPost(a).sha256);
    expect(romPost(a).size).toBe(524288);
    expect(a.puts).toEqual([524288]);
  });

  it('skips the upload when the store already has it', async () => {
    const f = fakeFetch();
    const base = f.fetch;
    const fetch = (async (u: string, i?: RequestInit) => u === '/api/ingest/check' ? Response.json({ missing: [] }) : base(u, i)) as typeof globalThis.fetch;
    await ingestRomFiles([file('k.rom', rom)], { fetch });
    expect(f.puts).toEqual([]);
    expect(f.posts.some((p) => p.path === '/api/ingest/presign')).toBe(false);
  });

  it('throws layout errors unchanged', async () => {
    await expect(ingestRomFiles([file('big.rom', new Uint8Array(1 << 20))], fakeFetch())).rejects.toBeInstanceOf(RomLayoutError);
  });
});
