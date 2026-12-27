import { describe, expect, it } from 'vitest';
import { mcpResource } from './resource';
import { decodeLatin1, encodeLatin1 } from './file-text';

describe('mcpResource', () => {
  it('is /mcp on an https address, or on this computer', () => {
    expect(mcpResource('https://amiga.lan:8443/')).toBe('https://amiga.lan:8443/mcp');
    expect(mcpResource('http://localhost:3000')).toBe('http://localhost:3000/mcp');
  });
  it('is null, never a crash, where apps could not connect', () => {
    for (const bad of ['', 'not a url', 'http://amiga.lan']) expect(mcpResource(bad)).toBeNull();
  });
});

describe('Amiga text', () => {
  it('round-trips Latin-1 and refuses what is not', () => {
    expect(decodeLatin1(encodeLatin1('Blåbær\n')!)).toBe('Blåbær\n');
    expect(encodeLatin1('€')).toBeNull();
    expect(decodeLatin1(new Uint8Array([0, 0, 3, 0xf3]))).toBeNull();
  });
});
