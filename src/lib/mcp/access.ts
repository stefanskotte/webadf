import { and, desc, eq, ne, isNull, or, notExists, lt, sql } from 'drizzle-orm';
import { getDb } from '@/db';
import { oauthAccessToken, oauthClient, oauthConsent, oauthRefreshToken, user } from '@/db/schema/auth';
import { lookupActiveOrgId } from '@/lib/auth';
import type { Identity } from '@/lib/acting';

/**
 * Who a verified token acts for, or null when it no longer may: the person disconnected the app, the account is gone, or
 * it belongs to no library.
 *
 * A token is good for an hour by itself, so its signature is not enough: the person's Allow (oauthConsent) is read on
 * every call, which is what makes Disconnect in Settings take effect at once. The library is always the person's own,
 * looked up here; nothing in the request can name another.
 */
export async function identityOf(claims: { sub?: unknown; azp?: unknown }): Promise<Identity | null> {
  const { sub, azp } = claims;
  if (typeof sub !== 'string' || typeof azp !== 'string' || !sub || !azp) return null;
  const db = getDb();
  const [row] = await db.select({ email: user.email }).from(oauthConsent)
    .innerJoin(user, eq(user.id, oauthConsent.userId))
    .innerJoin(oauthClient, eq(oauthClient.clientId, oauthConsent.clientId))
    .where(and(eq(oauthConsent.userId, sub), eq(oauthConsent.clientId, azp),
      or(isNull(oauthClient.disabled), ne(oauthClient.disabled, true))))
    .limit(1);
  if (!row) return null;
  const orgId = await lookupActiveOrgId(db, sub);
  return orgId ? { userId: sub, orgId, email: row.email } : null;
}

export type ConnectedApp = { clientId: string; name: string; host: string | null; connectedAt: Date };

/** Where an app sends people back to: what tells two apps with one name apart. "This computer" for a local one. */
export function appHost(redirectUris: readonly string[]): string | null {
  for (const uri of redirectUris) {
    try {
      const url = new URL(uri);
      if (['localhost', '127.0.0.1', '[::1]'].includes(url.hostname)) return 'this computer';
      if (url.protocol === 'https:') return url.host;
      return `${url.protocol}//`;   // an app's own scheme, cursor://
    } catch { /* the next one */ }
  }
  return null;
}

export async function listConnectedApps(userId: string): Promise<ConnectedApp[]> {
  const rows = await getDb().select({
    clientId: oauthConsent.clientId, name: oauthClient.name, redirectUris: oauthClient.redirectUris, connectedAt: oauthConsent.createdAt,
  }).from(oauthConsent).innerJoin(oauthClient, eq(oauthClient.clientId, oauthConsent.clientId))
    .where(eq(oauthConsent.userId, userId)).orderBy(desc(oauthConsent.createdAt));
  const seen = new Set<string>();
  return rows.filter((r) => !seen.has(r.clientId) && seen.add(r.clientId))
    .map((r) => ({ clientId: r.clientId, name: r.name?.trim() || 'An app with no name', host: appHost(r.redirectUris), connectedAt: r.connectedAt }));
}

/** Cuts an app off from this person's library: the Allow and every token it was given. False when it had none. */
export async function disconnectApp(userId: string, clientId: string): Promise<boolean> {
  return getDb().transaction(async (tx) => {
    const mine = <T extends typeof oauthConsent | typeof oauthAccessToken | typeof oauthRefreshToken>(t: T) =>
      and(eq(t.userId, userId), eq(t.clientId, clientId));
    await tx.delete(oauthAccessToken).where(mine(oauthAccessToken));
    await tx.delete(oauthRefreshToken).where(mine(oauthRefreshToken));
    const gone = await tx.delete(oauthConsent).where(mine(oauthConsent)).returning({ id: oauthConsent.id });
    // The app may keep the id it was given and come back: its unused time starts now (deleteUnusedClients).
    if (gone.length) await tx.update(oauthClient).set({ updatedAt: new Date() }).where(eq(oauthClient.clientId, clientId));
    return gone.length > 0;
  });
}

/** Every app at once: an admin's password reset, which promises that whoever held the account is out. */
export async function disconnectAllApps(userId: string): Promise<void> {
  await getDb().transaction(async (tx) => {
    for (const t of [oauthAccessToken, oauthRefreshToken, oauthConsent]) await tx.delete(t).where(eq(t.userId, userId));
  });
}

const UNUSED_CLIENT_MS = 90 * 24 * 3600_000;

/**
 * Apps introduce themselves before anyone signs in, so rows nobody allows pile up: the weekly clean-up's part. Ninety
 * days, because an app that was disconnected may come back with the id it already has.
 */
export async function deleteUnusedClients(now: number): Promise<number> {
  const db = getDb();
  const gone = await db.delete(oauthClient).where(and(
    lt(sql`coalesce(${oauthClient.updatedAt}, ${oauthClient.createdAt})`, new Date(now - UNUSED_CLIENT_MS)),
    notExists(db.select({ id: oauthConsent.id }).from(oauthConsent).where(eq(oauthConsent.clientId, oauthClient.clientId))),
  )).returning({ id: oauthClient.id });
  return gone.length;
}
