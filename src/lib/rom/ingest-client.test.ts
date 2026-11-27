import { describe, it, expect } from 'vitest';
import { ingestRomFiles } from './ingest-client';
import { makeTestRom, pseudoRandom, swap16, splitWords } from './test-rom';
import { RomLayoutError } from './layout';

const file = (name: string, b: Uint8Array) => new File([b as BlobPart], name);

function fakeFetch(answer: () => Response = () => Response.json({ rom: { id: 'r1' }, existed: false, warnings: [] })) {
  const posts: Array<{ url: string; type: string | null; bytes: Uint8Array }> = [];
  const fetch = (async (url: string, init?: RequestInit) => {
    posts.push({ url, type: new Headers(init?.headers).get('content-type'), bytes: new Uint8Array(await (init!.body as Blob).arrayBuffer()) });
    return answer();
  }) as unknown as typeof globalThis.fetch;
  return { fetch, posts };
}

describe('ingestRomFiles', () => {
  const rom = makeTestRom({ ver: 40, rev: 68, size: 524288 });

  it('posts the canonical image itself, whatever the layout, with the source name', async () => {
    const a = fakeFetch(); await ingestRomFiles([file('k.rom', rom)], a);
    const b = fakeFetch(); await ingestRomFiles([file('k.swapped', swap16(rom))], b);
    const [hi, lo] = splitWords(rom);
    const c = fakeFetch(); await ingestRomFiles([file('k-hi.bin', hi), file('k-lo.bin', lo)], c);
    for (const f of [a, b, c]) {
      expect(f.posts).toHaveLength(1);
      expect(f.posts[0].type).toBe('application/octet-stream');
      expect(f.posts[0].bytes).toEqual(rom);
    }
    expect(a.posts[0].url).toBe('/api/roms?name=k.rom');
    expect(c.posts[0].url).toBe(`/api/roms?name=${encodeURIComponent('k-hi.bin + k-lo.bin')}`);
  });

  it('never asks /api/ingest/check or presign: only /api/roms', async () => {
    const f = fakeFetch(); await ingestRomFiles([file('k.rom', rom)], f);
    expect(f.posts.map((p) => p.url.split('?')[0])).toEqual(['/api/roms']);
  });

  it('throws layout errors unchanged, before posting; a lone half is refused', async () => {
    const f = fakeFetch();
    await expect(ingestRomFiles([file('big.rom', new Uint8Array(1 << 20))], f)).rejects.toBeInstanceOf(RomLayoutError);
    await expect(ingestRomFiles([file('junk.bin', pseudoRandom(262144, 3))], f)).rejects.toThrow(/not a Kickstart image on its own/);
    expect(f.posts).toHaveLength(0);
  });

  it("keeps the browser's layout warnings with the server's, each once", async () => {
    // A byte off: the browser warns that the checksum does not add up; the server says that and something of its own.
    const bad = rom.slice(); bad[1000] ^= 0xff;
    const w = fakeFetch(() => Response.json({ rom: { id: 'r1' }, existed: false, warnings: ['from the server', 'Kickstart checksum does not add up'] }));
    expect((await ingestRomFiles([file('k.rom', bad)], w)).warnings).toEqual(['Kickstart checksum does not add up', 'from the server']);
    // The server says nothing (an older answer): the browser's still show.
    const none = fakeFetch(() => Response.json({ rom: { id: 'r1' }, existed: false }));
    expect((await ingestRomFiles([file('k.rom', bad)], none)).warnings).toEqual(['Kickstart checksum does not add up']);
  });

  it("returns the server's warnings, and says the server's refusal", async () => {
    const w = fakeFetch(() => Response.json({ rom: { id: 'r1' }, existed: true, warnings: ['no reset signature'] }));
    expect(await ingestRomFiles([file('k.rom', rom)], w)).toMatchObject({ existed: true, warnings: ['no reset signature'] });
    const no = fakeFetch(() => Response.json({ error: 'not_a_rom', detail: 'k.rom: nope' }, { status: 400 }));
    await expect(ingestRomFiles([file('k.rom', rom)], no)).rejects.toThrow('k.rom: nope');
  });
});
