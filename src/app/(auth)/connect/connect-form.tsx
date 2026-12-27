'use client';
import { useState } from 'react';
import Link from 'next/link';
import { authClient } from '@/lib/auth-client';
import { OUTLINE_STYLE } from '@/lib/settings-look';
import { AUTH_ERROR, AUTH_ERROR_STYLE, AUTH_FORM, AUTH_H1, AUTH_SUBMIT, AUTH_SUBMIT_STYLE } from '../auth-look';

const CAN = [
  'See your name and email address',
  'See your titles, collections, files and drives',
  'Put disks in your drives and eject them',
  'Add, change and delete titles, disks and files',
];

export function ConnectForm({ email, app }: { email: string; app: { name: string; host: string | null } | null }) {
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState<string | null>(null);

  async function reply(accept: boolean) {
    if (busy) return;
    setBusy(true); setError(null);
    // On success the auth client goes to the app's address itself, so the buttons stay busy until the page is left.
    let err: unknown;
    try { ({ error: err } = await authClient.oauth2.consent({ accept })); }
    catch { setError('Could not reach the server. Try again.'); setBusy(false); return; }
    if (err) { setError('This request is no longer valid. Go back to the app and connect again.'); setBusy(false); }
  }

  if (!app) {
    return (
      <div className={AUTH_FORM} data-testid="connect-unknown">
        <h1 className={AUTH_H1} style={{ color: 'var(--ink)' }}>Nothing to connect</h1>
        <p className="text-[15px]" style={{ color: 'var(--muted)' }}>
          This page is opened by an app that wants to use your library. Start from the app.
        </p>
        <Link href="/settings#agents" className="text-[14px] font-semibold underline" style={{ color: 'var(--ink)' }}>How to connect an app</Link>
      </div>
    );
  }
  return (
    <div className={AUTH_FORM} data-testid="connect-form">
      <h1 className={AUTH_H1} style={{ color: 'var(--ink)', overflowWrap: 'anywhere' }}>Allow {app.name} to use your library?</h1>
      <p className="text-[14px]" style={{ color: 'var(--muted)' }}>
        You are signed in as <strong style={{ color: 'var(--ink)' }}>{email}</strong>.{' '}
        {app.host && <>Your answer goes to <strong data-testid="connect-host" style={{ color: 'var(--ink)' }}>{app.host}</strong>. </>}
        Allow it only if you just started this from the app.
      </p>
      <div className="text-[14px]" style={{ color: 'var(--ink)' }}>
        <p className="font-semibold">It will be able to:</p>
        <ul className="mt-1.5 flex list-disc flex-col gap-1 pl-5">{CAN.map((c) => <li key={c}>{c}</li>)}</ul>
        <p className="mt-3" style={{ color: 'var(--muted)' }}>
          It cannot see your password, change your account or reach anybody else&apos;s library. You can disconnect it in Settings at any time.
        </p>
      </div>
      {error && <p role="alert" data-testid="connect-error" className={AUTH_ERROR} style={AUTH_ERROR_STYLE}>{error}</p>}
      <div className="grid grid-cols-2 gap-3">
        <button type="button" onClick={() => reply(false)} aria-disabled={busy}
                className="h-12 rounded-[12px] border text-[15px] font-semibold aria-disabled:opacity-60 focus-visible:outline-2 focus-visible:outline-offset-2 focus-visible:outline-(--ring)"
                style={OUTLINE_STYLE}>Deny</button>
        <button type="button" onClick={() => reply(true)} aria-disabled={busy} className={AUTH_SUBMIT} style={AUTH_SUBMIT_STYLE}>Allow</button>
      </div>
    </div>
  );
}
