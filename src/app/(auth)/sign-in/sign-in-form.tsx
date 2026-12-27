'use client';
import { useState } from 'react';
import { useRouter } from 'next/navigation';
import { signIn } from '@/lib/auth-client';
import { authErrorText } from '@/lib/auth-errors';
import {
  AUTH_ERROR, AUTH_ERROR_STYLE, AUTH_FIELD, AUTH_FIELD_STYLE, AUTH_FIELD_WRAP, AUTH_FORM, AUTH_H1, AUTH_LABEL, AUTH_SUBMIT,
  AUTH_SUBMIT_STYLE,
} from '../auth-look';
import { safeReturnPath } from '@/lib/sign-in-return';

export function SignInForm({ expired = false, next = '/' }: { expired?: boolean; next?: string }) {
  const router = useRouter();
  const [email, setEmail] = useState('');
  const [password, setPassword] = useState('');
  const [error, setError] = useState<string | null>(null);
  const [busy, setBusy] = useState(false);

  async function onSubmit(e: React.FormEvent) {
    e.preventDefault();
    if (busy) return;
    setBusy(true); setError(null);
    // A dropped connection rejects instead of returning an error; the button must come back either way.
    let err: Awaited<ReturnType<typeof signIn.email>>['error'];
    let data: Awaited<ReturnType<typeof signIn.email>>['data'];
    try { ({ error: err, data } = await signIn.email({ email, password })); }
    catch { setError('Could not reach the server. Try again.'); return; }
    finally { setBusy(false); }
    if (err && 'error' in err && err.error === 'invalid_signature') {
      // An app's request is good for ten minutes and travels in the address; past that every sign-in here would fail.
      window.history.replaceState(null, '', '/sign-in');
      setError('The app waited too long. Sign in here, then connect again from the app.');
      return;
    }
    if (err) { setError(authErrorText('in', err)); return; }
    // An app asked for this sign-in (src/lib/mcp/auth-plugins.ts): the auth client is already on its way to /connect.
    if (data?.redirect && data.url) return;
    // "/" sends the person to their chosen start page (src/app/page.tsx); an expired session goes back where it was.
    router.push(safeReturnPath(next));
  }

  return (
    <form onSubmit={onSubmit} data-testid="sign-in-form" className={AUTH_FORM}>
      <h1 className={AUTH_H1} style={{ color: 'var(--ink)' }}>Welcome back</h1>
      {expired && (
        <p role="status" data-testid="session-expired" className={AUTH_ERROR}
           style={{ background: 'var(--warning-bg)', color: 'var(--warning-fg)' }}>
          Your session has expired. Please sign in again.
        </p>
      )}
      <div className={AUTH_FIELD_WRAP}>
        <label htmlFor="email" className={AUTH_LABEL} style={{ color: 'var(--ink)' }}>Email</label>
        <input id="email" type="email" autoComplete="email" required value={email}
               onChange={(e) => setEmail(e.target.value)} className={AUTH_FIELD} style={AUTH_FIELD_STYLE} />
      </div>
      <div className={AUTH_FIELD_WRAP}>
        <label htmlFor="password" className={AUTH_LABEL} style={{ color: 'var(--ink)' }}>Password</label>
        <input id="password" type="password" autoComplete="current-password" required minLength={8} value={password}
               onChange={(e) => setPassword(e.target.value)} className={AUTH_FIELD} style={AUTH_FIELD_STYLE} />
      </div>
      {error && <p role="alert" data-testid="auth-error" className={AUTH_ERROR} style={AUTH_ERROR_STYLE}>{error}</p>}
      <button type="submit" aria-disabled={busy} className={AUTH_SUBMIT} style={AUTH_SUBMIT_STYLE}>
        {busy ? 'Signing in…' : 'Sign in'}
      </button>
    </form>
  );
}
