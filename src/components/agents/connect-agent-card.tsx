'use client';
import { useState, useSyncExternalStore } from 'react';
import { Bot, X } from 'lucide-react';
import { Link } from '@/components/shell/link';
import { CopyText } from './copy-address';

const KEY = 'wf-connect-agent-dismissed';

function readDismissed(): boolean {
  try { return window.localStorage.getItem(KEY) === '1'; } catch { return false; }
}
function subscribe(onChange: () => void) {
  window.addEventListener('storage', onChange);
  return () => window.removeEventListener('storage', onChange);
}

/**
 * "Connect with your agent" (operator 2026-12-27): the Library's cue that Claude, or another agent, can work with it.
 * Built as a new board's "Get started" (devices/get-started.tsx): three numbered steps and a Dismiss, per browser. The
 * page draws it only until the person's first app is connected; Settings always has the same address.
 *
 * Kept short, because the titles are what the page is for: on a phone only the name and the way to Settings (nobody
 * pastes the address into an agent from there), and from `lg` the steps share the heading's line.
 */
export function ConnectAgentCard({ address }: { address: string }) {
  const stored = useSyncExternalStore(subscribe, readDismissed, () => false);
  const [dismissed, setDismissed] = useState(false);
  if (stored || dismissed) return null;

  function dismiss() {
    try { window.localStorage.setItem(KEY, '1'); } catch { /* private window: hidden until reload */ }
    setDismissed(true);
  }
  const steps = ['Add this address to your agent', 'Sign in here and press Allow', <>Ask it: <em>&ldquo;put Lemmings in my drive&rdquo;</em></>];
  return (
    <section aria-label="Connect with your agent" data-testid="connect-agent"
             className="mx-4 mb-5 flex items-start md:mx-7 lg:mx-7 gap-3 rounded-[14px] border px-4 py-3 max-sm:mb-4" style={{ borderColor: 'var(--line)', background: 'var(--surface)' }}>
      <span aria-hidden="true" className="flex size-10 shrink-0 items-center justify-center rounded-[11px] max-sm:hidden"
            style={{ background: 'var(--ink)', color: 'var(--surface)' }}><Bot className="size-5" /></span>
      <div className="flex min-w-0 flex-1 flex-col gap-2.5 max-sm:gap-0.5">
        <div className="flex flex-wrap items-center gap-x-6 gap-y-2">
        <span className="text-[14px] font-semibold" style={{ color: 'var(--ink)' }}>Connect with your agent</span>
        <ol className="flex flex-row flex-wrap gap-x-6 gap-y-1.5 max-sm:hidden">
          {steps.map((s, i) => (
            <li key={i} className="flex items-center gap-2 text-[13px]" style={{ color: 'var(--muted)' }}>
              <span aria-hidden="true" className="flex size-6 shrink-0 items-center justify-center rounded-full font-mono text-[12px] font-semibold"
                    style={{ background: 'var(--track)', color: 'var(--ink)' }}>{i + 1}</span>
              <span>{s}</span>
            </li>
          ))}
        </ol>
        </div>
        <div className="flex flex-wrap items-center gap-x-4 gap-y-2">
          <div className="min-w-0 max-w-full max-sm:hidden sm:w-[440px]"><CopyText text={address} label="the address" /></div>
          <Link href="/settings#agents" className="text-[13px] font-semibold underline max-sm:py-1.5" style={{ color: 'var(--ink)' }}>How to add it</Link>
        </div>
      </div>
      <button type="button" onClick={dismiss} data-testid="connect-agent-dismiss" aria-label="Dismiss Connect with your agent" title="Dismiss"
              className="-mt-1 inline-flex size-8 shrink-0 items-center justify-center rounded-[9px] hover:bg-[var(--track)] max-sm:-mt-2 max-sm:-mr-2 max-sm:size-11"
              style={{ color: 'var(--muted)' }}>
        <X aria-hidden className="size-4" />
      </button>
    </section>
  );
}
