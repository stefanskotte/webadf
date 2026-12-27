'use client';

import { useEffect, useRef, useState, type ReactNode, type Ref } from 'react';
import type { FsEntry, Listing } from '@/lib/files/types';
import { phoneSortAfter, type FilesSort, type FilesSortKey } from '@/lib/files/sort';
import { headerCheck, type Selection } from '@/lib/files/selection';
import { refusalWords } from '@/lib/files/words';
import { entryGlyph } from '@/lib/disk-files-look';
import { ProtectionCells } from '@/components/disks/protection-cells';
import { PANE_DEVICES, type Device } from '@/lib/files/path';
import { paneRows, paneFoot, viewCounts, type PaneView } from '@/lib/files/view';
import type { HelpTopicId } from '@/lib/help/topics';
import { HelpTip } from '@/components/help/help-tip';
import { Switch } from '@/components/ui/switch';
import { acceptsCopies, addToLibraryReason, bootOnceButtons, holdsFiles, isDiskCrumb, netBoardOf, romBusChoice, romBusWords, romPlace, upCrumb } from '@/lib/files/pane-rules';
import { RomBusControl } from './rom-bus-control';
import { DiskCrumbGlyph } from './disk-crumb-glyph';
import { listsDisks, shelfOf } from '@/lib/files/shelf-rules';
import { isNetVolume, netTitle, readAgo } from '@/lib/files/net-rules';
import { DIR_CUT } from '@/lib/remote-limits';
import { diskRowWords, paneSize } from '@/lib/files/disk-row';
import { JOB_WORDS } from '@/lib/rom/job-words';

/**
 * One side of the Files manager. Presentational: the manager (files-manager.tsx) owns fetching, sort and selection
 * and is called back. EVERY row index here -- `selection`, `onRowClick`, `onRowOpen`, `onDragStartRows` -- is an
 * index into the entries AFTER `paneRows(listing.entries, sort, view)`, the order the rows are drawn in; the manager
 * draws the same rows (paneRows) to map an index back to its entry.
 */
export type PaneProps = {
  /** The device chips to offer (paneDevices); every pane device when not given. */
  devices?: readonly Device[];
  side: 'left' | 'right'; active: boolean; listing: Listing | null; loading: boolean; error: string | null;
  /** The label of a NET: listing the Amiga is being asked for ("Reading Work:Programs from A500…"), else null. */
  pending?: string | null;
  sort: FilesSort; selection: Selection; showComment: boolean;
  /** This pane's filter and the shared Show .info (R6, R7). */
  view: PaneView;
  onFilter(text: string): void; onShowInfo(show: boolean): void;
  /** The topic of the header's "?" (paneHelpTopic: stash-net in STASH: and NET:, files in LIBRARY:). */
  help: HelpTopicId;
  filterRef?: Ref<HTMLInputElement>;
  onActivate(byMouse?: boolean): void; onNavigate(path: string): void; onSort(key: FilesSortKey): void;
  /** Below lg: the one sort button's next order (phoneSortAfter). */
  onSetSort(sort: FilesSort): void;
  /** The header's Select all: every shown row, or (false) none. */
  onPickAll(all: boolean): void;
  onRowClick(index: number, mods: { shift: boolean; toggle: boolean }): void; onRowOpen(index: number, how?: 'dblclick' | 'key'): void;
  onDragStartRows(indexes: number[], e: React.DragEvent): void; onDropRows(e: React.DragEvent): void;
  /** A disk image's own Add to library on its STASH: row (R8): that one row, whatever is picked. */
  onAddToLibrary(index: number): void;
  /** A ROM row whose job failed (job-rows.ts): Try again asks for the job afresh; Dismiss lets the row's words go. */
  onRomRetry?(jobId: string): void;
  onRomDismiss?(jobId: string): void;
  /** A ROM: row's Boot once on <board> (one per board it can boot on now, `rom.bootOn`): that row alone. */
  onBootOnce?(index: number, boardId: string): void;
  /** A ROM: row whose machine is not set: the user says which bus it is for (romBusChoice): that row alone. */
  onSetRomBus?(index: number, bus: 16 | 32): void;
  strip?: ReactNode;   // the disk strip of the disk the pane is in (also one whose image could not be read)
  /** Inside a disk, below lg: Add files to <disk> (add-files-button.tsx), under the strip. */
  addFiles?: ReactNode;
  errorAction?: ReactNode;   // under the error (or the pending line), e.g. a way back to LIBRARY: when the place is gone
  /** The crumbs to show while there is no listing (a NET: place pending or refused). */
  fallbackCrumbs?: { label: string; path: string }[];
};

/** The device chips below lg (increment 2, R1; Files 2 §2.1): STASH:, LIBRARY:, NET:, ROM: (WIFIROM: with a ROM board). */
const chipsOf = (devices: readonly Device[]) => devices.map((d) => `${d}:`);

/** Below lg only Name is a column: the size and date go on a second line under the name (no sideways scroll). */
const COLUMNS: { key: FilesSortKey; label: string; right?: boolean }[] = [
  { key: 'name', label: 'Name' }, { key: 'size', label: 'Size', right: true },
  { key: 'protection', label: 'Protection' }, { key: 'date', label: 'Date' },
];

export { paneSize };

/** A ROM row's version, "40.63", or a dash (rom boards). */
const romVer = (e: FsEntry) => (e.rom && e.rom.ver !== null && e.rom.rev !== null ? `${e.rom.ver}.${e.rom.rev}` : '—');
/** The marks a ROM row draws as ★ and a tag rather than as a pill (wifirom-driver.ts listBoard). */
const ROM_OWN_MARKS = new Set(['running', 'default']);
/** What a board row's mark says (wifirom-driver.ts boardMarks). */
const ROM_BOARD_MARK: Record<string, string> = {
  offline: JOB_WORDS.offline, 'no-report': JOB_WORDS.no_report, 'amiga-off': JOB_WORDS.amiga_off, 'adapter-error': JOB_WORDS.adapter_error,
};

/**
 * The marks a row shows as pills: a ROM row's ★ and running are drawn on their own; a ROM: row says which boards hold
 * it; a board row says why it is greyed.
 */
function marksOf(e: FsEntry): string[] {
  if (e.kind === 'romboard') return e.marks.map((m) => ROM_BOARD_MARK[m] ?? m);
  if (e.kind !== 'rom') return e.marks;
  const own = e.marks.filter((m) => !ROM_OWN_MARKS.has(m));
  return e.rom?.onBoards?.length ? [...own, `on ${e.rom.onBoards.join(', ')}`] : own;
}

/**
 * The type chip: the Browse glyph for files and folders; a title and a board are folders here. A disk row draws the
 * disk sign instead (DiskRowName).
 */
function glyphOf(e: FsEntry): { label: string; bg: string; fg: string } {
  // A volume of a board's Amiga (NET: volumes, spec 2026-10-30) is a folder too.
  if (e.kind === 'collection' || e.kind === 'volume') return entryGlyph({ kind: 'dir', name: e.name });
  if (e.kind === 'title') return { label: 'TTL', bg: 'var(--dir-bg)', fg: 'var(--accent-blue)' };
  if (e.kind === 'disk') return { label: 'DSK', bg: 'var(--dir-bg)', fg: 'var(--accent-blue)' };   // not drawn: DiskRowName
  // A board under NET: opens as its queue, so it is a folder here too (increment 3).
  if (e.kind === 'board') return { label: 'BRD', bg: 'var(--dir-bg)', fg: 'var(--accent-blue)' };
  // ROM boards (ROM:/WIFIROM:): a board is a folder; a ROM image is a file (its .rom name picks the glyph).
  if (e.kind === 'romboard') return { label: 'BRD', bg: 'var(--dir-bg)', fg: 'var(--accent-blue)' };
  // A ROM image: its own chip, whatever its name says (a ROM: name is free text, "Kickstart 3.1 (A500)").
  if (e.kind === 'rom') return { label: 'ROM', bg: 'var(--track)', fg: 'var(--ink)' };
  // An archive is a file to the glyph (its name picks it: LHA, ZIP) and to the row's look (ruling 7); its Open says more.
  return entryGlyph({ kind: e.kind === 'archive' ? 'file' : e.kind, name: e.name });
}

/**
 * A title's disk row (tester report 2026-11-15: "DSK Disk 1" read as a folder WebADF had made): the disk sign, the
 * label, then what the image is -- "Disk 1 · ADF, 880 KB". From lg the size is the Size column's, so the name says
 * "Disk 1 · ADF" and the row still reads across. A screen reader hears "disk image Disk 1, ADF, 880 KB" once.
 */
function DiskRowName({ e }: { e: FsEntry }) {
  const w = diskRowWords(e);
  return (
    <>
      <span aria-hidden className="flex w-[30px] shrink-0 justify-center" style={{ color: 'var(--ink)' }}>
        <DiskCrumbGlyph size={14} className="" />
      </span>
      <span data-testid="pane-disk-spoken" className="sr-only">{w.spoken}</span>
      <span aria-hidden className="truncate font-semibold" style={{ color: 'var(--ink)' }}>{e.name}</span>
      <span aria-hidden data-testid="pane-disk-image" className="shrink-0 whitespace-nowrap" style={{ color: 'var(--muted)' }}>
        · {w.format}{w.size && <span className="lg:hidden">, {w.size}</span>}
      </span>
    </>
  );
}

/** A file, or an archive (a file that also opens as a folder): the rows that have a size. */
const sized = (e: FsEntry) => (e.kind === 'file' || e.kind === 'archive' || e.kind === 'rom') && e.size !== null;

/** Below lg, the line under a row's name: what the Size and Date columns say at lg ("6 B · 2019-08-14", "12 titles"). */
export function subLine(e: FsEntry): string {
  // A ROM row: its version and bus too, which are columns at lg (rom boards).
  const rom = e.rom ? [romVer(e), romBusWords(e)] : [];
  return [sized(e) ? paneSize(e.size!) : e.sizeText ?? null, ...rom, e.date ? e.date.slice(0, 10) : null]
    .filter((x): x is string => x !== null).join(' · ');
}

/** The header's right-hand line: a disk's free space and format, otherwise the listing's own meta. */
function metaOf(l: Listing): string {
  const d = l.disk;
  if (!d) return l.meta;
  const fmt = `${d.filesystem ?? 'No filesystem'} ${d.hd ? 'HD' : 'DD'}`;
  return d.freeBytes === null ? fmt : `${paneSize(d.freeBytes)} free · ${fmt}`;
}

/**
 * The clock "read 40 s ago" counts on (NET: volumes, spec 2026-10-30 §5): null until mounted, so the server's HTML and
 * the first client render agree, then ticking every 5 s while `on`.
 */
function useNow(on: boolean): number | null {
  const [now, setNow] = useState<number | null>(null);
  useEffect(() => {
    if (!on) return;
    const tick = () => setNow(Date.now());
    const first = setTimeout(tick, 0);
    const every = setInterval(tick, 5_000);
    return () => { clearTimeout(first); clearInterval(every); };
  }, [on]);
  return now;
}

export function Pane({ filterRef, ...p }: PaneProps) {
  const { side, listing, sort, selection, view } = p;
  const pending = p.pending ?? null;
  // A volume's title bar names the board and the Amiga path, and how old a remembered listing is (§5).
  const title = listing ? netTitle(listing) : null;
  const now = useNow(listing?.net?.readAt != null);
  const ago = listing?.net && now !== null ? readAgo(listing.net.readAt, now) : null;
  const rows = listing ? paneRows(listing.entries, sort, view) : [];
  const counts = listing ? viewCounts(listing.entries, view) : { total: 0, shown: 0, infoHidden: 0 };
  const tid = (s: string) => `pane-${side}-${s}`;
  const device = listing ? listing.path.slice(0, listing.path.indexOf(':') + 1) : 'LIBRARY:';
  const crumbs = listing?.crumbs ?? p.fallbackCrumbs ?? [];
  // Past a title that opens straight into its one disk (upCrumb, ruling 2026-11-16).
  const parent = upCrumb(crumbs);

  const picked = [...selection.picked].filter((i) => i < rows.length).sort((a, b) => a - b);
  // Select all is of the rows that can be picked: a ROM on its way (job-rows.ts) is not one.
  const allState = headerCheck(picked.length, rows.filter((e) => !e.romJob?.placeholder).length);
  const pickedBytes = picked.reduce((n, i) => n + (rows[i].size ?? 0), 0);
  // A writable STASH: folder takes files from the computer, and a board's queue sends them (increment 3, C2): said
  // where the eye ends up, with nothing picked.
  const dropHere = listing && !listing.disk && holdsFiles(listing) && listing.writable;
  const sendHere = netBoardOf(listing) !== null;
  const base = listing ? (dropHere ? `${listing.meta} · Drop files here` : sendHere ? `${listing.meta} · Drop files to send them` : listing.meta) : '';
  const foot = listing ? paneFoot({ base, shown: counts.shown, total: counts.total, infoHidden: counts.infoHidden, picked: picked.length, pickedSize: paneSize(pickedBytes) }) : '';
  const sideName = side === 'left' ? 'left' : 'right';
  const onlyInfo = view.hideInfo && !view.filter.trim() && counts.infoHidden > 0 && counts.shown === 0;
  // Rows that hold files drag (C2), titles on LIBRARY: or in a collection, to be filed (Files 2 §3.2), and a title's DSK
  // rows, to be copied onto a volume (spec 2026-11-02). Collection rows do not drag.
  const shelf = shelfOf(listing) !== null;
  // A volume's rows drag out as copies (NET: volumes, spec 2026-10-30 §5).
  // ROMs drag out of ROM: and off a board, to be copied (rom boards).
  const rom = romPlace(listing);
  const drags = holdsFiles(listing) || shelf || isNetVolume(listing) || listsDisks(listing) || rom === 'rom' || rom === 'board';
  // ROM: and a board's images show Version and Bus in place of Protection (rom boards).
  const romCols = rom === 'rom' || rom === 'board';
  // A board that is offline or whose Amiga is off: its rows greyed (the read-only line says why).
  const greyed = rom === 'board' && !!listing && !listing.writable;
  // A STASH: folder's disk images can each go into the library from their row (R8); not inside an archive.
  const addable = (e: FsEntry) => !!listing && !e.marks.includes('in the library') && addToLibraryReason(listing, [e]) === null;
  const rowAct = 'shrink-0 rounded-[4px] text-[11.5px] underline underline-offset-2 max-lg:min-h-11 max-lg:px-1 focus-visible:outline-2 focus-visible:outline-(--ring)';

  const cell = 'border-b px-2.5 py-[7px] whitespace-nowrap';
  // A whole-width row: the checkbox, the four columns (five with Version and Bus) and the Comment column when shown.
  const span = 5 + (romCols ? 1 : 0) + (p.showComment ? 1 : 0);
  const cellStyle = { borderColor: 'var(--hairline)' } as const;

  // A double-click on Up one level goes up one level only, whenever its second click lands. The listing may have arrived
  // by then, and the second click takes whatever is under the pointer: the row itself, or at a root, or once a disk's
  // strip has gone, a real row that it would pick and open. So the rest of a click sequence (detail > 1, the browser's
  // own count, so its own double-click time) that began by going up is the pane's to swallow, before any control sees it.
  const wentUp = useRef(false);
  const upHadFocus = useRef(false);
  const sectionRef = useRef<HTMLElement>(null);
  const focusManager = () => sectionRef.current?.closest<HTMLElement>('[tabindex]')?.focus({ preventScroll: true });
  function goUp(ev: React.MouseEvent, path: string) {
    // A mouse click leaves the keys on the manager, as a click on a row does: a browser that focuses a clicked button would
    // have the next Enter or Space climb again. Enter on the button (detail 0) stays there, so it walks on up.
    if (ev.detail >= 1) focusManager();
    if (ev.detail > 1) return;   // the rest of a double-click on a folder, which brought this row under the pointer
    wentUp.current = true;
    upHadFocus.current = ev.currentTarget.contains(document.activeElement);
    p.onNavigate(path);
  }
  function holdSecondClick(ev: React.MouseEvent) {
    if (ev.detail <= 1) wentUp.current = false;
    else if (wentUp.current) { ev.preventDefault(); ev.stopPropagation(); focusManager(); }   // its mouse-down focused what is under it
  }
  // Enter on the row can take the row away (a root, a refused place). The focus would fall to the page and the keys with
  // it, so it goes where a click in the pane puts it: the manager, the nearest focusable thing around the pane.
  const hasUpRow = !!listing && !!parent;
  useEffect(() => {
    if (hasUpRow || !upHadFocus.current) return;
    upHadFocus.current = false;
    if (document.activeElement === document.body) focusManager();
  }, [hasUpRow]);

  return (
    <section ref={sectionRef} data-testid={`pane-${side}`} data-active={p.active ? 'true' : 'false'}
             aria-label={side === 'left' ? 'Left pane' : 'Right pane'}
             onMouseDown={() => p.onActivate(true)} onFocus={() => p.onActivate()}
             onClickCapture={holdSecondClick} onDoubleClickCapture={holdSecondClick}
             // Only a writable folder inside a disk or in STASH:, a board's queue, or LIBRARY: and a collection (where
             // titles and disk images are filed) take a drop; anywhere else the browser shows no-drop.
             onDragOver={(e) => { if ((acceptsCopies(listing) && listing!.writable) || shelf) e.preventDefault(); }}
             onDrop={(e) => { e.preventDefault(); p.onDropRows(e); }}
             className="flex min-w-0 flex-col max-lg:rounded-t-[20px]" style={{ background: 'var(--surface)' }}>
      {/* The title bar (Files 2 §2.2): the path and the meta, dark on the source pane and the soft tint on the
          destination -- the one sign of which way Copy and Move go. */}
      <div data-testid={tid('title')} data-role={p.active ? 'source' : 'destination'}
           className="flex min-w-0 items-center gap-1.5 px-3.5 py-2 max-lg:rounded-t-[20px]"
           style={p.active ? { background: 'var(--ink)', color: 'var(--surface)' } : { background: 'var(--viewing-bg)', color: 'var(--ink)' }}>
        {title ? (
          // A volume (§5): "A500 · Work:Programs" in place of the crumbs; the Up one level row, Parent and Root still walk up.
          <span className="flex min-w-0 flex-wrap items-baseline gap-x-2 font-mono text-[13px]">
            <span data-testid={tid('net-title')} aria-current="location" className="font-medium [overflow-wrap:anywhere]">{title}</span>
            {ago && <span data-testid={tid('read-ago')} className="text-[12px]" style={{ color: p.active ? 'var(--on-ink-muted)' : 'var(--muted-2)' }}>{ago}</span>}
          </span>
        ) : (
        <nav aria-label="Path" className="flex min-w-0 flex-wrap items-center font-mono text-[13px]">
          {crumbs.map((c, i) => (
            <span key={c.path} className="flex items-center">
              {i > 0 && !crumbs[i - 1].label.endsWith(':') && <span aria-hidden style={{ color: p.active ? 'var(--on-ink-muted)' : 'var(--muted-2)' }}>/</span>}
              <button type="button" data-testid={tid(`crumb-${i}`)} onClick={() => p.onNavigate(c.path)}
                      aria-current={i === crumbs.length - 1 ? 'location' : undefined}
                      {...(isDiskCrumb(listing, c.path) ? { 'data-kind': 'disk', 'aria-label': `disk ${c.label}` } : {})}
                      className="rounded-[4px] font-medium [overflow-wrap:anywhere] hover:underline max-lg:min-h-11 max-lg:px-1 focus-visible:outline-2 focus-visible:outline-(--ring)"
                      style={{ color: p.active ? 'var(--surface)' : 'var(--ink)' }}>
                {isDiskCrumb(listing, c.path) && <DiskCrumbGlyph testId={tid(`crumb-${i}-disk`)} />}{c.label}
              </button>
            </span>
          ))}
        </nav>
        )}
        {listing && (
          <span data-testid={tid('meta')} className="ml-auto shrink-0 pl-2 text-[12px]" style={{ color: p.active ? 'var(--on-ink-muted)' : 'var(--muted-2)' }}>
            {metaOf(listing)}
          </span>
        )}
        <HelpTip topic={p.help} onInk={p.active} className={listing ? '' : 'ml-auto'} />
      </div>
      {/* The tools row: the chips (below lg), the filter and Show .info, the read-only line. With no listing only the
          chips are left, so from lg the row goes. */}
      <div className={`border-b px-3.5 pt-2 pb-2.5 ${listing ? '' : 'lg:hidden'}`} style={{ borderColor: 'var(--line)' }}>
        {/* Below lg the device column is these three chips at the top of the shown pane (§2.1); from lg the bank's
            device column replaces them. */}
        <div className="mb-2 flex items-center gap-1.5 lg:hidden">
          {chipsOf(p.devices ?? PANE_DEVICES).map((d) => (
            <button key={d} type="button" aria-pressed={device === d} data-testid={tid(`dev-${d.slice(0, -1)}`)}
                    onClick={() => p.onNavigate(d)}
                    className="rounded-[7px] px-2 py-1 font-mono text-[12px] max-lg:min-h-11 max-lg:px-3 focus-visible:outline-2 focus-visible:outline-(--ring) lg:hidden"
                    style={device === d ? { background: 'var(--ink)', color: 'var(--surface)' } : { background: 'var(--track)', color: 'var(--muted)' }}>
              {d}
            </button>
          ))}
        </div>
        {listing && (
          <div className="flex flex-wrap items-center gap-x-3 gap-y-1">
            <input ref={filterRef} type="search" data-testid={tid('filter')} aria-label={`Filter the ${sideName} pane by name`}
                   placeholder="Filter names" value={view.filter} onChange={(e) => p.onFilter(e.target.value)}
                   onKeyDown={(e) => { if (e.key === 'Escape' && e.currentTarget.value !== '') { p.onFilter(''); e.preventDefault(); } }}
                   className="min-w-0 flex-1 rounded-[7px] border bg-transparent px-2 py-1 text-[13px] max-lg:min-h-11 placeholder:text-(--muted-2) focus-visible:outline-2 focus-visible:outline-(--ring)"
                   style={{ borderColor: 'var(--line)', color: 'var(--ink)' }} />
            {(holdsFiles(listing) || isNetVolume(listing)) && (
              <span className="flex shrink-0 items-center gap-1 text-[12px]" style={{ color: 'var(--muted)' }}>
                <span id={tid('show-info-label')}>Show .info</span>
                <Switch testId={tid('show-info')} checked={!view.hideInfo} onChange={(on) => p.onShowInfo(on)}
                        aria-label="Show .info files" />
                <span aria-hidden className="w-11" style={{ color: 'var(--ink)' }}>{view.hideInfo ? 'Hidden' : 'Shown'}</span>
              </span>
            )}
          </div>
        )}
        {listing && !listing.writable && listing.readOnlyReason && (
          <p data-testid={tid('readonly')} className="mt-1.5 text-[12px]" style={{ color: 'var(--warning-fg)' }}>
            {refusalWords('read_only', listing.readOnlyReason)}
          </p>
        )}
      </div>
      {/* The manager passes a strip only for a pane inside a disk -- also one whose image could not be read. */}
      {p.strip}
      {listing && p.addFiles}

      {p.error && (
        <p role="alert" data-testid={tid('error')} className="px-3.5 py-3 text-[13px]" style={{ color: 'var(--danger-fg)' }}>{p.error}</p>
      )}
      {/* A NET: listing on its way from the Amiga (spec 2026-10-30 §5): a quiet line, never an alert; the old rows stay
          under it, dimmed, and the other pane and navigation stay usable. */}
      {pending && !p.error && (
        <p role="status" data-testid="pane-pending" className="px-3.5 py-2 text-[13px]" style={{ color: 'var(--muted)' }}>{pending}</p>
      )}
      {(p.error || pending) && p.errorAction && <div className="px-3.5 pb-3">{p.errorAction}</div>}
      {p.loading && !listing && !pending && (
        <p data-testid={tid('loading')} className="px-3.5 py-3 text-[13px]" style={{ color: 'var(--muted)' }}>Loading…</p>
      )}
      {listing && (
        <div className="relative flex min-h-0 flex-1 flex-col">
        {/* The left edge goes up one level, as Directory Opus's does (backlog 2026-10-30); at a root it goes nowhere.
            The mouse's shortcut only: the Up one level row is the way for the keyboard and a screen reader, and below
            lg a finger at the edge is a scroll. */}
        <div aria-hidden="true" data-testid={tid('edge')} data-up={parent ? 'true' : 'false'}
             title={parent ? 'Up one level' : undefined} onClick={() => parent && p.onNavigate(parent.path)}
             className={`absolute inset-y-0 left-0 z-10 w-2 max-lg:hidden ${parent ? 'cursor-pointer hover:bg-(--track)' : ''}`} />
        <div className={`min-h-0 flex-1 lg:overflow-auto ${pending ? 'opacity-50' : ''}`} aria-busy={p.loading || undefined}>
          <table role="grid" aria-multiselectable="true" aria-label={`${side === 'left' ? 'Left' : 'Right'} pane files`}
                 className="w-full border-collapse text-[13px] max-lg:table-fixed">
            <thead>
              <tr style={{ background: 'var(--modal-foot)', color: 'var(--muted-2)' }}>
                <th className={`${cell} w-6 max-lg:w-11 max-lg:px-0`} style={cellStyle}>
                  {allState === null ? <span className="sr-only">Select</span> : (
                    <label className="max-lg:flex max-lg:min-h-12 max-lg:items-center max-lg:justify-center" onClick={(ev) => ev.stopPropagation()}>
                      {/* indeterminate is a DOM property, not an attribute: set from the ref callback on every render. */}
                      <input type="checkbox" data-testid={tid('pick-all')} aria-label="Select all in this pane"
                             checked={allState === 'all'} ref={(el) => { if (el) el.indeterminate = allState === 'some'; }}
                             onClick={(ev) => ev.stopPropagation()}
                             onChange={() => { p.onActivate(); p.onPickAll(allState !== 'all'); }}
                             className="h-3.5 w-3.5 align-middle max-lg:h-5 max-lg:w-5" style={{ accentColor: 'var(--accent-amber)' }} />
                    </label>
                  )}
                </th>
                {COLUMNS.filter((c) => !(romCols && c.key === 'protection')).flatMap((c) => {
                  const on = sort.key === c.key;
                  const romHeads = romCols && c.key === 'size' ? [
                    <th key="rom-ver" data-testid={tid('col-version')} style={cellStyle} className={`${cell} text-left text-[12px] font-medium max-lg:hidden`}>Version</th>,
                    <th key="rom-bus" data-testid={tid('col-bus')} style={cellStyle} className={`${cell} text-left text-[12px] font-medium max-lg:hidden`}>Bus</th>,
                  ] : [];
                  return [(
                    <th key={c.key} data-testid={tid(`sort-${c.key}`)} style={cellStyle}
                        aria-sort={on ? (sort.dir === 'asc' ? 'ascending' : 'descending') : 'none'}
                        className={`${cell} text-[12px] font-medium ${c.key === 'name' ? 'w-full' : 'max-lg:hidden'}`}>
                      <button type="button" onClick={() => p.onSort(c.key)}
                              className={`flex w-full items-center gap-1 rounded-[4px] ${c.right ? 'justify-end' : ''} ${c.key === 'name' ? 'max-lg:hidden' : ''} focus-visible:outline-2 focus-visible:outline-(--ring)`}>
                        {c.label}
                        {on && <span aria-hidden="true" className="text-[9px]">{sort.dir === 'asc' ? '▲' : '▼'}</span>}
                      </button>
                      {/* Below lg Name is the only column, so the order in force -- maybe Date or Size, remembered
                          from a desktop -- is said here, and a tap steps to the next one. */}
                      {c.key === 'name' && (
                        <button type="button" data-testid={tid('sort-phone')} onClick={() => p.onSetSort(phoneSortAfter(sort))}
                                aria-label={`Sorted by ${sort.key}, ${sort.dir === 'asc' ? 'ascending' : 'descending'}. Tap for the next order.`}
                                className="flex min-h-11 w-full items-center gap-1 rounded-[4px] focus-visible:outline-2 focus-visible:outline-(--ring) lg:hidden">
                          {COLUMNS.find((x) => x.key === sort.key)?.label ?? 'Name'}
                          <span aria-hidden="true" className="text-[9px]">{sort.dir === 'asc' ? '▲' : '▼'}</span>
                        </button>
                      )}
                    </th>
                  ), ...romHeads];
                })}
                {p.showComment && (
                  <th aria-sort="none" data-testid={tid('col-comment')} style={cellStyle}
                      className={`${cell} text-left text-[12px] font-medium max-lg:hidden`}>Comment</th>
                )}
              </tr>
            </thead>
            <tbody>
              {/* Up one level (spec 2026-11-02, Part 2b): outside `rows`, so selection, Select all, the counts, the
                  shift-range and the arrow keys' cursor, all indexes into `rows`, never meet it. The handler is the
                  row's, so the whole row is the mouse's and a finger's; the button is the keyboard's and a screen
                  reader's, its Enter a click (detail 0) that bubbles here. With no listing there is no row: the
                  crumbs from the path and the bank's Parent and Root walk up from there. */}
              {parent && (
                <tr key="up-row" data-testid={tid('up-row')} onClick={(ev) => goUp(ev, parent.path)}
                    className="cursor-pointer select-none hover:bg-[var(--surface-2)]">
                  <td className={`${cell} max-lg:p-0`} style={cellStyle} />
                  <td className={`${cell} max-lg:py-1.5`} style={cellStyle}>
                    <button type="button" className="flex w-full min-w-0 items-center gap-[7px] rounded-[4px] text-left max-lg:min-h-11 focus-visible:outline-2 focus-visible:outline-(--ring)"
                            style={{ color: 'var(--muted)' }}>
                      <span aria-hidden="true" className="shrink-0 rounded-[4px] px-[5px] py-px font-mono text-[10px] font-semibold"
                            style={{ background: 'var(--track)' }}>↑</span>
                      <span className="truncate">Up one level</span>
                    </button>
                  </td>
                  <td colSpan={span - 2} className={`${cell} max-lg:hidden`} style={cellStyle} />
                </tr>
              )}
              {/* A board whose volumes cannot be read (§5): one row saying why, above Queue, which still works. */}
              {/* At a board's root also why its volumes cannot be written to (phase 2, §4.2); a volume says it above. */}
              {(listing.net?.browse || (!listing.net?.volume && listing.net?.write)) && (
                <tr data-testid="net-browse-reason">
                  <td colSpan={span} className={`${cell} text-[13px] whitespace-normal`} style={{ ...cellStyle, color: 'var(--warning-fg)' }}>
                    {listing.net!.browse ?? listing.net!.write}
                  </td>
                </tr>
              )}
              {rows.map((e, i) => {
                const sel = selection.picked.has(i);
                const glyph = e.kind === 'disk' ? null : glyphOf(e);
                const grey = greyed || (e.kind === 'romboard' && e.marks.length > 0);
                // A ROM on its way (an add or a fetch the board has not reported yet): a row to read, nothing to pick.
                const standIn = !!e.romJob?.placeholder;
                return (
                  <tr key={e.path} data-testid="pane-row" data-name={e.name} data-kind={e.kind} aria-selected={sel}
                      data-greyed={grey || undefined} data-job={e.romJob?.state}
                      data-cursor={p.active && selection.cursor === i ? 'true' : undefined}
                      draggable={drags && e.kind !== 'collection' && !standIn}
                      onDragStart={(ev) => p.onDragStartRows(sel ? picked : [i], ev)}
                      onClick={(ev) => { if (!standIn) p.onRowClick(i, { shift: ev.shiftKey, toggle: ev.metaKey || ev.ctrlKey }); }}
                      onDoubleClick={() => { if (!standIn) p.onRowOpen(i, 'dblclick'); }}
                      className="cursor-default select-none hover:bg-[var(--surface-2)] data-[cursor=true]:outline data-[cursor=true]:outline-1 data-[cursor=true]:-outline-offset-1 data-[cursor=true]:outline-(--line-strong)"
                      style={{ ...(sel ? { background: 'var(--warning-bg)' } : {}), ...(grey ? { opacity: 0.55 } : {}) }}>
                    <td className={`${cell} max-lg:p-0`} style={cellStyle}>
                      {/* Below lg the whole cell is the checkbox's finger-sized target; its click is the checkbox's
                          alone, never the row's. */}
                      <label className="max-lg:flex max-lg:min-h-12 max-lg:items-center max-lg:justify-center" onClick={(ev) => ev.stopPropagation()}>
                        <input type="checkbox" checked={sel} aria-label={`Select ${e.name}`} disabled={standIn}
                               onClick={(ev) => ev.stopPropagation()}
                               onChange={() => p.onRowClick(i, { shift: false, toggle: true })}
                               className="h-3.5 w-3.5 align-middle max-lg:h-5 max-lg:w-5" style={{ accentColor: 'var(--accent-amber)' }} />
                      </label>
                    </td>
                    <td className={`${cell} max-lg:py-1.5`} style={cellStyle}>
                      <span className="flex min-w-0 items-center gap-[7px]">
                        {/* A board's image: its place in the Amiga's ROM menu (its 1-9 key), the order the pane keeps. */}
                        {e.rom?.menu !== undefined && !standIn && (
                          <span data-testid="pane-rom-menu" title="Place in the Amiga's ROM menu" className="w-5 shrink-0 text-right font-mono text-[11px]"
                                style={{ color: 'var(--muted-2)' }}>{e.rom.menu}</span>
                        )}
                        {glyph ? (
                          <>
                            <span aria-hidden className="shrink-0 rounded-[4px] px-[5px] py-px font-mono text-[10px] font-semibold"
                                  style={{ background: glyph.bg, color: glyph.fg }}>{glyph.label}</span>
                            <span className={`truncate ${e.kind === 'file' || e.kind === 'archive' || e.kind === 'rom' ? '' : 'font-semibold'}`} style={{ color: 'var(--ink)' }}>{e.name}</span>
                          </>
                        ) : <DiskRowName e={e} />}
                        {/* "New in vN": the Browse page's mark (file-tree.tsx), from the disk's History. */}
                        {e.addedIn !== undefined && (
                          <span data-testid={`pane-new-${e.name}`} title={`Added in version ${e.addedIn} — see History`}
                                className="shrink-0 rounded-full px-1.5 py-px text-[10px] font-semibold"
                                style={{ background: 'var(--success-bg)', color: 'var(--success-fg)' }}>new in v{e.addedIn}</span>
                        )}
                        {/* Below lg a long mark (a 200-byte "saved as" path) gives way rather than widening the page:
                            it shrinks to an ellipsis, its whole words in its title. */}
                        {/* A ROM row (rom boards): ★ the default, and what the board runs now. */}
                        {e.rom?.isDefault && (
                          <span data-testid="pane-rom-default" title="Default: boots at power-on" className="shrink-0" style={{ color: 'var(--accent-amber)' }}>
                            ★<span className="sr-only"> default</span>
                          </span>
                        )}
                        {e.rom?.running && (
                          <span data-testid="pane-rom-running" className="shrink-0 rounded-[4px] px-1.5 py-px text-[10px] font-semibold"
                                style={{ background: 'var(--ink)', color: 'var(--surface)' }}>running</span>
                        )}
                        {marksOf(e).map((m) => (
                          <span key={m} title={m} data-testid="pane-mark"
                                className="shrink-0 rounded-full border px-[7px] text-[11px] max-lg:min-w-0 max-lg:shrink max-lg:truncate"
                                style={{ background: 'var(--surface-2)', borderColor: 'var(--line)', color: 'var(--muted-2)' }}>{m}</span>
                        ))}
                        {/* A ROM job this tab started (job-rows.ts): how it goes, live; a failed one says why, to try again. */}
                        {e.romJob && (
                          <span data-testid="pane-rom-job" data-state={e.romJob.state} role="status" title={e.romJob.words}
                                className="shrink-0 rounded-full px-[7px] text-[11px] max-lg:min-w-0 max-lg:shrink max-lg:truncate"
                                style={e.romJob.state === 'failed' ? { background: 'var(--danger-bg)', color: 'var(--danger-fg)' }
                                  : e.romJob.state === 'booted' ? { background: 'var(--success-bg)', color: 'var(--success-fg)' }
                                  : { background: 'var(--warning-bg)', color: 'var(--warning-fg)' }}>{e.romJob.words}</span>
                        )}
                        {e.romJob?.state === 'failed' && (
                          <>
                            <button type="button" data-testid="pane-rom-retry" aria-label={`Try again: ${e.name}`}
                                    onClick={(ev) => { ev.stopPropagation(); p.onRomRetry?.(e.romJob!.id); }} onDoubleClick={(ev) => ev.stopPropagation()}
                                    className={rowAct} style={{ color: 'var(--accent-blue)' }}>Try again</button>
                            <button type="button" data-testid="pane-rom-dismiss" aria-label={`Dismiss: ${e.name}`}
                                    onClick={(ev) => { ev.stopPropagation(); p.onRomDismiss?.(e.romJob!.id); }} onDoubleClick={(ev) => ev.stopPropagation()}
                                    className={rowAct} style={{ color: 'var(--muted)' }}>Dismiss</button>
                          </>
                        )}
                        {/* An archive opens as a read-only folder (ruling 7): a double-click or Enter, and on a phone,
                            where a tap picks it, this. Its own click is never the row's. */}
                        {e.kind === 'archive' && (
                          <button type="button" data-testid={`pane-open-${e.name}`} aria-label={`Open ${e.name}`}
                                  onClick={(ev) => { ev.stopPropagation(); p.onRowOpen(i); }} onDoubleClick={(ev) => ev.stopPropagation()}
                                  className={rowAct} style={{ color: 'var(--accent-blue)' }}>Open</button>
                        )}
                        {/* A ROM: row whose machine is not set: which Amiga it is for (nothing reaches a board until then). */}
                        {(() => {
                          const c = romBusChoice(listing, e);
                          return c && <RomBusControl name={e.name} looksLike={c.looksLike} className={rowAct} onSet={(bus) => p.onSetRomBus?.(i, bus)} />;
                        })()}
                        {/* A ROM: row (rom boards): Boot once on each board of its bus that can restart into it now. */}
                        {bootOnceButtons(listing, e).map((b) => (
                          <button key={b.id} type="button" data-testid="pane-rom-boot" data-board={b.id} aria-label={`Boot ${e.name} once on ${b.name}`}
                                  title="The Amiga restarts into it now; the next reset boots the default again"
                                  onClick={(ev) => { ev.stopPropagation(); p.onBootOnce?.(i, b.id); }} onDoubleClick={(ev) => ev.stopPropagation()}
                                  className={rowAct} style={{ color: 'var(--accent-blue)' }}>Boot once on {b.name}</button>
                        ))}
                        {addable(e) && (
                          <button type="button" data-testid={`pane-addlib-${e.name}`} aria-label={`Add ${e.name} to the library`}
                                  onClick={(ev) => { ev.stopPropagation(); p.onAddToLibrary(i); }} onDoubleClick={(ev) => ev.stopPropagation()}
                                  className={rowAct} style={{ color: 'var(--accent-blue)' }}>Add to library</button>
                        )}
                      </span>
                      {subLine(e) && (
                        <span data-testid="pane-row-sub" className="block truncate font-mono text-[11px] lg:hidden" style={{ color: 'var(--muted)' }}>
                          {subLine(e)}
                        </span>
                      )}
                    </td>
                    <td className={`${cell} text-right font-mono text-[12px] max-lg:hidden`} style={{ ...cellStyle, color: 'var(--muted)' }}>
                      {e.kind === 'disk' ? diskRowWords(e).size ?? '—' : sized(e) ? paneSize(e.size!) : e.sizeText ?? '—'}
                    </td>
                    {romCols ? (
                      <>
                        <td data-testid="pane-rom-version" className={`${cell} font-mono text-[12px] max-lg:hidden`} style={{ ...cellStyle, color: 'var(--muted)' }}>
                          {e.rom ? romVer(e) : '—'}
                        </td>
                        <td data-testid="pane-rom-bus" className={`${cell} font-mono text-[12px] max-lg:hidden`} style={{ ...cellStyle, color: 'var(--muted)' }}>
                          {romBusWords(e)}
                        </td>
                      </>
                    ) : (
                    <td className={`${cell} font-mono text-[11px] font-semibold max-lg:hidden`} style={cellStyle}>
                      {e.protection ? <span className="flex gap-0.5"><ProtectionCells protection={e.protection} /></span>
                        : <span style={{ color: 'var(--muted-2)' }}>—</span>}
                    </td>
                    )}
                    <td className={`${cell} font-mono text-[12px] max-lg:hidden`} style={{ ...cellStyle, color: 'var(--muted)' }}>
                      {e.date ? e.date.slice(0, 10) : '—'}
                    </td>
                    {p.showComment && (
                      <td className={`${cell} max-w-[16rem] truncate text-[12px] max-lg:hidden`} style={{ ...cellStyle, color: 'var(--muted)' }}>
                        {e.comment ?? ''}
                      </td>
                    )}
                  </tr>
                );
              })}
              {/* Transfer stops a drawer's listing at DIR_CUT entries (§5): said as a last row nothing picks. */}
              {listing.net?.cut && (
                <tr data-testid="net-cut">
                  <td colSpan={span} className={`${cell} text-[12px] whitespace-normal`} style={{ ...cellStyle, color: 'var(--muted)' }}>
                    Only the first {DIR_CUT} entries are shown
                  </td>
                </tr>
              )}
            </tbody>
          </table>
          {rows.length === 0 && (
            <p data-testid={listing.entries.length > 0 ? tid('no-match') : undefined}
               className="px-3.5 py-6 text-center text-[13px]" style={{ color: 'var(--muted)' }}>
              {listing.entries.length === 0 ? 'Nothing here.'
                : onlyInfo ? 'Only .info files here — turn on Show .info to see them.'
                : `No names match “${view.filter.trim()}”.`}
            </p>
          )}
        </div>
        </div>
      )}

      <div data-testid={tid('foot')} className="mt-auto border-t px-3.5 py-[9px] text-[12px]"
           style={{ borderColor: 'var(--line)', color: 'var(--muted-2)' }}>
        {foot}
      </div>
    </section>
  );
}
