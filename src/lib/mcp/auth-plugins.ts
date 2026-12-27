import { jwt } from 'better-auth/plugins';
import { mcp } from '@better-auth/mcp';
import { cimd } from '@better-auth/cimd';
import { fetchClientMetadataResource } from '@better-auth/cimd/node';
import { mcpResource } from './resource';

/**
 * Signing in an app (Claude, or any MCP client) with an existing account: OAuth 2.1, served by the sign-in library.
 * The app opens /oauth2/authorize, the person signs in at /sign-in and answers at /connect, the app gets a token bound
 * to `<site>/mcp`.
 *
 * Two ways for an app to introduce itself: by a public address that describes it (cimd, what current clients use), or
 * by registering itself (older clients). Neither gives any access: that takes a signed-in person's Allow.
 */
export function mcpAuthPlugins() {
  const resource = mcpResource();
  if (!resource) return [];
  return [
    jwt({ disableSettingJwtHeader: true }),
    mcp({
      loginPage: '/sign-in',
      consentPage: '/connect',
      resource,
      grantTypes: ['authorization_code', 'refresh_token'],
      allowDynamicClientRegistration: true,
      allowUnauthenticatedClientRegistration: true,
      // Claude Code and other programs on the person's own computer listen on http://localhost and do not say they are one.
      clientRegistrationDefaultApplicationType: 'infer',
    }),
    cimd({ fetchClientMetadataResource, metadataProfile: 'mcp-2026-07-28' }),
  ];
}
