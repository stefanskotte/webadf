'use client';
import { useState } from 'react';
import { Check, Copy } from 'lucide-react';
import { OUTLINE_BTN, OUTLINE_STYLE } from '@/lib/settings-look';

/** A text to paste somewhere else, with a Copy button that says what happened. */
export function CopyText({ text, label, testId }: { text: string; label: string; testId?: string }) {
  const [state, setState] = useState<'idle' | 'copied' | 'failed'>('idle');
  async function copy() {
    try { await navigator.clipboard.writeText(text); setState('copied'); } catch { setState('failed'); }
    setTimeout(() => setState('idle'), 2500);
  }
  return (
    <div className="flex min-w-0 items-center gap-2">
      <code data-testid={testId} className="min-w-0 flex-1 select-all overflow-x-auto whitespace-nowrap rounded-[9px] px-3 py-2 font-mono text-[13px]"
            style={{ background: 'var(--track)', color: 'var(--ink)' }}>{text}</code>
      <button type="button" onClick={copy} aria-label={`Copy ${label}`} className={`${OUTLINE_BTN} inline-flex shrink-0 items-center gap-1.5`} style={OUTLINE_STYLE}>
        {state === 'copied' ? <Check aria-hidden className="size-4" /> : <Copy aria-hidden className="size-4" />}
        <span role="status">{state === 'copied' ? 'Copied' : state === 'failed' ? 'Select and copy it' : 'Copy'}</span>
      </button>
    </div>
  );
}
