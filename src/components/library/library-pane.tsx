'use client';

import { useCallback, useEffect, useLayoutEffect, useRef, type ReactNode } from 'react';

/** Our key on the browser's history entry. Next keeps it when the entry is gone back to. */
const KEY = '__libraryScroll';
/** Safari refuses more than 100 replaceState calls in 30 s, so a scroll is written once it pauses. */
const SAVE_AFTER_MS = 200;

/** Before paint in the browser; the server has no layout, and would warn. */
const useBrowserLayoutEffect = typeof window === 'undefined' ? useEffect : useLayoutEffect;

function savedTop(): number {
  const y: unknown = window.history.state?.[KEY];
  return typeof y === 'number' ? y : 0;
}

/**
 * The Library's titles, in a scroll box of their own (operator 2026-12-29): the header and the collections stay where
 * they are, so a title can be dragged to any collection from anywhere in a long list. On a phone, or in a very low
 * window, it is a plain block and the page scrolls (globals.css, `pane`).
 *
 * The browser restores only the page's own scroll, so this box does it for itself: its position lives on the history
 * entry, Back (or a reload) finds it there, and any other way in starts at the top.
 */
export function LibraryPane({ viewKey, children }: {
  /** What is listed: the view, its page, grid or table, the sort. Another one starts at the top. */
  viewKey: string;
  children: ReactNode;
}) {
  const pane = useRef<HTMLDivElement>(null);
  const timer = useRef<ReturnType<typeof setTimeout> | undefined>(undefined);
  /** The address this list belongs to: a late write must not land on the page that was gone to since. */
  const href = useRef('');
  const shown = useRef<string | null>(null);

  const save = useCallback(() => {
    clearTimeout(timer.current);
    const top = pane.current?.scrollTop ?? 0;
    if (window.location.href !== href.current || top === savedTop()) return;
    window.history.replaceState({ ...window.history.state, [KEY]: top }, '');
  }, []);

  useBrowserLayoutEffect(() => {
    href.current = window.location.href;
    const first = shown.current === null;
    shown.current = viewKey;
    // On a first load the box can be scrolled before React wakes the page: that is the person's place, and moving it
    // took the button from under their click (e2e library-paging, 6 of 10).
    if (pane.current && !(first && pane.current.scrollTop > 0)) pane.current.scrollTop = savedTop();
    return () => clearTimeout(timer.current);
  }, [viewKey]);

  // After every render, not once: a router.refresh() (LiveRefresh does one whenever a drive changes) makes Next write
  // the entry afresh, without our key.
  useEffect(save);

  return (
    <div
      ref={pane}
      data-testid="library-pane"
      data-scroll-pane
      onScroll={() => { clearTimeout(timer.current); timer.current = setTimeout(save, SAVE_AFTER_MS); }}
      // A title opened straight after scrolling: written before the navigation starts.
      onClickCapture={save}
      className="relative min-w-0 flex-1 pane:-mt-1 pane:min-h-0 pane:overflow-y-auto pane:overscroll-contain pane:pb-6 pane:pt-1"
    >
      {children}
    </div>
  );
}
