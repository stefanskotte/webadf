import { test, expect, type Page } from '@playwright/test';
import { createHash, randomBytes } from 'node:crypto';
import { createServer } from 'node:http';
import type { AddressInfo } from 'node:net';
import { signUpFresh } from './helpers';

// An agent connecting for the first time (src/lib/mcp): the cue on the Library, sign-in, Allow, and Disconnect. The
// agent is played by a small server on this computer, as Claude Code does it.

async function agent(origin: string, name: string) {
  let got: (u: URL) => void = () => {};
  const server = createServer((req, res) => { res.end('You can close this page.'); if (req.url?.startsWith('/callback')) got(new URL(req.url, 'http://x')); });
  await new Promise<void>((r) => server.listen(0, '127.0.0.1', r));
  const redirect = `http://127.0.0.1:${(server.address() as AddressInfo).port}/callback`;
  const reg = await fetch(`${origin}/api/auth/oauth2/register`, {
    method: 'POST', headers: { 'content-type': 'application/json' },
    body: JSON.stringify({ client_name: name, redirect_uris: [redirect], token_endpoint_auth_method: 'none', grant_types: ['authorization_code', 'refresh_token'], response_types: ['code'] }),
  });
  const { client_id } = await reg.json() as { client_id: string };
  const verifier = randomBytes(32).toString('base64url');
  const q = new URLSearchParams({ response_type: 'code', client_id, redirect_uri: redirect, state: 'abc', code_challenge: createHash('sha256').update(verifier).digest('base64url'), code_challenge_method: 'S256', resource: `${origin}/mcp` });
  return {
    url: `${origin}/api/auth/oauth2/authorize?${q}`,
    back: () => new Promise<URL>((r) => { got = r; }),
    token: async (code: string) => (await (await fetch(`${origin}/api/auth/oauth2/token`, {
      method: 'POST', headers: { 'content-type': 'application/x-www-form-urlencoded' },
      body: new URLSearchParams({ grant_type: 'authorization_code', code, redirect_uri: redirect, client_id, code_verifier: verifier, resource: `${origin}/mcp` }),
    })).json() as { access_token: string }).access_token,
    close: () => new Promise((r) => { server.closeAllConnections(); server.close(r); }),
  };
}
const tools = (origin: string, token: string) => fetch(`${origin}/mcp`, {
  method: 'POST', headers: { 'content-type': 'application/json', accept: 'application/json, text/event-stream', authorization: `Bearer ${token}` },
  body: JSON.stringify({ jsonrpc: '2.0', id: 1, method: 'tools/list', params: {} }),
});
const originOf = (page: Page) => new URL(page.url()).origin;

test('an agent asks, the person signs in and allows it, and disconnects it again', async ({ page, browser }) => {
  const { email, password } = await signUpFresh(page);
  const origin = originOf(page);
  await page.goto('/library');
  await expect(page.getByTestId('connect-agent')).toContainText(`${origin}/mcp`);

  const a = await agent(origin, 'Test agent');
  const ctx = await browser.newContext();
  const p = await ctx.newPage();
  try {
    await p.goto(a.url);
    await expect(p).toHaveURL(/\/sign-in\?/);
    await p.getByLabel('Email').fill(email);
    await p.getByLabel('Password', { exact: true }).fill(password);
    await p.getByRole('button', { name: 'Sign in' }).click();
    const form = p.getByTestId('connect-form');
    await expect(form).toContainText('Allow Test agent to use your library?');
    await expect(form).toContainText(email);
    await expect(p.getByTestId('connect-host')).toHaveText('this computer');
    const back = a.back();
    await p.getByRole('button', { name: 'Allow' }).click();
    const code = (await back).searchParams.get('code');
    expect(code).toBeTruthy();
    const token = await a.token(code!);
    expect((await tools(origin, token)).status).toBe(200);

    await page.goto('/library');
    await expect(page.getByTestId('library-heading').or(page.getByRole('heading', { level: 1 })).first()).toBeVisible();
    await expect(page.getByTestId('connect-agent')).toHaveCount(0);
    await page.goto('/settings');
    await expect(page.getByTestId('connected-apps-list')).toContainText('Test agent');
    await page.getByRole('button', { name: 'Disconnect Test agent' }).click();
    await expect(page.getByTestId('connected-apps-list')).toContainText('No agent is connected.');
    expect((await tools(origin, token)).status).toBe(401);
  } finally { await ctx.close(); await a.close(); }
});

test('Deny sends the agent away with nothing, and a made-up request does nothing', async ({ page }) => {
  await signUpFresh(page);
  const a = await agent(originOf(page), 'Unwanted agent');
  try {
    await page.goto(a.url);
    const back = a.back();
    await page.getByRole('button', { name: 'Deny' }).click();
    const u = await back;
    expect(u.searchParams.get('code')).toBeNull();
    expect(u.searchParams.get('error')).toBe('access_denied');
    await page.waitForURL(/\/callback/);
  } finally { await a.close(); }
  const res = await page.goto('/connect');
  expect(res!.headers()['content-security-policy']).toContain("frame-ancestors 'none'");
  await expect(page.getByTestId('connect-unknown')).toBeVisible();
});

test('the Library cue stays away once dismissed', async ({ page }) => {
  await signUpFresh(page);
  await page.goto('/library');
  const cue = page.getByTestId('connect-agent');
  await expect(cue).toBeVisible();
  await expect(async () => { await page.getByTestId('connect-agent-dismiss').click({ timeout: 1000 }); await expect(cue).toHaveCount(0, { timeout: 1000 }); }).toPass();
  await page.reload();
  await expect(page.getByRole('heading', { level: 1 }).first()).toBeVisible();
  await expect(cue).toHaveCount(0);
});

test('an app request that waited too long does not lock the person out of signing in', async ({ page, browser }) => {
  const { email, password } = await signUpFresh(page);
  const a = await agent(originOf(page), 'Slow agent');
  const ctx = await browser.newContext();
  const p = await ctx.newPage();
  try {
    await p.goto(a.url);
    const late = new URL(p.url());
    late.searchParams.set('exp', '1');   // past its time, which also breaks the signature
    await p.goto(late.toString());
    await p.getByLabel('Email').fill(email);
    await p.getByLabel('Password', { exact: true }).fill(password);
    await p.getByRole('button', { name: 'Sign in' }).click();
    await expect(p.getByTestId('auth-error')).toContainText('waited too long');
    await p.getByRole('button', { name: 'Sign in' }).click();
    await expect(p).toHaveURL(/\/library/);
  } finally { await ctx.close(); await a.close(); }
});
