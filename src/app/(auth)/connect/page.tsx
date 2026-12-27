import { headers } from 'next/headers';
import { redirect } from 'next/navigation';
import { eq } from 'drizzle-orm';
import { getDb } from '@/db';
import { oauthClient } from '@/db/schema/auth';
import { auth } from '@/lib/auth';
import { appHost } from '@/lib/mcp/access';
import { ConnectForm } from './connect-form';

export const metadata = { title: 'Connect an app' };

/**
 * Where a signed-in person answers an app that wants to use their library (src/lib/mcp/auth-plugins.ts sends them here).
 * The app chose its own name, so the page also says where the answer goes, which it could not choose freely. The query is
 * signed; the sign-in library checks it when Allow is pressed, so a made-up link shows a page that does nothing.
 */
export default async function ConnectPage(props: PageProps<'/connect'>) {
  const sp = await props.searchParams;
  const session = await auth.api.getSession({ headers: await headers() });
  if (!session) redirect('/sign-in');
  const clientId = typeof sp.client_id === 'string' ? sp.client_id : '';
  const redirectUri = typeof sp.redirect_uri === 'string' ? sp.redirect_uri : '';
  const [client] = clientId
    ? await getDb().select({ name: oauthClient.name, redirectUris: oauthClient.redirectUris }).from(oauthClient)
      .where(eq(oauthClient.clientId, clientId)).limit(1)
    : [];
  return (
    <ConnectForm email={session.user.email}
                 app={client ? { name: client.name?.trim() || 'An app with no name', host: appHost(redirectUri ? [redirectUri] : client.redirectUris) } : null} />
  );
}
