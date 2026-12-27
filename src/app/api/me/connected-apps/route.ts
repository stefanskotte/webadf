import { z } from 'zod';
import { requireOrg } from '@/lib/session';
import { disconnectApp } from '@/lib/mcp/access';

const body = z.object({ clientId: z.string().min(1).max(2048) });

/** Settings' Disconnect. The person's own apps only; an app someone else connected is the same 404 as an unknown one. */
export async function DELETE(request: Request) {
  const { userId } = await requireOrg();
  const parsed = body.safeParse(await request.json().catch(() => null));
  if (!parsed.success) return Response.json({ error: 'invalid_body' }, { status: 400 });
  if (!(await disconnectApp(userId, parsed.data.clientId))) return Response.json({ error: 'not_found' }, { status: 404 });
  return Response.json({ ok: true });
}
