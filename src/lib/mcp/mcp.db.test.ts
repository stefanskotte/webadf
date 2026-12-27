import { afterAll, beforeAll, describe, expect, it, vi } from 'vitest';
import { createHash, randomBytes } from 'node:crypto';
import { mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { Client } from 'pg';

// The whole path an app takes, with nothing faked but the browser: register, authorize, Allow, token, tools.
const DB = 'webadf_mcp_test';
const base = process.env.TEST_DATABASE_URL!;
const dbUrl = new URL(base); dbUrl.pathname = `/${DB}`;
process.env.DATABASE_URL = dbUrl.toString();
const storageDir = mkdtempSync(join(tmpdir(), 'webadf-mcp-'));
process.env.STORAGE_DIR = storageDir;
process.env.BLOB_READ_WRITE_TOKEN = '';
const SITE = 'http://localhost:3999';
process.env.BETTER_AUTH_URL = SITE;
process.env.BETTER_AUTH_SECRET = 'test-only-secret-test-only-secret-1234';
// No request scope in a unit test: nextCookies() and the headers() of a cookie-borne requireOrg have none to read.
vi.mock('next/server', async (orig) => ({ ...(await orig<typeof import('next/server')>()), after: () => {} }));
vi.mock('next/headers', () => ({ headers: async () => new Headers(), cookies: async () => ({ set() {}, get() {} }) }));

async function admin(stmt: string) {
  const c = new Client({ connectionString: base });
  await c.connect();
  try { await c.query(stmt); } finally { await c.end(); }
}

const { getDb, closeDb } = await import('@/db');
const { migrate } = await import('drizzle-orm/node-postgres/migrator');
const CALLBACK = 'http://127.0.0.1:4567/callback';

type Person = { cookie: string; userId: string };
let auth: typeof import('@/lib/auth').auth;
let mcpPost: (r: Request) => Promise<Response>;
let access: typeof import('./access');

const authFetch = (path: string, init: RequestInit = {}) => auth.handler(new Request(`${SITE}/api/auth${path}`, init));

async function signUp(email: string): Promise<Person> {
  const { issueInvite } = await import('@/lib/invites');
  const res = await authFetch('/sign-up/email', {
    method: 'POST', headers: { 'content-type': 'application/json', origin: SITE },
    body: JSON.stringify({ email, password: 'correct-horse-battery', name: email, inviteCode: await issueInvite('seed', 'seed') }),
  });
  expect(res.status).toBe(200);
  const cookie = res.headers.getSetCookie().map((c) => c.split(';')[0]).join('; ');
  return { cookie, userId: ((await res.json()) as { user: { id: string } }).user.id };
}

async function register(name = 'Test agent'): Promise<string> {
  const res = await authFetch('/oauth2/register', {
    method: 'POST', headers: { 'content-type': 'application/json' },
    body: JSON.stringify({ client_name: name, redirect_uris: [CALLBACK], token_endpoint_auth_method: 'none', grant_types: ['authorization_code', 'refresh_token'], response_types: ['code'] }),
  });
  const body = await res.json() as { client_id: string };
  expect(res.ok, JSON.stringify(body)).toBe(true);
  return body.client_id;
}

type Tokens = { access_token: string; refresh_token?: string };
/** Asks to connect and answers the page; the redirect the app gets back. */
async function authorize(p: Person, clientId: string, challenge: string, accept: boolean): Promise<URL> {
  const q = new URLSearchParams({ response_type: 'code', client_id: clientId, redirect_uri: CALLBACK, state: 's1', code_challenge: challenge, code_challenge_method: 'S256', resource: `${SITE}/mcp` });
  const res = await authFetch(`/oauth2/authorize?${q}`, { headers: { cookie: p.cookie } });
  const to = new URL(res.headers.get('location') ?? ((await res.json()) as { url: string }).url, SITE);
  if (to.pathname !== '/connect') return to;
  const answered = await authFetch('/oauth2/consent', {
    method: 'POST', headers: { 'content-type': 'application/json', cookie: p.cookie, origin: SITE },
    body: JSON.stringify({ accept, oauth_query: to.search.slice(1) }),
  });
  const body = await answered.json() as { url?: string };
  expect(answered.status, JSON.stringify(body)).toBe(200);
  return new URL(body.url!);
}
async function connect(p: Person, clientId: string): Promise<Tokens> {
  const verifier = randomBytes(32).toString('base64url');
  const back = await authorize(p, clientId, createHash('sha256').update(verifier).digest('base64url'), true);
  const res = await authFetch('/oauth2/token', {
    method: 'POST', headers: { 'content-type': 'application/x-www-form-urlencoded' },
    body: new URLSearchParams({ grant_type: 'authorization_code', code: back.searchParams.get('code')!, redirect_uri: CALLBACK, client_id: clientId, code_verifier: verifier, resource: `${SITE}/mcp` }),
  });
  const body = await res.json() as Tokens;
  expect(res.status, JSON.stringify(body)).toBe(200);
  return body;
}

function rpc(token: string | null, method: string, params: unknown = {}): Promise<Response> {
  return mcpPost(new Request(`${SITE}/mcp`, {
    method: 'POST',
    headers: { 'content-type': 'application/json', accept: 'application/json, text/event-stream', 'mcp-protocol-version': '2025-06-18', ...(token ? { authorization: `Bearer ${token}` } : {}) },
    body: JSON.stringify({ jsonrpc: '2.0', id: 1, method, params }),
  }));
}
async function result(res: Response) {
  const text = await res.text();
  expect(res.status, text).toBe(200);
  const json = text.startsWith('{') ? text : text.split('\n').find((l) => l.startsWith('data: {'))!.slice(6);
  return JSON.parse(json) as { result: { tools: { name: string }[]; isError?: boolean; content: { text: string }[] } };
}
async function call(token: string, name: string, args: unknown = {}) {
  const { result: r } = await result(await rpc(token, 'tools/call', { name, arguments: args }));
  const text = r.content[0].text;
  let value: unknown = text;
  try { value = JSON.parse(text); } catch { /* words */ }
  // eslint-disable-next-line @typescript-eslint/no-explicit-any -- a tool's JSON, whose shape each test asserts
  return { error: r.isError === true, value: value as any, text };
}

let alice: Person; let bob: Person; let appA: string; let a: Tokens; let b: Tokens;

beforeAll(async () => {
  await admin(`drop database if exists ${DB} with (force)`);
  await admin(`create database ${DB}`);
  await migrate(getDb(), { migrationsFolder: 'drizzle' });
  ({ auth } = await import('@/lib/auth'));
  mcpPost = (await import('@/app/mcp/route')).POST;
  access = await import('./access');
  alice = await signUp('alice@example.test');
  bob = await signUp('bob@example.test');
  appA = await register();
  a = await connect(alice, appA);
  b = await connect(bob, await register('Another agent'));
}, 120_000);
afterAll(async () => {
  await closeDb();
  await admin(`drop database if exists ${DB} with (force)`);
  rmSync(storageDir, { recursive: true, force: true });
});

describe('connecting', () => {
  it('an app with no token is told where to sign in, and can follow it to the sign-in', async () => {
    const res = await rpc(null, 'tools/list');
    expect(res.status).toBe(401);
    const meta = /resource_metadata="([^"]+)"/.exec(res.headers.get('www-authenticate') ?? '')?.[1];
    expect(meta).toBe(`${SITE}/.well-known/oauth-protected-resource/mcp`);
    const { GET } = await import('@/app/.well-known/[...path]/route');
    const resource = await (await GET(new Request(meta!))).json() as { resource: string; authorization_servers: string[] };
    expect(resource).toMatchObject({ resource: `${SITE}/mcp`, authorization_servers: [`${SITE}/api/auth`] });
    const server = await (await GET(new Request(`${SITE}/.well-known/oauth-authorization-server/api/auth`))).json();
    expect(server).toMatchObject({ authorization_endpoint: `${SITE}/api/auth/oauth2/authorize`, registration_endpoint: `${SITE}/api/auth/oauth2/register`, client_id_metadata_document_supported: true });
    expect((await GET(new Request(`${SITE}/.well-known/security.txt`))).status).toBe(404);
  });

  it('signed out goes to sign-in; Deny gives the app no code', async () => {
    const q = new URLSearchParams({ response_type: 'code', client_id: appA, redirect_uri: CALLBACK, code_challenge: 'x'.repeat(43), code_challenge_method: 'S256' });
    const res = await authFetch(`/oauth2/authorize?${q}`);
    expect(res.headers.get('location')).toMatch(/\/sign-in\?/);
    const back = await authorize(alice, await register('Denied agent'), 'x'.repeat(43), false);
    expect(back.origin + back.pathname).toBe(CALLBACK);
    expect(back.searchParams.get('code')).toBeNull();
    expect(back.searchParams.get('error')).toBe('access_denied');
  });

  it('gets a refresh token without asking for a scope, and it works', async () => {
    const app = await register('Refreshing agent');
    const t = await connect(alice, app);
    expect(t.refresh_token).toBeTruthy();
    const res = await authFetch('/oauth2/token', {
      method: 'POST', headers: { 'content-type': 'application/x-www-form-urlencoded' },
      body: new URLSearchParams({ grant_type: 'refresh_token', refresh_token: t.refresh_token!, client_id: app, resource: `${SITE}/mcp` }),
    });
    const next = await res.json() as Tokens;
    expect(res.status, JSON.stringify(next)).toBe(200);
    expect((await call(next.access_token, 'list_collections')).error).toBe(false);
  });

  it('refuses a changed token and a session cookie', async () => {
    const [h, p, s] = a.access_token.split('.');
    const forged = Buffer.from(JSON.stringify({ ...JSON.parse(Buffer.from(p, 'base64url').toString()), sub: bob.userId })).toString('base64url');
    expect((await rpc(`${h}.${forged}.${s}`, 'tools/list')).status).toBe(401);
    const res = await mcpPost(new Request(`${SITE}/mcp`, { method: 'POST', headers: { cookie: alice.cookie, 'content-type': 'application/json' }, body: '{}' }));
    expect(res.status).toBe(401);
  });
});

describe('tools', () => {
  it('lists them, none of which reaches the account, sharing, pairing or firmware', async () => {
    const names = (await result(await rpc(a.access_token, 'tools/list'))).result.tools.map((t) => t.name);
    expect(names).toContain('mount_disk');
    expect(names.filter((n) => /account|password|share|pair|firmware|admin|user/.test(n))).toEqual([]);
  });

  it('makes a disk, writes, reads and replaces a file on it, and restores the first version', async () => {
    const made = await call(a.access_token, 'create_blank_disk', { volume_name: 'Notes' });
    expect(made.error, made.text).toBe(false);
    const { gameId, diskId } = made.value;
    const path = `LIBRARY:/${gameId}/${diskId}/readme.txt`;
    expect((await call(a.access_token, 'write_file', { path, text: 'Blåbær\n' })).error).toBe(false);
    expect((await call(a.access_token, 'read_file', { path })).value).toEqual({ bytes: 7, text: 'Blåbær\n' });
    expect((await call(a.access_token, 'write_file', { path, text: 'two' })).text).toContain('name-exists');
    expect((await call(a.access_token, 'write_file', { path, text: 'two', replace: true })).error).toBe(false);
    expect((await call(a.access_token, 'read_file', { path })).value.text).toBe('two');
    const { versions } = (await call(a.access_token, 'list_disk_versions', { disk_id: diskId })).value;
    expect(versions).toHaveLength(3);
    expect((await call(a.access_token, 'restore_disk_version', { disk_id: diskId, version: versions.at(-1).version })).error).toBe(false);
    expect((await call(a.access_token, 'read_file', { path })).error).toBe(true);
  });

  it('stores a stash file, and says no to text the Amiga cannot hold', async () => {
    expect((await call(a.access_token, 'write_file', { path: 'STASH:/hello.txt', text: 'hi' })).error).toBe(false);
    expect((await call(a.access_token, 'read_file', { path: 'STASH:/hello.txt' })).value.text).toBe('hi');
    expect((await call(a.access_token, 'write_file', { path: 'STASH:/x.txt', text: 'smile 🙂' })).error).toBe(true);
  });

  it('takes an upload in two steps', async () => {
    const { PUT } = await import('@/app/api/blob-upload/[...key]/route');
    const bytes = randomBytes(901_120);
    const file = { sha256: createHash('sha256').update(bytes).digest('hex'), size_bytes: bytes.length };
    const { value } = await call(a.access_token, 'prepare_upload', { to: 'library', files: [file] });
    const url = new URL(value.uploads[0].url);
    const put = await PUT(new Request(url, { method: 'PUT', body: bytes }), { params: Promise.resolve({ key: url.pathname.replace('/api/blob-upload/', '').split('/') }) });
    expect(put.status).toBe(200);
    const done = await call(a.access_token, 'finish_upload', { to: 'library', files: [{ ...file, name: 'Zool.adf' }] });
    expect(done.error, done.text).toBe(false);
    expect((await call(a.access_token, 'search_library', { query: 'zool' })).value.titles).toHaveLength(1);
  });

  it('keeps one person out of another\'s library, by every id', async () => {
    const { gameId, diskId } = (await call(a.access_token, 'create_blank_disk', { volume_name: 'Private' })).value;
    const col = (await call(a.access_token, 'create_collection', { name: 'Alice only' })).value;
    const { devices } = await import('@/db/schema/devices');
    const org = (await access.identityOf({ sub: alice.userId, azp: appA }))!.orgId;
    await getDb().insert(devices).values({ id: 'dev-a', orgId: org, name: 'A500', tokenHash: 'h' });
    expect((await call(a.access_token, 'list_drives')).value.drives).toHaveLength(1);
    expect((await call(a.access_token, 'mount_disk', { drive_id: 'dev-a', disk_id: diskId })).error).toBe(false);

    const path = `LIBRARY:/${gameId}/${diskId}`;
    const tries: [string, unknown][] = [
      ['get_title', { title_id: gameId }], ['list_titles', { collection_id: col.id }], ['list_files', { path }],
      ['read_file', { path: `${path}/x` }], ['write_file', { path: `${path}/x`, text: 'x' }], ['read_file', { path: 'STASH:/hello.txt' }],
      ['list_disk_versions', { disk_id: diskId }], ['restore_disk_version', { disk_id: diskId, version: 0 }],
      ['mount_disk', { drive_id: 'dev-a', disk_id: diskId }], ['eject_disk', { drive_id: 'dev-a' }], ['next_disk', { drive_id: 'dev-a' }],
      ['rename_drive', { drive_id: 'dev-a', name: 'Mine' }], ['rename_collection', { collection_id: col.id, name: 'Mine' }],
      ['delete_collection', { collection_id: col.id }], ['add_title_to_collection', { collection_id: col.id, title_id: gameId }],
      ['remove_title_from_collection', { collection_id: col.id, title_id: gameId }], ['move_titles', { title_ids: [gameId], to_collection_id: col.id }],
      ['edit_title', { title_id: gameId, title: 'Mine' }], ['order_disks', { title_id: gameId, disk_ids: [diskId] }],
      ['combine_titles', { title_id: gameId, other_title_ids: [gameId] }], ['delete_disk', { disk_id: diskId }],
      ['set_write_protect', { disk_id: diskId, write_protected: true }], ['set_volume_name', { disk_id: diskId, name: 'Mine' }],
    ];
    for (const [name, args] of tries) expect((await call(b.access_token, name, args)).error, name).toBe(true);
    // These answer per item instead of refusing: nothing of Alice's may be named or gone.
    for (const [name, args] of [['delete_titles', { title_ids: [gameId], dry_run: false }], ['delete_files', { sources: [path, 'STASH:/hello.txt'] }],
      ['copy_files', { sources: ['STASH:/hello.txt'], dest: 'STASH:/' }]] as [string, unknown][]) {
      expect((await call(b.access_token, name, args)).text, name).not.toContain('Private');
    }
    expect((await call(b.access_token, 'list_drives')).value.drives).toEqual([]);
    expect((await call(b.access_token, 'list_titles')).value.titles).toEqual([]);
    expect((await call(b.access_token, 'search_library', { query: 'private' })).value.titles).toEqual([]);
    expect((await call(a.access_token, 'get_title', { title_id: gameId })).value.title).toBe('Private');
    expect((await call(a.access_token, 'read_file', { path: 'STASH:/hello.txt' })).value.text).toBe('hi');
    expect((await call(b.access_token, 'read_file', { path: 'STASH:/hello.txt' })).error).toBe(true);
  });

  it('deletes titles only when told it is not a dry run', async () => {
    const { gameId } = (await call(a.access_token, 'create_blank_disk', { volume_name: 'Gone' })).value;
    await call(a.access_token, 'delete_titles', { title_ids: [gameId] });
    expect((await call(a.access_token, 'get_title', { title_id: gameId })).error).toBe(false);
    await call(a.access_token, 'delete_titles', { title_ids: [gameId], dry_run: false });
    expect((await call(a.access_token, 'get_title', { title_id: gameId })).error).toBe(true);
  });
});

describe('refusals an app must be able to see', () => {
  it('keeps ROMs out of reach, in every path', async () => {
    for (const [name, args] of [['list_files', { path: 'ROM:' }], ['read_file', { path: 'ROM:/x' }], ['delete_files', { sources: ['WIFIROM:/b/x'] }],
      ['copy_files', { sources: ['STASH:/hello.txt'], dest: 'WIFIROM:/b' }]] as [string, unknown][]) {
      expect((await call(a.access_token, name, args)).text, name).toContain('a path starts with STASH:');
    }
  });

  it('says so when nothing was done, a collection does not exist, or a drive holds the disk', async () => {
    const { gameId, diskId } = (await call(a.access_token, 'create_blank_disk', { volume_name: 'Held' })).value;
    expect((await call(a.access_token, 'delete_files', { sources: ['STASH:/not-there'] })).error).toBe(true);
    expect((await call(a.access_token, 'delete_titles', { title_ids: ['nope'], dry_run: false })).error).toBe(true);
    expect((await call(a.access_token, 'create_blank_disk', { volume_name: 'X', collection_id: 'Games' })).text).toContain('no such collection');
    expect((await call(a.access_token, 'mount_disk', { drive_id: 'dev-a', disk_id: diskId })).error).toBe(false);
    expect((await call(a.access_token, 'delete_disk', { disk_id: diskId })).text).toContain('in_a_drive');
    expect((await call(a.access_token, 'next_disk', { drive_id: 'dev-a' })).error).toBe(true);
    expect((await call(a.access_token, 'eject_disk', { drive_id: 'dev-a' })).error).toBe(false);
    expect((await call(a.access_token, 'delete_disk', { disk_id: diskId })).error).toBe(false);
    expect((await call(a.access_token, 'get_title', { title_id: gameId })).error).toBe(true);
  });
});

describe('disconnecting', () => {
  it('an admin password reset puts every agent out too', async () => {
    const { resetUserPassword } = await import('@/lib/admin-password-reset');
    const carol = await signUp('carol@example.test');
    const t = await connect(carol, await register('Carol agent'));
    expect(await resetUserPassword(carol.userId, 'another-long-password')).toBe('ok');
    expect((await rpc(t.access_token, 'tools/list')).status).toBe(401);
  });

  it('new accounts carry what the sign-in library before 1.7.3 looks for, in case of a rollback', async () => {
    const { account } = await import('@/db/schema/auth');
    expect([...new Set((await getDb().select({ i: account.issuer }).from(account)).map((r) => r.i))]).toEqual(['local:credential']);
  });

  it('cuts the app off at once, token and refresh token, and nobody else\'s', async () => {
    const app = await register('Leaving agent');
    const t = await connect(alice, app);
    expect((await access.listConnectedApps(alice.userId)).map((x) => [x.name, x.host])).toContainEqual(['Leaving agent', 'this computer']);
    expect(await access.disconnectApp(bob.userId, app)).toBe(false);
    expect((await rpc(t.access_token, 'tools/list')).status).toBe(200);
    expect(await access.disconnectApp(alice.userId, app)).toBe(true);
    const res = await rpc(t.access_token, 'tools/list');
    expect(res.status).toBe(401);
    expect(res.headers.get('www-authenticate')).toContain('resource_metadata=');
    const again = await authFetch('/oauth2/token', {
      method: 'POST', headers: { 'content-type': 'application/x-www-form-urlencoded' },
      body: new URLSearchParams({ grant_type: 'refresh_token', refresh_token: t.refresh_token!, client_id: app }),
    });
    expect(again.ok).toBe(false);
    expect((await rpc(a.access_token, 'tools/list')).status).toBe(200);
  });

  it('the weekly clean-up removes only old apps nobody allowed', async () => {
    const unused = await register('Never allowed');
    expect(await access.deleteUnusedClients(Date.now())).toBe(0);
    await access.deleteUnusedClients(Date.now() + 91 * 24 * 3600_000);
    const { oauthClient } = await import('@/db/schema/auth');
    const left = (await getDb().select({ id: oauthClient.clientId }).from(oauthClient)).map((r) => r.id);
    expect(left).not.toContain(unused);
    expect(left).toContain(appA);
  });

  it('a deleted account takes its apps with it', async () => {
    const { user } = await import('@/db/schema/auth');
    const { eq } = await import('drizzle-orm');
    await getDb().delete(user).where(eq(user.id, bob.userId));
    expect((await rpc(b.access_token, 'tools/list')).status).toBe(401);
  });
});
