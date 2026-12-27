# An MCP server for the library -- design (issue #24)

Operator, 2026-12-27: "add mcp server, but needs to be authenticated through your existing account before it can be used.
Scoped to only your account.", "yes, allow full usage", and a visual cue, "Connect with your agent", like a new board's
"Get started".

## What it is
`POST /mcp`, stateless, speaking MCP. An agent with no token gets 401 with the address of the sign-in; it registers itself,
opens the browser at `/sign-in`, then `/connect`, where the person presses Allow or Deny.

## Approaches considered
1. **better-auth's MCP add-on (chosen).** The same accounts, sessions and database; OAuth 2.1 with PKCE, refresh tokens,
   both ways an app introduces itself (dynamic registration, client metadata documents). Costs seven tables and 1.7.32.
2. Personal access tokens pasted into the agent: simple, but no "sign in on first run", and a secret lying in config files.
3. An outside identity provider: self-hosters would need an account with it, which breaks self-hosting parity.

## Rules
- **One person's own library.** `src/lib/mcp/access.ts` `identityOf` reads the person from the verified token and the
  organization from the database on every call. No tool takes a user or organization id.
- **Tools are the site's own routes.** `src/lib/mcp/server.ts` calls the existing handlers in-process, as the person
  (`src/lib/acting.ts`, read by `requireOrg`). Every check, limit and refusal is therefore the one the browser gets.
  Session-only checks (super-admin, password) never look there, so an agent cannot pass them.
- **Not offered:** account, password, sharing, pairing and unpairing, board firmware, admin.
- **Disconnect works at once,** although an access token lives an hour: every call looks for the consent row, which
  Disconnect deletes together with the refresh tokens. A password change does not disconnect an agent; the help says so.
- **The Allow page trusts no name.** Anybody can register an app called "Claude", so it also shows where the answer goes, and
  no other site may frame it.
- `delete_titles` is a dry run unless told otherwise. Everything else that destroys has a history version or is named
  in its tool's description, and carries MCP's destructive hint so agents ask first.
- **No https, no agents.** On a plain-http address `mcpResource()` is null: the plugins are left out and `/mcp` is 404.
- Apps that registered and were never allowed are deleted after a week, by the weekly clean-up job.

## Deploy order
Migration 0074 first, then the code: better-auth 1.7.32 refuses to start against the old `account.issuer` column. The
migration also suits the old code, so the time between the two is safe.
