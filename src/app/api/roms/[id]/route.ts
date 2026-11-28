import { z } from 'zod';
import { requireOrg } from '@/lib/session';
import { deleteRom, renameRom, setRomBus } from '@/lib/rom/library';

/** A rename (`name`), and/or which Amiga the ROM is for (`bus`: 16 or 32, then confirmed). */
const patchBody = z.object({
  name: z.string().trim().min(1).max(64).optional(),
  bus: z.union([z.literal(16), z.literal(32)]).optional(),
}).strict().refine((b) => b.name !== undefined || b.bus !== undefined, { message: 'name or bus' });

export async function PATCH(request: Request, ctx: { params: Promise<{ id: string }> }) {
  const { orgId } = await requireOrg();
  const { id } = await ctx.params;
  let body: unknown;
  try { body = await request.json(); } catch {
    return Response.json({ error: 'invalid_json' }, { status: 400 });
  }
  const parsed = patchBody.safeParse(body);
  if (!parsed.success) return Response.json({ error: z.flattenError(parsed.error) }, { status: 400 });
  let rom = null;
  if (parsed.data.bus !== undefined) {
    const r = await setRomBus(orgId, id, parsed.data.bus);
    if (!r.ok) return Response.json({ error: r.reason }, { status: r.reason === 'not_found' ? 404 : r.reason === 'bad_args' ? 400 : 409 });
    rom = r.rom;
  }
  if (parsed.data.name !== undefined) {
    rom = await renameRom(orgId, id, parsed.data.name);
    if (!rom) return Response.json({ error: 'not_found' }, { status: 404 });
  }
  return Response.json({ rom });
}

export async function DELETE(_request: Request, ctx: { params: Promise<{ id: string }> }) {
  const { orgId } = await requireOrg();
  const { id } = await ctx.params;
  if (!(await deleteRom(orgId, id))) return Response.json({ error: 'not_found' }, { status: 404 });
  return Response.json({ ok: true });
}
