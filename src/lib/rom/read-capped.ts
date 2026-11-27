// A request body read whole, with a byte cap enforced on what is actually read (never on the header alone). Shared by
// the ROM uploads (POST /api/roms, POST /api/device/rom-upload). Server only.

/** 600 KB: a 512 KB ROM plus room for a container header; nothing larger is ever a ROM. */
export const ROM_BODY_MAX = 600 * 1024;

export async function readCapped(
  request: Request, max: number = ROM_BODY_MAX,
): Promise<{ ok: true; bytes: Uint8Array } | { ok: false; res: Response }> {
  // A missing content-length is fine (chunked); a malformed one is a bad request.
  const hdr = request.headers.get('content-length');
  if (hdr !== null) {
    const declared = Number(hdr);
    if (!Number.isFinite(declared) || declared < 0) return { ok: false, res: Response.json({ error: 'bad_content_length' }, { status: 400 }) };
    if (declared > max) return { ok: false, res: Response.json({ error: 'too_large' }, { status: 413 }) };
  }
  const chunks: Uint8Array[] = [];
  let total = 0;
  if (request.body) {
    const reader = request.body.getReader();
    for (;;) {
      const { done, value } = await reader.read();
      if (done) break;
      total += value.length;
      if (total > max) {
        await reader.cancel().catch(() => {});
        return { ok: false, res: Response.json({ error: 'too_large' }, { status: 413 }) };
      }
      chunks.push(value);
    }
  }
  const bytes = new Uint8Array(total);
  let off = 0;
  for (const c of chunks) { bytes.set(c, off); off += c.length; }
  return { ok: true, bytes };
}
