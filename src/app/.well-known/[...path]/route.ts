import { auth } from '@/lib/auth';

/**
 * How an app finds out where to sign in: /.well-known/oauth-protected-resource[/mcp] and
 * /.well-known/oauth-authorization-server/api/auth. The sign-in library answers both, but only sees /api/auth/… on its
 * own; everything else under /.well-known stays a 404.
 */
const OURS = /^\/\.well-known\/(oauth-protected-resource|oauth-authorization-server|openid-configuration)(\/|$)/;

export async function GET(request: Request): Promise<Response> {
  const path = new URL(request.url).pathname;
  if (!OURS.test(path)) return new Response('Not found', { status: 404 });
  return auth.handler(request);
}
