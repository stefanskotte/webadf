'use client';
import { useEffect, useId, useState } from 'react';
import { createPortal } from 'react-dom';
import { useRouter, useSearchParams } from 'next/navigation';
import { toast } from 'sonner';
import type { DeviceListItem } from '@/lib/queries';
import type { FirmwareState, ReleaseRef } from '@/lib/firmware-state';
import type { NextInfo } from '@/lib/next-disk';
import { MAX_UPDATE_BATCH, overBatchCap } from '@/lib/firmware-update-rules';
import type { RomOffer } from '@/lib/rom/fw-offer-rules';
import { offerProductOfDevice, productOfDevice } from '@/lib/firmware-product';
import { hasRom, isRomOnly } from '@/lib/device-kind';
import { DeviceCard } from './device-card';
import { DevicesEmpty } from './devices-empty';
import { FirmwareNotice } from './firmware-notice';
import { PairAnotherButton } from './pairing';

/**
 * The card list, plus the update selection that lives across it.
 *
 * A client component because the checkboxes and the confirm dialog need state
 * that spans every card — the page stays a server component and hands down
 * plain data. `selectableIds` is computed on the server with the SAME
 * refuseTarget the batch route rejects with, so the UI can never offer what
 * the server would refuse.
 */
export function DeviceList({
  devices, now, states, selectableIds, latest, romTarget = null, comboLatest = null, comboRevdLatest = null, romOfferById = {}, behind, security, nextById, sendLineById, transferById, uploadLineById, skipPassword = false,
}: {
  devices: DeviceListItem[];
  now: number;
  states: FirmwareState[];
  selectableIds: string[];
  /** The WiFiFloppy line's newest release: the floppy boards' target, the banner's and the update bar's. */
  latest: ReleaseRef | null;
  /**
   * A ROM board's target, only when it is a TEST build (a bench org's; the real releases arrive by themselves,
   * fw-offer-rules.ts). Such a card has its own "Update to"; a ROM board is never in the multi-select.
   */
  romTarget?: ReleaseRef | null;
  /**
   * The combined board line's newest release (firmware-product.ts 'combo'): a combined board's own "Update to". Like a
   * ROM board, never in the multi-select (the update bar names the floppy line's release).
   */
  comboLatest?: ReleaseRef | null;
  /** ... and rev D's (combo-revd): a combined board is offered its own board's image. */
  comboRevdLatest?: ReleaseRef | null;
  /** Each ROM board's automatic offer decision (fw-offer-rules.ts), for its firmware words. */
  romOfferById?: Record<string, RomOffer>;
  /** How many boards are behind `latest`, and whether a security release is pending (the banner's words). */
  behind: number;
  security: boolean;
  nextById: Record<string, NextInfo | null>;
  sendLineById: Record<string, string | null>;
  /** Whether Transfer runs on the Amiga, for each board that can take files (spec §7); absent for the others. */
  transferById: Record<string, { running: boolean }>;
  uploadLineById: Record<string, { text: string; href: boolean } | null>;
  /**
   * The signed-in user's "don't ask for my password" preference (Settings).
   * The dialog then still confirms -- never one stray click -- but asks no
   * password. The route reads the same preference itself; this only shapes
   * the dialog.
   */
  skipPassword?: boolean;
}) {
  const router = useRouter();
  // The header drive panel's gear links to /devices?settings=<id> (C8 spec §4.4, Ruling 12). Read here, on the client,
  // rather than as the page's searchParams prop: the prop would still hold <id> after the strip below, so a second
  // press on the same gear would change nothing (C8 plan ruling). The matching card opens its Board settings; any id
  // (known or not) leaves the URL -- the known one for its card's anchor, as the board-name link does.
  const arrival = useSearchParams().get('settings');
  useEffect(() => {
    if (arrival === null) return;
    const known = devices.some((d) => d.id === arrival);
    window.history.replaceState(null, '', known ? `/devices#device-${arrival}` : '/devices');
  }, [arrival, devices]);
  const [picked, setPicked] = useState<Set<string>>(new Set());
  const [open, setOpen] = useState(false);
  const [password, setPassword] = useState('');
  const [busy, setBusy] = useState(false);
  const [refusals, setRefusals] = useState<{ deviceId: string; name: string; reason: string }[]>([]);
  // The dialog was opened for ONE board (its card's "Update to <version>", or the banner's "Update <name>"): no update
  // bar, and closing the dialog drops the pick rather than leaving a selection behind.
  const [single, setSingle] = useState(false);

  const selectable = new Set(selectableIds);
  /** The release a board's own "Update to" asks for: its line's (firmware-product.ts). */
  const targetOf = (d: DeviceListItem): ReleaseRef | null => {
    const p = offerProductOfDevice(d.kind, d.board);   // a combined board that hasn't said its board: none
    if (p === null) return null;
    return p === 'rom' ? romTarget : p === 'combo' ? comboLatest : p === 'combo-revd' ? comboRevdLatest : latest;
  };
  // Intersected with `selectable`, not just with `devices`. LiveRefresh calls
  // router.refresh() while an update is in flight -- that is the point of
  // putting the update into the fingerprint -- so a ticked board can stop
  // being selectable (it reports the target version, or starts applying)
  // and its checkbox disappears while its id is still in `picked`. Submitting
  // it would 409 the whole ALL-OR-NOTHING batch on a device the operator can
  // no longer see or untick.
  const chosen = devices.filter((d) => picked.has(d.id) && selectable.has(d.id));
  // The dialog's release: one board's own line's; a multi-select is floppy boards only (below), so the floppy's.
  const target = single && chosen.length === 1 ? targetOf(chosen[0]) : latest;
  // Counted on `chosen`, the list that is actually sent, not on `picked`.
  const untick = overBatchCap(chosen.length);
  const titleId = useId();

  function close() {
    setOpen(false);
    setRefusals([]);
    setPassword('');
    if (single) { setPicked(new Set()); setSingle(false); }
  }

  /** One board's update: the same password-confirmed dialog, for that board alone. */
  function updateOne(id: string) {
    setPicked(new Set([id]));
    setSingle(true);
    setOpen(true);
  }

  // Escape closes, as on every other dialog here (delete-user-dialog.tsx) --
  // except while the request is in flight. Closing then would hide the
  // outcome of a password-gated action that flashes hardware: the toast
  // still fires, but the refusal list it may come back with has nowhere to
  // render, and the operator is left guessing whether it went.
  useEffect(() => {
    if (!open || busy) return;
    const onKey = (e: KeyboardEvent) => {
      if (e.key !== 'Escape') return;
      setOpen(false);
      setRefusals([]);
      setPassword('');
      if (single) { setPicked(new Set()); setSingle(false); }
    };
    window.addEventListener('keydown', onKey);
    return () => window.removeEventListener('keydown', onKey);
  }, [open, busy, single]);

  /**
   * Stand an update down. No password: this is not the privileged direction.
   *
   * It exists because without it there is NO way out of a stuck update from
   * the app -- a board that reports 'failed', or one that goes offline after
   * being told, keeps its request forever and its card keeps showing it.
   * The endpoint shipped with no caller; this is the caller.
   */
  async function cancel(id: string) {
    try {
      const res = await fetch('/api/devices/firmware-update', {
        method: 'DELETE',
        headers: { 'content-type': 'application/json' },
        body: JSON.stringify({ deviceIds: [id] }),
      });
      if (res.redirected || !res.ok) {
        toast.error('Could not cancel the update.');
        return;
      }
      // Precise about what this did: a board that already flashed keeps the
      // firmware. Cancelling clears intent, not flash.
      toast.success('Update cancelled. A board that already applied it keeps it.');
      router.refresh();
    } catch {
      toast.error('Could not reach the server. Nothing was changed.');
    }
  }

  function toggle(id: string) {
    setPicked((prev) => {
      const next = new Set(prev);
      if (next.has(id)) next.delete(id); else next.add(id);
      return next;
    });
  }

  async function confirm() {
    if (!target || chosen.length === 0 || untick > 0 || busy || (!skipPassword && password.length === 0)) return;
    setBusy(true);
    setRefusals([]);
    try {
      const res = await fetch('/api/devices/firmware-update', {
        method: 'POST',
        headers: { 'content-type': 'application/json' },
        body: JSON.stringify({
          deviceIds: chosen.map((d) => d.id), version: target.version,
          ...(skipPassword ? {} : { password }),
        }),
      });
      // An expired session makes requireOrg() redirect; fetch FOLLOWS the
      // 307 (preserving the POST) to /sign-in, which answers 200 text/html.
      // Every status check below would miss it and the operator would be
      // told three boards were updated when nothing was written and no
      // password was ever checked. Detected before anything else.
      if (res.redirected || !res.headers.get('content-type')?.includes('application/json')) {
        toast.error('Your session expired. Sign in again and retry.');
        return;
      }
      if (res.status === 429) {
        const { retryAfterMs } = await res.json();
        const mins = Math.ceil((retryAfterMs ?? 0) / 60000);
        toast.error(`Too many wrong passwords. Try again in ${mins} minute${mins === 1 ? '' : 's'}.`);
        return;
      }
      if (res.status === 401) { toast.error('That password was not right.'); return; }
      // The preference was turned back off (another tab) since this page
      // loaded: the route wants the password again. Refresh, so the dialog
      // grows its password field.
      if (res.status === 400 && skipPassword) {
        toast.error('Your password is needed again: the setting was changed.');
        router.refresh();
        return;
      }
      if (res.status === 409) { setRefusals((await res.json()).refusals ?? []); return; }
      // The update bar keeps a selection inside the cap, so a 400 from this
      // page is a batch that grew past it under a live refresh, or a version
      // string the schema refused. Said as what it is rather than the generic
      // line below, which gives the operator nothing to change.
      if (res.status === 400) {
        toast.error('The server refused this request as malformed.', {
          description: `At most ${MAX_UPDATE_BATCH} boards per update. Nothing was changed.`,
        });
        return;
      }
      if (!res.ok) { toast.error('Could not request the update.'); return; }
      toast.success(`Update requested for ${chosen.length} device${chosen.length === 1 ? '' : 's'}.`);
      close();
      setPicked(new Set());
      setSingle(false);
      router.refresh();
    } catch {
      // Without this, a dropped connection or a non-JSON body left the dialog
      // looking exactly as it does before the first click -- on a
      // password-gated action that flashes hardware, where the operator's
      // only recourse is to press it again and hope.
      toast.error('Could not reach the server. Nothing was changed.');
    } finally {
      setBusy(false);
    }
  }

  // Ticking boards for one update is offered only when two or more can be updated (2026-11-12); each such card has its
  // own "Update to <version>" either way.
  // Floppy boards only: a ROM board's or a combined board's target is another line's release.
  const onFloppyLine = (d: DeviceListItem) => productOfDevice(d.kind) === 'floppy';
  const multiIds = devices.filter((d) => onFloppyLine(d) && selectable.has(d.id));
  const multi = multiIds.length >= 2;

  return (
    <>
      {latest && behind > 0 && (
        // No action in the banner (operator 2026-11-12): the card's own "Update to <version>" is the one button; the
        // banner keeps the release and its notes.
        <FirmwareNotice behind={behind} total={devices.filter(onFloppyLine).length} latest={latest} security={security} />
      )}
      {latest && picked.size > 0 && !single && (
        <div className="flex flex-wrap items-center gap-3 rounded-2xl p-4" data-testid="update-bar"
             style={{ background: 'var(--surface)', boxShadow: '0 0 0 1px var(--line)' }}>
          <span className="text-[13px]" style={{ color: 'var(--ink)' }}>
            {picked.size} selected · Update to{' '}
            {/* The FULL version, never the semver: two releases can share one. */}
            <strong className="break-all font-mono">{latest.version}</strong>
          </span>
          {/* The route's own cap, stated before the password rather than
              discovered after it as a bare 400. Plain text, and only when it
              bites: under the cap it is noise on every update. */}
          {untick > 0 && (
            <span className="basis-full text-[12.5px] sm:basis-auto" data-testid="update-cap"
                  style={{ color: 'var(--amber-text)' }}>
              At most {MAX_UPDATE_BATCH} boards per update — untick {untick}.
            </span>
          )}
          {/* `chosen` can empty out under a live refresh while `picked` still
              has ids -- a ticked board that reports the target version stops
              being selectable. Disabled rather than hidden, so the bar does
              not shift under the cursor mid-click. */}
          <button type="button" data-testid="update-start" onClick={() => setOpen(true)}
                  disabled={chosen.length === 0 || untick > 0}
                  className="h-[38px] rounded-[10px] px-4 text-[14px] font-semibold disabled:opacity-50"
                  style={{ background: 'var(--ink)', color: 'var(--surface)' }}>
            Update
          </button>
          <button type="button" onClick={() => setPicked(new Set())}
                  className="text-[13px]" style={{ color: 'var(--muted)' }}>
            Clear
          </button>
        </div>
      )}

      {devices.length === 0 ? (
        <DevicesEmpty />
      ) : (
        /*
          One board: the card and the "Add another drive" aside side by side from lg (spec §1). Two or more: one
          column of full-width cards and no aside (Ruling 1). `items-stretch` so the aside is as tall as the card.
        */
        <div className={devices.length === 1
          ? 'grid grid-cols-1 items-stretch gap-6 lg:grid-cols-[minmax(0,1fr)_360px]'
          : 'grid grid-cols-1 gap-6'}>
          {devices.map((d, i) => (
            <DeviceCard
              key={d.id} device={d} now={now} firmware={states[i]}
              // One Amiga, two boards (amiga-link.ts): a ROM-only board links to a floppy-only board. A combined board
              // is both already: never linked, and never offered as a ROM board's floppy.
              floppies={isRomOnly(d.kind) ? devices.filter((x) => !hasRom(x.kind)).map((x) => ({ id: x.id, name: x.name })) : undefined}
              selection={multi && onFloppyLine(d) && selectable.has(d.id)
                ? { selected: picked.has(d.id) && !single, onToggle: toggle }
                : undefined}
              onUpdate={targetOf(d) && selectable.has(d.id) ? updateOne : undefined}
              updateTarget={targetOf(d)}
              romOffer={romOfferById[d.id] ?? null}
              onCancelUpdate={d.desiredFirmwareVersion ? cancel : undefined}
              next={nextById[d.id] ?? null}
              sendLine={sendLineById[d.id] ?? null}
              transfer={transferById[d.id] ?? null}
              uploadLine={uploadLineById[d.id] ?? null}
              openSettings={arrival === d.id}
            />
          ))}
          {devices.length === 1 && <PairAnotherCard />}
        </div>
      )}

      {/*
        PORTALLED, as DeleteDiskDialog and the history panel's restore dialog
        are: nothing here sets backdrop-filter today, but a card or wrapper
        that did would become the containing block for `fixed inset-0` and
        wedge the overlay inside it. `open` is only ever set from a click, so
        document is always there by the time this renders.

        A <form>, so Enter in the password field submits -- the keyboard path
        a password prompt is expected to have. confirm() re-checks every
        condition the Update button's `disabled` does, since a form submit
        does not consult that attribute on its own.
      */}
      {open && target && createPortal((
        <div className="fixed inset-0 z-50 flex items-center justify-center p-4"
             style={{ background: 'var(--scrim)' }}>
          <form role="dialog" aria-modal="true" aria-labelledby={titleId} data-testid="update-dialog"
                onSubmit={(e) => { e.preventDefault(); void confirm(); }}
                className="glass-card wf-modal flex max-h-full w-full max-w-lg flex-col gap-3 overflow-y-auto p-6">
            <h2 id={titleId} className="text-[22px] font-bold" style={{ color: 'var(--ink)', fontFamily: 'var(--font-display)' }}>
              Update {chosen.length} device{chosen.length === 1 ? '' : 's'}
            </h2>
            <ul className="flex flex-col gap-1 text-[12px]" style={{ color: 'var(--muted)' }}>
              {chosen.map((d) => (
                <li key={d.id} className="break-all font-mono">
                  {d.name} · {d.firmwareVersion ?? 'version unknown'} → {target.version}
                </li>
              ))}
            </ul>
            {target.security && (
              <span className="text-[12px] font-semibold uppercase tracking-wide"
                    style={{ color: 'var(--amber-text)' }}>Security release</span>
            )}
            {target.notes && (
              <p className="text-[13px]" style={{ color: 'var(--ink)' }}>{target.notes}</p>
            )}
            {/* Said plainly here rather than discovered afterwards. */}
            <p className="text-[12px]" style={{ color: 'var(--muted)' }}>
              A board holding a disk will wait until it is ejected before applying this.
            </p>
            {skipPassword ? (
              <p className="text-[12px]" style={{ color: 'var(--muted)' }} data-testid="update-no-password">
                Your settings let this go ahead without your password.
              </p>
            ) : (
            <label className="flex flex-col gap-1 text-[12px]" style={{ color: 'var(--muted)' }}>
              Confirm with your password
              {/* autoFocus: the password is the one thing this dialog needs
                  typed, so the caret starts there. */}
              <input type="password" data-testid="update-password" value={password}
                     autoFocus autoComplete="current-password"
                     onChange={(e) => setPassword(e.target.value)}
                     className="rounded-lg px-3 py-2 text-[13px]"
                     style={{ background: 'var(--input-bg)', color: 'var(--ink)' }} />
            </label>
            )}
            {refusals.length > 0 && (
              <ul className="flex flex-col gap-1 text-[12px]" style={{ color: 'var(--amber-text)' }}>
                {/* Keyed by deviceId: device names have no unique constraint
                    and are freely editable, so two boards called "Amiga" in
                    one refused batch would collide. */}
                {refusals.map((r) => (
                  <li key={r.deviceId}>{r.name}: {r.reason.replace(/_/g, ' ')}</li>
                ))}
              </ul>
            )}
            <div className="flex justify-end gap-2">
              <button type="button" onClick={close} disabled={busy} className="h-[38px] px-3 text-[14px] disabled:opacity-50"
                      style={{ color: 'var(--muted)' }}>Cancel</button>
              {/* With no password to type, the caret starts on Update instead. */}
              <button type="submit" data-testid="update-confirm" autoFocus={skipPassword}
                      disabled={busy || (!skipPassword && password.length === 0)}
                      className="h-[38px] rounded-[10px] px-4 text-[14px] font-semibold disabled:opacity-50"
                      style={{ background: 'var(--ink)', color: 'var(--surface)' }}>
                {busy ? 'Requesting…' : 'Update'}
              </button>
            </div>
          </form>
        </div>
      ), document.body)}
    </>
  );
}

/** The "Add another drive" aside (spec §1.4): a dashed card whose button opens the header's pairing form. */
function PairAnotherCard() {
  return (
    <aside aria-label="Pair another drive" data-testid="pair-another-card"
           className="flex flex-col items-center justify-center gap-3.5 rounded-[20px] p-7 text-center"
           style={{ border: '1.5px dashed var(--line-strong)' }}>
      <svg width="120" height="52" viewBox="0 0 120 52" fill="none" aria-hidden="true">
        <rect x="1" y="1" width="118" height="50" rx="8" stroke="#C4B9A2" strokeWidth="1.5" strokeDasharray="5 4" />
        <rect x="22" y="30" width="76" height="8" rx="3" style={{ fill: 'var(--line-strong)' }} />
      </svg>
      <h2 className="text-[22px] font-bold" style={{ color: 'var(--ink)', fontFamily: 'var(--font-display)' }}>
        Add another drive
      </h2>
      <p className="max-w-[260px] text-[14px]" style={{ color: 'var(--muted)' }}>
        Pair another WifiFloppy to switch between drives from the header.
      </p>
      <PairAnotherButton />
    </aside>
  );
}
