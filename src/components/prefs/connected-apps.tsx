'use client';
import { useRef, useState } from 'react';
import { useRouter } from 'next/navigation';
import { HelpTip } from '@/components/help/help-tip';
import { CopyText } from '@/components/agents/copy-address';
import { CARD_STYLE, OUTLINE_BTN, OUTLINE_STYLE, SETTINGS_CARD, SETTINGS_H2 } from '@/lib/settings-look';

export type AppRow = { clientId: string; name: string; host: string | null; since: string };

/** Settings > Connected agents: the address to give an agent, how, and the ones allowed in, each with Disconnect. */
export function ConnectedApps({ address, apps }: { address: string | null; apps: AppRow[] }) {
  const router = useRouter();
  const headingRef = useRef<HTMLHeadingElement>(null);
  const [gone, setGone] = useState<string[]>([]);
  const [busy, setBusy] = useState<string | null>(null);
  const [error, setError] = useState<string | null>(null);
  const rows = apps.filter((a) => !gone.includes(a.clientId));

  async function disconnect(app: AppRow) {
    if (busy) return;
    setBusy(app.clientId); setError(null);
    try {
      const res = await fetch('/api/me/connected-apps', {
        method: 'DELETE', headers: { 'content-type': 'application/json' }, body: JSON.stringify({ clientId: app.clientId }),
      });
      if (!res.ok && res.status !== 404) throw new Error(String(res.status));   // 404: already disconnected elsewhere
      setGone((g) => [...g, app.clientId]);
      headingRef.current?.focus();   // the focused button is about to go
      router.refresh();
    } catch { setError(`Couldn't disconnect ${app.name}. Try again.`); } finally { setBusy(null); }
  }

  return (
    <section id="agents" aria-labelledby="agents-heading" data-testid="connected-apps" className={SETTINGS_CARD} style={CARD_STYLE}>
      <div className="flex items-center gap-2">
        <h2 id="agents-heading" ref={headingRef} tabIndex={-1} className={SETTINGS_H2} style={{ color: 'var(--ink)' }}>Connected agents</h2>
        <HelpTip topic="agents" />
      </div>
      <p className="mt-1.5 text-[14px]" style={{ color: 'var(--muted)' }}>
        Claude, or another agent that speaks MCP, can work with your library: find a title, put it in your drive, sort and add disks.
      </p>
      {address ? (
        <div className="mt-4 flex flex-col gap-4">
          <div className="flex flex-col gap-1.5">
            <p className="text-[13px] font-medium" style={{ color: 'var(--ink)' }}>Address for your agent</p>
            <CopyText text={address} label="the address" testId="mcp-address" />
          </div>
          <div className="flex flex-col gap-1.5">
            <p className="text-[13px] font-medium" style={{ color: 'var(--ink)' }}>Or, in Claude Code</p>
            <CopyText text={`claude mcp add --transport http webfloppy ${address}`} label="the Claude Code command" />
          </div>
          <p className="text-[13px]" style={{ color: 'var(--muted)' }}>The first time it is used, your agent opens this site: sign in and press Allow.</p>
        </div>
      ) : (
        <p className="mt-4 text-[14px]" data-testid="mcp-unavailable" style={{ color: 'var(--ink)' }}>This server needs an https address before an agent can connect to it.</p>
      )}
      <ul className="mt-5 flex flex-col" data-testid="connected-apps-list">
        {rows.map((a) => (
          <li key={a.clientId} className="flex items-center gap-3 border-t py-3" style={{ borderColor: 'var(--line)' }}>
            <div className="min-w-0 flex-1">
              <p className="truncate text-[14px] font-semibold" style={{ color: 'var(--ink)' }}>{a.name}</p>
              <p className="truncate text-[13px]" style={{ color: 'var(--muted)' }}>{a.host ? `${a.host} · ` : ''}Connected {a.since}</p>
            </div>
            <button type="button" onClick={() => disconnect(a)} aria-disabled={busy !== null} aria-label={`Disconnect ${a.name}`}
                    className={OUTLINE_BTN} style={OUTLINE_STYLE}>{busy === a.clientId ? 'Disconnecting…' : 'Disconnect'}</button>
          </li>
        ))}
        {rows.length === 0 && <li className="border-t pt-3 text-[13px]" style={{ borderColor: 'var(--line)', color: 'var(--muted)' }}>No agent is connected.</li>}
      </ul>
      {error && <p role="alert" className="mt-2 text-[13px]" style={{ color: 'var(--danger-strong)' }}>{error}</p>}
    </section>
  );
}
