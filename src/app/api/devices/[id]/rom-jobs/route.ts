import { z } from 'zod';
import { requireOrg } from '@/lib/session';
import { orgOwnsDevice } from '@/lib/mount-http';
import { createRomJob, listRomJobs } from '@/lib/rom/jobs';

// Same session-cookie CSRF stance as the mount route.
const body = z.object({
  kind: z.enum(['add', 'remove', 'arrange', 'restart', 'fetch', 'boot', 'fwadapter', 'rescue']),
  args: z.unknown().optional(),
});

/** Ask the board to do something: 200 {job}, 404 not_found, 409 {reason} (a refusal, never queued for later). */
export async function POST(request: Request, ctx: { params: Promise<{ id: string }> }) {
  const { orgId, userId } = await requireOrg();
  const { id: deviceId } = await ctx.params;

  let raw: unknown;
  try { raw = await request.json(); } catch {
    return Response.json({ error: 'invalid_json' }, { status: 400 });
  }
  const parsed = body.safeParse(raw);
  if (!parsed.success) {
    return Response.json({ error: 'invalid_body', detail: z.flattenError(parsed.error) }, { status: 400 });
  }

  const r = await createRomJob(orgId, userId ?? null, deviceId, parsed.data.kind, parsed.data.args ?? {});
  if (r.ok) return Response.json({ job: r.job });
  if (r.reason === 'not_found') return Response.json({ error: 'not_found' }, { status: 404 });
  return Response.json({ reason: r.reason }, { status: 409 });
}

/** The board's recent jobs, newest first: 20, or `?limit=` up to 100 (Files follows a long op's jobs). */
export async function GET(request: Request, ctx: { params: Promise<{ id: string }> }) {
  const { orgId } = await requireOrg();
  const { id: deviceId } = await ctx.params;
  if (!(await orgOwnsDevice(orgId, deviceId))) return Response.json({ error: 'not_found' }, { status: 404 });
  const asked = Number(new URL(request.url).searchParams.get('limit'));
  const limit = Number.isInteger(asked) && asked > 0 ? Math.min(asked, 100) : 20;
  return Response.json({ jobs: await listRomJobs(orgId, deviceId, limit) });
}
