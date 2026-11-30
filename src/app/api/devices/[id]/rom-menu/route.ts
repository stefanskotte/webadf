import { z } from 'zod';
import { requireOrg } from '@/lib/session';
import { getRomMenu, saveRomMenu } from '@/lib/rom/menu';
import {
  MENU_COLOUR_MAX, MENU_ITEMS_MAX, MENU_KEY_MAX, MENU_RESET_HOLD_MAX, MENU_RESET_HOLD_MIN, MENU_STARTUP_MAX, validCountdown, DEFAULT_MENU,
  type RomMenuItem,
} from '@/lib/rom/menu-config';

// Same session-cookie CSRF stance as the rom-jobs route. Text is cut and made Latin-1 on the way in (menu-config.ts).
// Every field is optional: a save sends only what it changes (a ROM's item from the card, or the board settings), and
// the server merges it over the stored settings under the device lock (saveRomMenu).
/** An Amiga 12-bit colour, $RGB as a number (0-4095). */
const rgb12 = z.number().int().min(0).max(MENU_COLOUR_MAX);
const body = z.object({
  title: z.string().max(200).optional(),
  countdown: z.number().refine(validCountdown, 'countdown must be 0 or 3 to 60').optional(),
  // A trigger bit set (menu-config.ts MenuStartup): right button 1, Help 2, left button 4, Del 8, a long reset 16.
  startup: z.number().int().min(0).max(MENU_STARTUP_MAX).optional(),
  // The long reset's hold, tenths of a second (menu-config.ts MENU_RESET_HOLD_*).
  resetHold: z.number().int().min(MENU_RESET_HOLD_MIN).max(MENU_RESET_HOLD_MAX).optional(),
  // The look (menu-config.ts MenuLook): sent whole; the default one clears what is stored.
  look: z.object({
    layout: z.enum(['list', 'icons']),
    show: z.object({ notes: z.boolean(), hints: z.boolean() }),
    colours: z.tuple([rgb12, rgb12, rgb12, rgb12]),
  }).optional(),
  items: z.array(z.object({
    crc: z.string().regex(/^[0-9a-fA-F]{8}$/),
    size: z.union([z.literal(262144), z.literal(524288)]),
    name: z.string().max(200).optional(),
    note: z.string().max(200).optional(),
    hidden: z.boolean().optional(),
    // The start-up key: 1-10 = F1-F10, 0 none. Unique on the board: saveRomMenu refuses a taken one (409 key_taken).
    key: z.number().int().min(0).max(MENU_KEY_MAX).optional(),
  })).max(MENU_ITEMS_MAX).default([]),
});

/** The stored boot menu settings (defaults when none): 200 {menu}, 404 not_found. */
export async function GET(_request: Request, ctx: { params: Promise<{ id: string }> }) {
  const { orgId } = await requireOrg();
  const { id: deviceId } = await ctx.params;
  const menu = await getRomMenu(orgId, deviceId);
  if (menu === undefined) return Response.json({ error: 'not_found' }, { status: 404 });
  return Response.json({ menu: menu ?? DEFAULT_MENU });
}

/** Save the settings and send them to the adapter: 200 {ok, job}, 400 invalid, 404 not_found, 409 {reason} (nothing saved). */
export async function PUT(request: Request, ctx: { params: Promise<{ id: string }> }) {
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
  const { title, countdown, startup, resetHold, look, items } = parsed.data;
  const keyed: Record<string, RomMenuItem> = {};
  for (const it of items) keyed[`${it.crc.toLowerCase()}:${it.size}`] = { name: it.name, note: it.note, hidden: it.hidden, key: it.key };

  const r = await saveRomMenu(orgId, userId ?? null, deviceId, { title, countdown, startup, resetHold, look, items: keyed });
  if (r.ok) return Response.json({ ok: true, job: r.job, menu: r.config });
  if (r.reason === 'not_found') return Response.json({ error: 'not_found' }, { status: 404 });
  return Response.json({ reason: r.reason }, { status: 409 });
}
