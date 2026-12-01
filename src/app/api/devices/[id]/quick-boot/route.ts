import { z } from 'zod';
import { requireOrg } from '@/lib/session';
import { removeQuickBoot, setQuickBoot, updateQuickBoot, type QuickBootOutcome } from '@/lib/quick-boot-store';
import { quickBootRefusal } from '@/lib/quick-boot';

const body = z.object({ op: z.enum(['set', 'update']) });

function answer(r: QuickBootOutcome): Response {
  if (r.ok) return Response.json({ version: r.version });
  if (r.reason === 'not_found') return Response.json({ error: 'not_found' }, { status: 404 });
  return Response.json({ error: r.reason, reason: quickBootRefusal(r.reason) }, { status: 409 });
}

// Quick boot (spec 2026-12-01): POST {op:'set'} pins the disk in DF0 as the board's quick boot disk; {op:'update'} re-pins
// it at its newest version; DELETE empties the slot. Org-scoped writes in quick-boot-store.ts; the board learns of each
// at its next poll (the quick_boot_version cursor). CSRF: as every device route here, Better Auth's SameSite=Lax
// session cookie (see ../eject/route.ts).
export async function POST(request: Request, ctx: { params: Promise<{ id: string }> }) {
  const { orgId } = await requireOrg();
  const { id } = await ctx.params;
  let raw: unknown;
  try { raw = await request.json(); } catch { return Response.json({ error: 'invalid_json' }, { status: 400 }); }
  const parsed = body.safeParse(raw);
  if (!parsed.success) return Response.json({ error: 'invalid_body', detail: z.flattenError(parsed.error) }, { status: 400 });
  return answer(parsed.data.op === 'set' ? await setQuickBoot(orgId, id) : await updateQuickBoot(orgId, id));
}

export async function DELETE(_request: Request, ctx: { params: Promise<{ id: string }> }) {
  const { orgId } = await requireOrg();
  const { id } = await ctx.params;
  return answer(await removeQuickBoot(orgId, id));
}
