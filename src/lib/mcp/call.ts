import type { CallToolResult } from '@modelcontextprotocol/server';

/**
 * A tool's way into the site: it calls the same route handler the website's own buttons call, in this process, as the
 * connected person (runAs in src/app/mcp/route.ts). So a tool can do nothing the website would refuse, and a rule added
 * to a route holds for tools without anyone remembering them.
 */
type Handler = (request: Request, ctx: { params: Promise<never> }) => Promise<Response>;
type Call = { params?: Record<string, string>; query?: Record<string, string | undefined>; json?: unknown; form?: FormData; method?: string };

export async function callRoute(handler: unknown, { params = {}, query = {}, json, form, method }: Call = {}): Promise<Response> {
  // Only the query is ever read from this address; the handler is already chosen.
  const url = new URL('http://localhost/mcp-tool');
  for (const [k, v] of Object.entries(query)) if (v !== undefined) url.searchParams.set(k, v);
  const init: RequestInit = json !== undefined
    ? { method: method ?? 'POST', headers: { 'content-type': 'application/json' }, body: JSON.stringify(json) }
    : form ? { method: method ?? 'POST', body: form } : { method: method ?? 'GET' };
  return (handler as Handler)(new Request(url, init), { params: Promise.resolve(params) as Promise<never> });
}

export function ok(value: unknown): CallToolResult {
  return { content: [{ type: 'text', text: typeof value === 'string' ? value : JSON.stringify(value) }] };
}

export function failed(message: string): CallToolResult {
  return { isError: true, content: [{ type: 'text', text: message }] };
}

/** A route's answer as a tool's: the JSON it sent, or its refusal code and words as an error the app can read. */
export async function answer(response: Response): Promise<CallToolResult> {
  const text = await response.text();
  if (response.ok) return ok(text || 'Done.');
  if (response.status >= 500 && !text) return failed('The server could not do that.');
  return failed(text || `Refused (${response.status}).`);
}

/**
 * As answer(), for the routes that take many things and answer 200 with a verdict on each: an app must not read "none of
 * them" as done. `asked` is how many it named, for the answers that only list what was left out.
 */
export async function answerEach(response: Response, asked = 0): Promise<CallToolResult> {
  if (!response.ok) return answer(response);
  const body = (await response.json()) as Record<string, unknown>;
  const list = (k: string) => (Array.isArray(body[k]) ? body[k] as { ok?: boolean }[] : []);
  const items = list('items');
  const bad = items.filter((i) => i.ok === false).length + ['missing', 'kept', 'rejected'].reduce((n, k) => n + list(k).length, 0);
  const total = items.length || asked;
  if (!bad) return ok(body);
  const text = `${bad} of ${Math.max(total, bad)} not done.\n${JSON.stringify(body)}`;
  return bad >= total ? failed(text) : ok(text);
}

export async function route(handler: unknown, call?: Call): Promise<CallToolResult> {
  return answer(await callRoute(handler, call));
}

/** What a tool throws is logged here and never sent: a database error's text is no business of an app's. */
export async function guarded(name: string, run: () => Promise<CallToolResult>): Promise<CallToolResult> {
  try { return await run(); } catch (err) {
    console.error(`mcp: ${name} failed`, err);
    return failed('Something went wrong on the server, so this may not have been done. Look before trying again.');
  }
}
