'use client';

import { Link } from '@/components/shell/link';
import { useCallback } from 'react';
import { createPortal } from 'react-dom';
import { DragOverlay, useDndContext, useDraggable, useDroppable } from '@dnd-kit/core';
import { SortableContext, rectSortingStrategy, useSortable, type SortingStrategy } from '@dnd-kit/sortable';
import { CSS } from '@dnd-kit/utilities';
import type { FobContext } from '@/components/nfc/fob-button';
import { DriveRing, type DriveContext } from './card-mount-button';
import { fromQuery } from '@/lib/trail';
import { useTrailView } from './use-trail-view';
import { Cover, titleByline } from './cover';
import { kindTag } from '@/lib/library-look';
import {
  EmptyLibrary, HoldsLabel, TitleControls, TitleName, dragStyle, driveState, pendingHideStyle, titleLabel,
} from './title-controls';
import type { GameListItem } from '@/lib/queries';
import { useCollectionsContext, type CollectionsDragData, type GameDragData, type PendingHide } from '@/components/collections/collection-provider';
import { useLibrarySelection } from './selection-provider';
import { SelectBox } from './select-box';

export function GameGrid({ games, fob = null, drives = null }: {
  games: GameListItem[];
  /** The fob button's boards and multi-disk lists; null (no reader in the org) draws no button. */
  fob?: FobContext;
  /** Boards, what each holds, and sets' disks; null (no board in the org) draws no mount control or ring. */
  drives?: DriveContext;
}) {
  const { gameIds, filteredCollectionId, previewGameId, armedGameId, pendingHide: hidden } = useCollectionsContext();

  if (games.length === 0) {
    return <EmptyLibrary testId="game-grid" variant={filteredCollectionId ? 'collection' : 'library'} />;
  }

  // Filtered view: the grid is a reorderable list backed by the collection's
  // membership order, which lives as `gameIds` on the shared context
  // (collection-provider.tsx) so a drag reorders it optimistically ahead of
  // the server round-trip. Unfiltered: render `games` exactly as fetched --
  // that ordering (recently-added first) is untouched by this task, and
  // gameIds is not consulted at all, per the "renders exactly as it does
  // today" requirement when no collection is selected.
  let ordered = games;
  if (filteredCollectionId) {
    const byId = new Map(games.map((g) => [g.id, g] as const));
    ordered = gameIds.map((id) => byId.get(id)).filter((g): g is GameListItem => g !== undefined);
  }

  const grid = (
    // Five across is ~60px per card at 390px, which is smaller than the
    // cover art is legible at. Two, then three, then today's five.
    // The gutter shrinks with it: mx-7 spends 56 of 390px on nothing.
    <div className="mx-4 grid grid-cols-2 gap-4 sm:mx-7 sm:grid-cols-3 md:grid-cols-5 md:gap-5" data-testid="game-grid">
      {ordered.map((g) => {
        // Only the card actually named by pendingHide hides -- every
        // other card, including the drop's TARGET, renders exactly as today.
        const pendingHide = hidden?.sourceId === g.id ? hidden : null;
        return filteredCollectionId
          ? <SortableCard key={g.id} game={g} collectionId={filteredCollectionId} fob={fob} drives={drives} armed={armedGameId === g.id} pendingHide={pendingHide} />
          : <DraggableCard key={g.id} game={g} fob={fob} drives={drives} pendingHide={pendingHide} />;
      })}
    </div>
  );

  // Cards are draggable everywhere (dropping one onto a rail collection
  // works from anywhere), but only wrapped in a SortableContext -- and only
  // sortable among themselves -- while filtered: there is no single ordered
  // list to reorder in the unfiltered views. There each card is a plain drop
  // target instead (DraggableCard), and a card dropped on it asks to make
  // the two one disk set (collection-provider.tsx's onDragEnd, Case 2).
  //
  // The reorder preview shows only once the pointer has RESTED in a card's
  // EDGE (src/lib/set-folder.ts); otherwise every card stands in its own
  // slot. So the card whose centre the pointer is in stays under it while it
  // arms, and the "Add to disk set" hint is drawn where the pointer is -- and
  // a pointer merely passing through an edge on its way to the centre does
  // not send the card sliding off. dnd-kit measures drop targets without
  // transforms, so the zones never move with the preview either way.
  if (!filteredCollectionId) return <>{grid}<CardDragOverlay games={games} drives={drives} /></>;
  return (
    <SortableContext items={gameIds} strategy={previewGameId ? rectSortingStrategy : stillStrategy}>
      {grid}
      <CardDragOverlay games={games} drives={drives} />
    </SortableContext>
  );
}

/**
 * The card that follows the pointer, on <body> so no scroll box cuts it off (the table's rows do the same).
 *
 * It is shrunk and faded, and that is functional rather than decorative: a card is about as wide as the collections
 * rail, so a full-size one covers the very rows the person is aiming at. It takes no pointer events, so the wheel
 * still scrolls the list under it. No drop animation: a title dropped on a collection must not fly back to its slot
 * (collection-provider.tsx's pendingHide). Rendered only mid-drag, so never on the server.
 */
function CardDragOverlay({ games, drives }: { games: GameListItem[]; drives: DriveContext }) {
  const { active } = useDndContext();
  const data = active?.data.current as CollectionsDragData | undefined;
  const g = data?.type === 'game' ? games.find((x) => x.id === data.id) : undefined;
  if (!g) return null;
  return createPortal(
    <DragOverlay dropAnimation={null} style={{ pointerEvents: 'none' }}>
      <div data-testid="card-drag-overlay" aria-hidden="true" className="glass-card h-full overflow-hidden"
           style={{ transform: 'scale(0.55)', opacity: 0.6 }}>
        <Cover game={g} holds={drives?.holds[g.id]} />
        <div className="flex min-w-0 flex-col gap-0.5 px-3.5 pt-3">
          <span className="truncate text-[14px] font-semibold">{g.title}</span>
          <span className="truncate text-[13px]" style={{ color: 'var(--muted-2)' }}>{titleByline(g)}</span>
        </div>
      </div>
    </DragOverlay>,
    document.body,
  );
}

/**
 * The card's own box: the flat surface card, padding 0 (the art box carries its 8 px margin). Hover deepens the
 * shadow and the border only -- no lift (Ruling 8), so the box the drag specs measure never moves; the art inside
 * moves instead (cover.tsx).
 */
const CARD_CLASS = 'glass-card group relative flex flex-col p-0 transition-[box-shadow,border-color] duration-200 '
  + 'hover:border-[var(--line-strong)] hover:shadow-[0_18px_36px_-16px_rgb(36_33_27/0.35)]';

/** No sibling moves: the sortable preview unless the pointer rests in a card's edge. */
const stillStrategy: SortingStrategy = () => null;

function CardBody({ game: g, collectionId, fob, drives, selecting = false }: {
  game: GameListItem; collectionId?: string; fob: FobContext; drives: DriveContext; selecting?: boolean;
}) {
  const trailView = useTrailView();
  const tag = g.kind ? kindTag(g.kind) : null;
  return (
    <>
      <Cover game={g} holds={drives?.holds[g.id]} />
      {/* The ring and the pill say it visually; this says it to a screen reader. */}
      <HoldsLabel game={g} drives={drives} />
      <div className="flex min-w-0 flex-col gap-0.5 px-3.5 pb-1 pt-3">
        <TitleName game={g} className="truncate text-[14px] font-semibold" plain={selecting} />
        {/* One line tall even when empty, so footers line up across a row. */}
        <span className="min-h-[1lh] truncate text-[13px]" style={{ color: 'var(--muted-2)' }}>{titleByline(g)}</span>
      </div>
      <div className="mt-auto flex min-w-0 flex-wrap items-center gap-x-1.5 gap-y-1 pb-2.5 pl-3.5 pr-2 pt-1.5">
        {/* The row wraps rather than truncating: on a 2-column phone card the pill and the count were cut to "De…" and
            "1 di…" (C9 shots). Now the count and the ⋯ move to a second line whole; the ⋯ never leaves the card. The
            pill truncates only if it alone is wider than the card. */}
        {tag && (
          <span data-testid="grid-kind" className="max-w-full truncate rounded-full px-2 py-0.5 text-[12px] font-medium"
                style={{ background: tag.bg, color: tag.fg }}>
            {g.kind}
          </span>
        )}
        <span data-testid="grid-disks" className="whitespace-nowrap font-mono text-[12px]" style={{ color: 'var(--muted-2)' }}>
          {g.diskCount === 1 ? '1 disk' : `${g.diskCount} disks`}
        </span>
        {/* ml-auto, not a flex-1 spacer: a spacer stays on the first line when the row wraps, leaving the ⋯ at the
            left of the second. */}
        <span className="ml-auto flex">
        {/* Inside the card's <a href>, like the rename field, and safe the same way: the ⋯ trigger stops every
            pointer event before it reaches the anchor or dnd-kit's drag listeners, and so does its portalled menu. */}
        <TitleControls game={g} collectionId={collectionId} fob={fob} drives={drives} view={trailView} selecting={selecting} />
        </span>
      </div>
    </>
  );
}

/**
 * What a card shows while another card is held over it in the unfiltered
 * views, or while the pointer has rested in its centre long enough to arm it
 * inside a collection: an
 * outline and the words for what a drop will offer. Nothing at rest -- the
 * state only exists mid-drag.
 */
function SetDropHint() {
  return (
    <div
      data-testid="set-drop-target"
      className="pointer-events-none absolute inset-0 z-10 flex items-center justify-center rounded-[inherit] border-2"
      style={{ borderColor: 'var(--primary-action)', background: 'rgb(36 33 27 / 0.35)' }}
    >
      <span className="rounded-full px-3 py-1 text-[12px] font-semibold text-white"
            style={{ background: 'var(--primary-action)' }}>
        Add to disk set
      </span>
    </div>
  );
}

/**
 * A card while selecting (multi-select spec §1.2, §1.4, Rulings 3, 7): a <label> wrapping its box, so a click
 * anywhere on it ticks the title and never navigates; drag is off (the caller's hook is disabled). The box sits on a
 * surface disc in the cover's top-left corner; a ticked card is outlined.
 */
function SelectableCard({ ref, game: g, collectionId, fob, drives, pendingHide }: {
  ref: (el: HTMLElement | null) => void;
  game: GameListItem; collectionId?: string; fob: FobContext; drives: DriveContext; pendingHide: PendingHide | null;
}) {
  const checked = useLibrarySelection().selected.has(g.id);
  return (
    <label
      ref={ref}
      data-testid="game-card"
      data-game-id={g.id}
      data-selected={checked ? 'true' : 'false'}
      data-drive={driveState(drives, g.id)}
      aria-hidden={pendingHide ? true : undefined}
      className={`${CARD_CLASS} cursor-pointer select-none ${checked ? 'outline-2 outline-(--primary-action)' : ''}`}
      style={pendingHideStyle(pendingHide)}
    >
      <span className="absolute left-3 top-3 z-10 grid size-[30px] place-items-center rounded-full bg-(--surface)">
        <SelectBox game={g} />
      </span>
      <CardBody game={g} collectionId={collectionId} fob={fob} drives={drives} selecting />
      <DriveRing holds={drives?.holds[g.id]} />
    </label>
  );
}

/**
 * Unfiltered views ("All titles", "Uncategorized"): draggable onto a rail
 * collection, and a drop target for another card (make a disk set) -- not
 * sortable against siblings.
 */
function DraggableCard({ game: g, fob, drives, pendingHide }: {
  game: GameListItem; fob: FobContext; drives: DriveContext; pendingHide: PendingHide | null;
}) {
  const trailView = useTrailView();
  const { selecting } = useLibrarySelection();
  // `role` is pulled OUT of dnd-kit's attributes and thrown away: it is
  // "button", and this card is an <a href> that really does navigate. Spread
  // whole, it would have a screen reader announce every game in the library
  // as a button, and the 8px activation constraint exists precisely so the
  // link half keeps working. The rest of the attributes (tabIndex,
  // aria-roledescription, aria-describedby) are kept.
  const data = { type: 'game', id: g.id, title: g.title, diskCount: g.diskCount } satisfies GameDragData;
  const { attributes: dragAttributes, listeners, setNodeRef: setDragRef, transform, isDragging } = useDraggable({ id: g.id, data, disabled: selecting });
  // The same id as the draggable, as useSortable does: dnd-kit keeps the two
  // registries apart. Droppable rects are measured without transforms, so
  // the dragged card's own drop area stays where the card started, and
  // onDragEnd ignores a card dropped back on itself.
  const { setNodeRef: setDropRef, isOver, active } = useDroppable({ id: g.id, data, disabled: selecting });
  // Stable, so React does not detach and re-attach the node on every render
  // of a drag (an inline ref callback is a new function each time).
  const setNodeRef = useCallback((el: HTMLElement | null) => { setDragRef(el); setDropRef(el); }, [setDragRef, setDropRef]);
  if (selecting) return <SelectableCard ref={setNodeRef} game={g} fob={fob} drives={drives} pendingHide={pendingHide} />;
  const attributes = { ...dragAttributes, role: undefined };
  const style = { ...dragStyle(CSS.Translate.toString(transform), isDragging), ...pendingHideStyle(pendingHide) };
  const hinting = isOver && active !== null && active.id !== g.id
    && (active.data.current as { type?: string } | undefined)?.type === 'game';

  return (
    <Link
      ref={setNodeRef}
      href={`/games/${g.id}${fromQuery(null, trailView)}`}
      aria-label={titleLabel(g)}   // the title, not the card's every line and button (final review M5)
      data-testid="game-card"
      data-game-id={g.id}
      data-drive={driveState(drives, g.id)}
      aria-hidden={pendingHide ? true : undefined}
      // An <a href> is natively draggable, so pressing one and moving started
      // the BROWSER's own link drag alongside dnd-kit's -- and dropping a
      // link onto the page makes Chrome navigate to it, which took a person
      // filing a game straight out of the library. The other half of that
      // failure (the click the browser fires at the end of a drag) is fixed
      // in collection-provider.tsx, which is the only place it CAN be fixed.
      draggable={false}
      className={CARD_CLASS}
      style={style}
      {...attributes}
      {...listeners}
    >
      <CardBody game={g} fob={fob} drives={drives} />
      <DriveRing holds={drives?.holds[g.id]} />
      {hinting && <SetDropHint />}
    </Link>
  );
}

/**
 * Filtered-to-a-collection view: sortable against siblings (reorders the
 * collection), plus a remove control. `armed`: the pointer has rested in this
 * card's centre long enough that a drop makes a disk set (src/lib/set-folder.ts).
 */
function SortableCard({ game: g, collectionId, fob, drives, armed, pendingHide }: {
  game: GameListItem; collectionId: string; fob: FobContext; drives: DriveContext; armed: boolean; pendingHide: PendingHide | null;
}) {
  const trailView = useTrailView();
  const { selecting } = useLibrarySelection();
  // See DraggableCard on why `role` is discarded rather than spread.
  const { attributes: dragAttributes, listeners, setNodeRef, transform, transition, isDragging } = useSortable({
    id: g.id,
    data: { type: 'game', id: g.id, title: g.title, diskCount: g.diskCount } satisfies GameDragData,
    disabled: selecting,
  });
  const attributes = { ...dragAttributes, role: undefined };
  // The same 200 ms glide for every card, the target included. A card slid
  // aside by a preview can no longer be entered through its centre while the
  // preview shows (its whole slot is edge until the pointer leaves), so the
  // instant snap that once covered that case is not needed, and a jump
  // amid gliding neighbours read as a glitch.
  //
  // pendingHideStyle spreads LAST: while a set-drop dialog is open (or
  // fading back) for this card, its own opacity/visibility and transition
  // replace the reorder glide above -- there is no reorder to glide through
  // on a card-on-card drop, and this card must not visibly move at all.
  const style = { ...dragStyle(CSS.Translate.toString(transform), isDragging), transition, ...pendingHideStyle(pendingHide) };
  if (selecting) {
    return <SelectableCard ref={setNodeRef} game={g} collectionId={collectionId} fob={fob} drives={drives} pendingHide={pendingHide} />;
  }

  return (
    <Link
      ref={setNodeRef}
      // Carries the collection you are standing in, so the title's breadcrumb
      // can lead back HERE rather than to the unfiltered library. It cannot
      // be derived on the far side: a game is in many collections and
      // collection_games is many-to-many.
      href={`/games/${g.id}${fromQuery(collectionId, trailView)}`}
      aria-label={titleLabel(g)}   // the title, not the card's every line and button (final review M5)
      data-testid="game-card"
      data-game-id={g.id}
      data-drive={driveState(drives, g.id)}
      aria-hidden={pendingHide ? true : undefined}
      // See DraggableCard on why an anchor must opt out of native dragging.
      draggable={false}
      className={CARD_CLASS}
      style={style}
      {...attributes}
      {...listeners}
    >
      <CardBody game={g} collectionId={collectionId} fob={fob} drives={drives} />
      <DriveRing holds={drives?.holds[g.id]} />
      {armed && <SetDropHint />}
    </Link>
  );
}
