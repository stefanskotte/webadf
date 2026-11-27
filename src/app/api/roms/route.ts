import { requireOrg } from '@/lib/session';
import { listRoms, registerRom, RomRegisterError } from '@/lib/rom/library';
import { RomLayoutError } from '@/lib/rom/layout';
import { readCapped } from '@/lib/rom/read-capped';

export const maxDuration = 60;

export async function GET() {
  const { orgId } = await requireOrg();
  return Response.json({ roms: await listRoms(orgId) });
}

/**
 * Add a ROM to the library: the body is the image itself (application/octet-stream, at most 600 KB; the browser sends
 * the canonical image it normalised), `?name=` the file name(s) it came from. The server normalises the bytes again and
 * stores them: a ROM is never added by its hash alone, so no organisation can claim another's by naming it.
 */
export async function POST(request: Request) {
  const { orgId, userId } = await requireOrg();
  const type = (request.headers.get('content-type') ?? '').split(';')[0].trim().toLowerCase();
  if (type !== 'application/octet-stream') return Response.json({ error: 'expected_octet_stream' }, { status: 415 });
  const name = (new URL(request.url).searchParams.get('name') ?? '').trim();
  if (name.length < 1 || name.length > 255) return Response.json({ error: 'bad_name' }, { status: 400 });

  const body = await readCapped(request);
  if (!body.ok) return body.res;
  try {
    return Response.json(await registerRom(orgId, userId, { files: [{ name, bytes: body.bytes }], sourceName: name }));
  } catch (err) {
    if (err instanceof RomLayoutError) return Response.json({ error: 'not_a_rom', detail: err.message }, { status: 400 });
    if (err instanceof RomRegisterError) {
      return Response.json({ error: err.code }, { status: err.code === 'size_not_rom' ? 400 : 503 });
    }
    throw err;
  }
}
