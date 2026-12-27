/**
 * The address connected apps use, `<this site>/mcp`, and what their tokens are bound to.
 *
 * Null when this server has no address the add-on accepts: BETTER_AUTH_URL unset (the Docker image's build), or plain
 * http on anything but this computer. The site then runs without the MCP server instead of failing at start-up.
 */
export function mcpResource(base: string | undefined = process.env.BETTER_AUTH_URL): string | null {
  let url: URL;
  try { url = new URL(base ?? ''); } catch { return null; }
  const loopback = ['localhost', '127.0.0.1', '[::1]'].includes(url.hostname);
  if (url.protocol !== 'https:' && !(url.protocol === 'http:' && loopback)) return null;
  return `${url.origin}/mcp`;
}
