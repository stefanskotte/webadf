import { z } from 'zod';
import { requireOrg } from '@/lib/session';
import { deleteRom, renameRom } from '@/lib/rom/library';

const patchBody = z.object({ name: z.string().trim().min(1).max(64) });

export async function PATCH(request: Request, ctx: { params: Promise<{ id: string }> }) {
  const { orgId } = await requireOrg();
  const { id } = await ctx.params;
  let body: unknown;
  try { body = await request.json(); } catch {
    return Response.json({ error: 'invalid_json' }, { status: 400 });
  }
  const parsed = patchBody.safeParse(body);
  if (!parsed.success) return Response.json({ error: z.flattenError(parsed.error) }, { status: 400 });
  const rom = await renameRom(orgId, id, parsed.data.name);
  if (!rom) return Response.json({ error: 'not_found' }, { status: 404 });
  return Response.json({ rom });
}

export async function DELETE(_request: Request, ctx: { params: Promise<{ id: string }> }) {
  const { orgId } = await requireOrg();
  const { id } = await ctx.params;
  if (!(await deleteRom(orgId, id))) return Response.json({ error: 'not_found' }, { status: 404 });
  return Response.json({ ok: true });
}
