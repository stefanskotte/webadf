import { z } from 'zod';
import { requireOrg } from '@/lib/session';
import { listRoms, registerRom, RomRegisterError } from '@/lib/rom/library';

export const maxDuration = 60;

const postBody = z.object({
  sha256: z.string().regex(/^[0-9a-f]{64}$/),
  size: z.number().int().positive(),
  sourceName: z.string().min(1).max(255),
});

export async function GET() {
  const { orgId } = await requireOrg();
  return Response.json({ roms: await listRoms(orgId) });
}

export async function POST(request: Request) {
  const { orgId, userId } = await requireOrg();
  let body: unknown;
  try { body = await request.json(); } catch {
    return Response.json({ error: 'invalid_json' }, { status: 400 });
  }
  const parsed = postBody.safeParse(body);
  if (!parsed.success) return Response.json({ error: z.flattenError(parsed.error) }, { status: 400 });
  try {
    return Response.json(await registerRom(orgId, userId, parsed.data));
  } catch (err) {
    if (err instanceof RomRegisterError) {
      return Response.json({ error: err.code }, { status: err.code === 'size_not_rom' ? 400 : 409 });
    }
    throw err;
  }
}
