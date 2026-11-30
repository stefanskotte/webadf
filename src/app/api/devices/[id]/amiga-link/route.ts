import { z } from 'zod';
import { getDb } from '@/db';
import { requireOrg } from '@/lib/session';
import { LINK_PREFERS, linkBoards } from '@/lib/amiga-link';

// One Amiga, two boards (romnet spec phase 5, rule 2): this wifirom and a WiFiFloppy on the same Amiga, and which link
// serves it. Same session-cookie CSRF stance as the mount route.
const body = z.object({ floppyId: z.string().min(1).max(64).nullable(), prefer: z.enum(LINK_PREFERS) });

/** 200 {ok}; 400 for a bad body; 409 {reason: 'not_linkable'} when the boards aren't this org's wifirom and floppy. */
export async function POST(request: Request, ctx: { params: Promise<{ id: string }> }) {
  const { orgId } = await requireOrg();
  const { id } = await ctx.params;
  let raw: unknown;
  try { raw = await request.json(); } catch { return Response.json({ error: 'invalid_json' }, { status: 400 }); }
  const parsed = body.safeParse(raw);
  if (!parsed.success) return Response.json({ error: 'invalid_body' }, { status: 400 });
  const ok = await linkBoards(getDb(), orgId, id, parsed.data.floppyId, parsed.data.prefer);
  return ok ? Response.json({ ok: true }) : Response.json({ reason: 'not_linkable' }, { status: 409 });
}
