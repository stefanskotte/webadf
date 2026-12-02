import { z } from 'zod';
import { requireOrg } from '@/lib/session';
import { saveRomNet } from '@/lib/rom/net-store';

// port: the adapter port romnet runs on (absent: the saved one stays).
const body = z.object({ on: z.boolean(), port: z.enum(['A', 'B']).optional() });

// romnet from the web app (src/lib/rom/net.ts). CSRF: as every device route here, Better Auth's SameSite=Lax session
// cookie (see ../mount/route.ts). Refused for a board that hosts no ROM adapters.
export async function PATCH(request: Request, ctx: { params: Promise<{ id: string }> }) {
  const { orgId } = await requireOrg();
  const { id } = await ctx.params;
  let raw: unknown;
  try { raw = await request.json(); } catch { return Response.json({ error: 'invalid_json' }, { status: 400 }); }
  const parsed = body.safeParse(raw);
  if (!parsed.success) return Response.json({ error: 'invalid_body', detail: z.flattenError(parsed.error) }, { status: 400 });
  const r = parsed.data.port
    ? await saveRomNet(orgId, id, parsed.data.on, parsed.data.port)
    : await saveRomNet(orgId, id, parsed.data.on);
  if (r === 'not_found') return Response.json({ error: 'not_found' }, { status: 404 });
  if (r === 'not_capable') {
    return Response.json({ error: 'not_capable', reason: 'This board hosts no ROM adapters' }, { status: 409 });
  }
  return Response.json({ version: r.version });
}
