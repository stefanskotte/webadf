import { requireMcpAuth } from '@better-auth/mcp';
import { createMcpHandler } from '@modelcontextprotocol/server';
import { auth } from '@/lib/auth';
import { runAs } from '@/lib/acting';
import { identityOf } from '@/lib/mcp/access';
import { mcpResource } from '@/lib/mcp/resource';
import { buildMcpServer } from '@/lib/mcp/server';

export const maxDuration = 60;

const resource = mcpResource();
const handler = createMcpHandler(() => buildMcpServer());

const refused = () => {
  const metadata = new URL('/.well-known/oauth-protected-resource/mcp', resource!);
  return Response.json({ jsonrpc: '2.0', error: { code: -32000, message: 'This app is not connected. Sign in again.' }, id: null }, {
    status: 401,
    headers: { 'www-authenticate': `Bearer error="invalid_token", resource_metadata="${metadata}"` },
  });
};

/**
 * The MCP server: an app the person connected, working in that person's own library.
 *
 * No token, a bad one or one for another site is answered 401 with the address that starts the sign-in (that is the
 * "sign in on first use"). A good one is then checked against the person's Allow (identityOf), and the tools run as that
 * person through the site's own routes (src/lib/mcp/server.ts).
 */
const serve = resource && requireMcpAuth(auth, async (request, claims) => {
  const who = await identityOf(claims);
  if (!who) return refused();
  return runAs(who, () => handler.fetch(request));
}, { resource });

export async function POST(request: Request): Promise<Response> {
  if (!serve) return Response.json({ error: 'This server has no https address, so apps cannot connect to it.' }, { status: 404 });
  return serve(request);
}
