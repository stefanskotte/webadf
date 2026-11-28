import { requireOrg } from '@/lib/session';
import { listRoms } from '@/lib/rom/library';
import { diskStore } from '@/lib/storage';
import { BURNER_LAYOUTS, burnerFileName, burnerLayouts, toBurnerLayout, type BurnerLayout } from '@/lib/rom/burner';

/**
 * A ROM: image as a file, in a burner's layout (`?layout=stored|swapped|hi|lo`, burner.ts). The halves only for a ROM
 * whose machine is set to 32-bit (409 otherwise).
 */
export async function GET(request: Request, ctx: { params: Promise<{ id: string }> }) {
  const { orgId } = await requireOrg();
  const { id } = await ctx.params;
  const layout = (new URL(request.url).searchParams.get('layout') ?? 'stored') as BurnerLayout;
  if (!BURNER_LAYOUTS.includes(layout)) return Response.json({ error: 'bad_layout' }, { status: 400 });
  const rom = (await listRoms(orgId)).find((r) => r.id === id);
  if (!rom) return Response.json({ error: 'not_found' }, { status: 404 });
  if (!burnerLayouts(rom.bus, rom.busConfirmed).includes(layout)) return Response.json({ error: 'not_32_bit' }, { status: 409 });
  let bytes: Uint8Array;
  try { bytes = await diskStore.read(rom.sha256); } catch { return Response.json({ error: 'blob_unavailable' }, { status: 503 }); }
  const out = toBurnerLayout(bytes, layout);
  const name = burnerFileName(rom.name, layout);
  return new Response(Buffer.from(out), {
    headers: {
      'Content-Type': 'application/octet-stream',
      'Content-Length': String(out.length),
      'Content-Disposition': `attachment; filename="${name.replace(/[^\x20-\x7e]|"/g, '_')}"; filename*=UTF-8''${encodeURIComponent(name)}`,
      'Cache-Control': 'private, no-store',
    },
  });
}
