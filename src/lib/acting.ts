import { AsyncLocalStorage } from 'node:async_hooks';

/** Who a request acts for: what requireOrg() returns. */
export type Identity = { userId: string; orgId: string; email: string };

const acting = new AsyncLocalStorage<Identity>();

/**
 * Runs `fn` as `who`: requireOrg() inside it answers `who` instead of reading a session cookie.
 *
 * Only the MCP endpoint (src/app/mcp/route.ts) calls this, AFTER it has verified the caller's access token and looked
 * its person and library up in the database. That is how a connected app's tools go through the very same route code,
 * and so the same org checks, as the website. Never pass an identity that came from the request itself.
 *
 * requireSuperAdmin() and verifyPassword() do not look here on purpose: no connected app reaches the admin pages or
 * anything that asks for the password again.
 */
export function runAs<T>(who: Identity, fn: () => T): T {
  return acting.run(who, fn);
}

export function actingIdentity(): Identity | undefined {
  return acting.getStore();
}
