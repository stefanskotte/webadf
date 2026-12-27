/** Amiga text is Latin-1 with LF line ends. */
export function encodeLatin1(text: string): Uint8Array | null {
  const out = new Uint8Array(text.length);
  for (let i = 0; i < text.length; i++) {
    const c = text.charCodeAt(i);
    if (c > 0xff) return null;
    out[i] = c;
  }
  return out;
}

/** The bytes as text, or null when they are not text: a NUL or other control byte that no text file holds. */
export function decodeLatin1(bytes: Uint8Array): string | null {
  for (const b of bytes) if (b < 0x20 && b !== 9 && b !== 10 && b !== 12 && b !== 13 && b !== 27) return null;
  return Buffer.from(bytes).toString('latin1');
}
