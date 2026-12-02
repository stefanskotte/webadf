'use client';

import { AmigaLinkSetting } from './amiga-link-setting';
import { useEffect, useState, useTransition } from 'react';
import { useRouter } from 'next/navigation';
import { toast } from 'sonner';
import { ArrowDown, ArrowUp, GripVertical, MoreHorizontal, Plus } from 'lucide-react';
import type { DeviceListItem } from '@/lib/queries';
import { RomArt, type RomArtLed } from './rom-art';
import type { RomImage, RomState } from '@/lib/rom/state';
import type { RomJobView, RomRow } from '@/lib/rom/types';
import { draftFrom, isDirty, makeDefault, moveTo, reconcile, type ArrangeDraft } from '@/lib/rom/arrange';
import {
  activeJobs, bootDone, describeDraft, freeWords, jobDoing, jobImage, jobProblem, libraryRomOf, ONCE_TAG, pickerEmptyWords, pickerRoms, PICKER_UNSET_WORDS,
  restartOffer, romBoardStatus, romImageName, romVersion,
} from '@/lib/rom/card-look';
import { DropdownMenu, DropdownMenuContent, DropdownMenuItem, DropdownMenuTrigger } from '@/components/ui/dropdown-menu';
import { MENU_ITEM } from '@/components/ui/menu-item-look';
import { Modal } from '@/components/ui/modal';
import { BOX_BTN, BOX_BTN_STYLE } from './box-button';
import { requestRomJob, saveRomMenu } from './rom-board-actions';
import { JOB_WORDS } from '@/lib/rom/job-words';
import {
  ADAPTERS_UPDATED_WORDS, UPDATE_ADAPTERS_TITLE, UPDATE_ADAPTERS_WORDS, adapterFirmwareLines, adapterFwUpdatable, adapterJobNews,
  type AdapterFwTone,
} from '@/lib/rom/fw-look';
import { hasFloppy } from '@/lib/device-kind';
import { HelpTip } from '@/components/help/help-tip';
import {
  DEFAULT_MENU, MENU_KEY_MAX, MENU_NAME_MAX, MENU_NOTE_MAX, boardKeys, isDefaultImage, keyLabel, menuKey, menuName, type RomMenuItem,
} from '@/lib/rom/menu-config';

/** While a job is on its way the card reads the page again this often (the page's own cadence otherwise). */
const JOB_POLL_MS = 3_000;

const key = (r: { crc: string; size: number }) => `${r.crc}-${r.size}`;
const MENU_STYLE = {
  background: 'var(--surface)', color: 'var(--ink)', border: '1px solid var(--line)', boxShadow: '0 20px 40px -12px rgb(36 33 27 / 0.3)',
} as const;
const MENU_BOX = 'w-[248px] max-w-[calc(100vw-2rem)] rounded-xl p-1.5 ring-0';
const filesHref = (deviceId: string) => `/files?left=ROM:&right=${encodeURIComponent(`WIFIROM:/${deviceId}`)}&active=right`;

/**
 * The ROM board's picture in the card's left column (wifirom#16): the adapter(s) in the Kickstart socket (rom-art.tsx),
 * the sticker naming the running image's version, the LED the board's state.
 */
export function RomChipTile({ device, now }: { device: DeviceListItem; now: number }) {
  const st = device.romState;
  const status = romBoardStatus(device.lastSeenAt, st, now);
  const led: RomArtLed = status.ok ? 'online' : status.reason === 'amiga_off' ? 'amiga_off' : status.reason === 'offline' ? 'offline'
    : status.reason === 'no_report' ? 'amiga_off' : 'offline';
  const run = st && st.running >= 0 ? st.images[st.running] : undefined;
  const version = run && run.ver !== null ? (run.rev !== null ? `${run.ver}.${run.rev}` : String(run.ver)) : null;
  return (
    <div className="flex w-full min-w-0 shrink-0 flex-col md:w-[340px]">
      <div className="flex w-full flex-col items-center rounded-[16px] px-[18px] pb-[18px] pt-[22px]" style={{ background: 'var(--ground)' }}
           data-testid={`rom-tile-${device.id}`}>
        <RomArt name={device.name} led={led} bus={st?.bus === 32 ? 32 : 16} version={version} />
      </div>
    </div>
  );
}

/**
 * The adapters' firmware on the ROM card's facts (wifirom OTA, Task 5): each adapter's version and update state, in the
 * main board's words (fw-look.ts), and "Update adapters now" while one is due or staged. It asks first (the user's rule:
 * never under a running Amiga without asking): the board switches the adapter at once, so the Amiga loses its ROM for a
 * moment and needs a reset. Otherwise a staged adapter switches by itself at the Amiga's next power-on.
 */
export function RomAdapterFirmware({ device, now }: { device: DeviceListItem; now: number }) {
  const router = useRouter();
  const [, startRefresh] = useTransition();
  const [asking, setAsking] = useState(false);
  const [sending, setSending] = useState(false);
  const st = device.romState;
  if (!st) return null;
  const lines = adapterFirmwareLines(st);
  if (lines.length === 0) return null;
  const status = romBoardStatus(device.lastSeenAt, st, now);
  const news = adapterJobNews(device.romJobs, now);
  const offer = status.ok && news !== 'running' && adapterFwUpdatable(st);
  const tone = (t: AdapterFwTone) => (t === 'warn' ? 'var(--amber-text)' : t === 'ok' ? 'var(--muted)' : t === 'busy' ? 'var(--ink)' : 'var(--muted)');
  async function go() {
    setSending(true);
    const job = await requestRomJob(device.id, 'fwadapter', {}, 'The adapters were not updated');
    setSending(false);
    setAsking(false);
    if (job) {
      toast.success('Updating the adapters', { description: 'Reset the Amiga once they are done.' });
      startRefresh(() => router.refresh());
    }
  }
  return (
    <div className="col-span-2 min-w-0" data-testid={`rom-adapter-fw-${device.id}`}>
      <dt className="flex items-center gap-1.5 text-[12px]" style={{ color: 'var(--muted-2)' }}>
        {/* A combined board (rev D) rescues its adapters over SWD: its line "rescuing over SWD… NN%" is explained there. */}
        Adapter firmware{device.kind === 'combo' && <HelpTip topic="combo-board" />}
      </dt>
      <dd className="flex min-w-0 flex-col items-start gap-1.5 text-[13px]">
        <ul className="flex flex-col gap-0.5">
          {lines.map((l) => (
            <li key={l.label} className="[overflow-wrap:anywhere]" data-testid={`rom-adapter-fw-line-${device.id}`}>
              <span style={{ color: 'var(--ink)' }}>{l.label} {l.version ?? 'version unknown'}</span>
              {l.words && <span style={{ color: tone(l.tone) }}>{` · ${l.words}`}</span>}
            </li>
          ))}
        </ul>
        {news === 'running' && <span style={{ color: 'var(--ink)' }} data-testid={`rom-adapter-fw-running-${device.id}`}>Updating the adapters…</span>}
        {news === 'done' && <span style={{ color: 'var(--ink)' }} data-testid={`rom-adapter-fw-done-${device.id}`}>{ADAPTERS_UPDATED_WORDS}</span>}
        {offer && (
          <button type="button" onClick={() => setAsking(true)} data-testid={`rom-adapter-fw-update-${device.id}`}
                  className="flex min-h-[34px] items-center rounded-[10px] px-3 text-[13px] font-semibold max-sm:min-h-11"
                  style={{ background: 'var(--ink)', color: 'var(--surface)' }}>
            Update adapters now
          </button>
        )}
      </dd>
      <Modal open={asking} onOpenChange={(o) => { if (!o) setAsking(false); }} width={440} dismissible={!sending}
             testId="rom-adapter-fw-dialog" closeTestId="rom-adapter-fw-close" title={UPDATE_ADAPTERS_TITLE}
             subtitle={UPDATE_ADAPTERS_WORDS}
             footer={(
               <>
                 <span className="flex-1" />
                 <button type="button" className={BOX_BTN} style={BOX_BTN_STYLE} disabled={sending} onClick={() => setAsking(false)}>Cancel</button>
                 <button type="button" data-testid="rom-adapter-fw-confirm" disabled={sending} onClick={() => { void go(); }}
                         className="min-h-[38px] rounded-[10px] px-4 text-[13px] font-semibold disabled:opacity-50"
                         style={{ background: 'var(--ink)', color: 'var(--surface)' }}>Update now</button>
               </>
             )}>
        <p className="px-6 py-4 text-[13px]" style={{ color: 'var(--muted)' }}>
          Otherwise each adapter switches to its new firmware by itself the next time the Amiga is switched on.
        </p>
      </Modal>
    </div>
  );
}

/**
 * The ROM board card's body (spec "Devices: the ROM board card", layout A): the board's ROMs in menu order with ★ for
 * the default and a `running` tag, each row's ⋯ menu (Restart into it now, Make default, Move to top, Download, Remove
 * from board), Arrange mode (drag handles) with the blue bar that saves the order and default as one `arrange` job, +
 * Add from ROM: (this board's bus only; each ROM with Add and, on a 16-bit board, Boot once: a once image, tagged
 * "once · gone at next reset"), the restart offer after an add, and a failed or expired job with Try again. Simple by default:
 * reordering only shows in Arrange mode; ★ and Move to top from the ⋯ menu wait in the same bar. Nothing is queued
 * for a board that is offline, has not reported yet (no red strip, just the waiting line) or whose Amiga is off: the list greys and every job control is off.
 */
export function RomBoardCard({ device, now, floppies = [] }: { device: DeviceListItem; now: number; floppies?: { id: string; name: string }[] }) {
  const st = device.romState;
  const status = romBoardStatus(device.lastSeenAt, st, now);
  // A combined board's card already says it is offline (the floppy's strip above): no second red strip for that.
  const offlineSaid = !status.ok && status.reason === 'offline' && hasFloppy(device.kind);
  return (
    <div className="mx-3 mb-3 flex flex-col gap-3" data-testid={`rom-card-${device.id}`}>
      {!status.ok && status.reason !== 'no_report' && !offlineSaid && (
        <div className="rounded-[14px] px-4 py-3" style={{ background: 'var(--danger-bg)' }} data-testid={`rom-offline-${device.id}`}>
          <p className="text-[14px] font-semibold" style={{ color: 'var(--ink)' }}>{status.words}</p>
          <p className="text-[13px]" style={{ color: 'var(--muted)' }}>
            {status.reason === 'offline'
              ? 'Nothing can be changed on the board until it is back online. Check its power and Wi-Fi.'
              : status.reason === 'adapter_error'
                ? 'The Amiga is on but an adapter answers wrongly: old adapter firmware, or a 32-bit pair that does not match. Update the adapters to change its ROMs.'
                : 'The board is on but its adapters do not answer. Switch the Amiga on to change its ROMs.'}
            {st ? ' The list below is what it last reported.' : ''}
          </p>
        </div>
      )}
      {st ? <RomList device={device} st={st} online={status.ok} now={now} /> : (
        <p className="rounded-[14px] border px-4 py-3 text-[13px]" style={{ borderColor: 'var(--line)', color: 'var(--muted)' }}
           data-testid={`rom-waiting-${device.id}`}>
          Waiting for the board to report its ROMs.
        </p>
      )}
      {floppies.length > 0 && (
        <AmigaLinkSetting deviceId={device.id} sameAmigaAs={device.sameAmigaAs} linkPrefer={device.linkPrefer} floppies={floppies} />
      )}
    </div>
  );
}

function RomList({ device, st, online, now }: { device: DeviceListItem; st: RomState; online: boolean; now: number }) {
  const id = device.id;
  const router = useRouter();
  const [, startRefresh] = useTransition();
  const refresh = () => startRefresh(() => router.refresh());
  const library = device.romLibrary;
  const jobs = device.romJobs;
  const [draftState, setDraft] = useState<ArrangeDraft | null>(null);
  const [arranging, setArranging] = useState(false);
  const [asking, setAsking] = useState(false);
  const [dragFrom, setDragFrom] = useState<number | null>(null);
  const [dismissed, setDismissed] = useState<Set<string>>(new Set());
  const [removing, setRemoving] = useState<RomImage | null>(null);
  const [naming, setNaming] = useState<RomImage | null>(null);
  const [nameDraft, setNameDraft] = useState({ name: '', note: '' });
  const [keying, setKeying] = useState<RomImage | null>(null);
  const [keyDraft, setKeyDraft] = useState(0);

  // The draft holds while the board still reports what it was made from; otherwise it is dropped (reconcile).
  const draft = draftState && reconcile(draftState, st) ? draftState : null;
  // ...and cleared once dropped, so a later report that matches its base again cannot bring it back. Set during render
  // (React's "adjust state when a prop changes"), not in an effect: the cleared value is in place before this render
  // commits, and react-hooks/set-state-in-effect refuses the effect form.
  if (draftState && !draft) setDraft(null);
  const dirty = draft !== null && isDirty(draft, st);
  const base = () => draft ?? draftFrom(st);

  const active = activeJobs(jobs, now);
  const waiting = active.length > 0;
  // Read the page again every few seconds while a job is on its way (the page's live refresh does the rest).
  useEffect(() => {
    if (!waiting) return;
    const t = setInterval(() => startRefresh(() => router.refresh()), JOB_POLL_MS);
    return () => clearInterval(t);
  }, [waiting, router]);

  const doing = new Map<string, string>();
  const onBoard = new Set(st.images.map(key));
  for (const j of active) {
    const im = jobImage(j, library);
    if (im && j.kind !== 'add') doing.set(key(im), jobDoing(j, library, st.jobWait));
  }
  // A row of its own for an add, and for a Boot once of a ROM the board does not hold yet (it arrives as a once image).
  const adding = active.filter((j) => {
    if (j.kind === 'add') return true;
    const im = j.kind === 'boot' ? jobImage(j, library) : null;
    return j.kind === 'boot' && !(im && onBoard.has(key(im)));
  });
  const saving = active.some((j) => j.kind === 'arrange');
  const offer = restartOffer(jobs, st, library, now);
  const problem = jobProblem(jobs, library, now);
  const booted = bootDone(jobs, library, now);
  const picker = pickerRoms(st, library);
  const off = !online || asking;

  // The rows in the order shown: the draft's while there is one, else the board's.
  const byKey = new Map(st.images.map((im, i) => [key(im), { im, i }] as const));
  const rows = (draft ? draft.order : st.images).map((r) => byKey.get(key(r))!).filter(Boolean);
  const defaultKey = draft ? (draft.default ? key(draft.default) : null) : st.images[st.default] ? key(st.images[st.default]) : null;
  const runningKey = st.images[st.running] ? key(st.images[st.running]) : null;

  async function job(kind: Parameters<typeof requestRomJob>[1], args: unknown, done?: string): Promise<RomJobView | null> {
    setAsking(true);
    try {
      const j = await requestRomJob(id, kind, args);
      if (j) { if (done) toast.success(done); refresh(); }
      return j;
    } finally {
      setAsking(false);
    }
  }

  const name = (im: RomImage) => romImageName(im, library);
  // The boot menu's per-ROM settings (Board settings holds the title, countdown and start-up trigger).
  const menuCfg = device.romMenu ?? DEFAULT_MENU;
  const itemOf = (im: RomImage): RomMenuItem => menuCfg.items[menuKey(im)] ?? {};
  async function saveItem(im: RomImage, patch: RomMenuItem, done: string) {
    setAsking(true);
    try {
      // Only this ROM's item: the board settings are not sent (the server keeps what is stored; Board settings owns them).
      if (await saveRomMenu(id, {}, { [menuKey(im)]: { ...itemOf(im), ...patch } })) { toast.success(done); refresh(); return true; }
      return false;
    } finally {
      setAsking(false);
    }
  }
  // Start-up keys as the Amiga gets them (the first in board order keeps a key two ROMs share: boardKeys).
  const keys = boardKeys(st, menuCfg);
  const keyOf = (im: RomImage) => keys.get(menuKey(im)) ?? 0;
  /** The keys other ROMs on this board hold: key -> that ROM's name (taken, so not offered). */
  const takenKeys = (im: RomImage) => new Map(st.images.filter((o) => menuKey(o) !== menuKey(im) && keyOf(o))
    .map((o) => [keyOf(o), name(o)] as const));
  function startKeying(im: RomImage) {
    setKeyDraft(keyOf(im));
    setKeying(im);
  }
  function startNaming(im: RomImage) {
    const it = itemOf(im);
    setNameDraft({ name: it.name ?? '', note: it.note ?? '' });
    setNaming(im);
  }
  const restart = (im: RomImage) => job('restart', { crc: im.crc, size: im.size }, `Restarting the Amiga into ${name(im)}`);
  async function save() {
    if (!draft) return;
    if (await job('arrange', { order: draft.order, default: draft.default }, 'Saving to the adapter')) setArranging(false);
  }
  function download(im: RomImage) {
    const lib = libraryRomOf(im, library);
    if (lib) {
      // The file itself (Content-Disposition: attachment): the page stays.
      const a = document.createElement('a');
      a.href = `/api/files/download?path=${encodeURIComponent(`ROM:/${lib.id}`)}`;
      a.click();
      return;
    }
    void job('fetch', { crc: im.crc, size: im.size }, `Copying ${name(im)} to ROM: — download it from there once it arrives`);
  }
  function remove(im: RomImage) {
    // A ROM that is only on the board would be gone: asked first, with Copy to ROM: offered.
    if (!libraryRomOf(im, library)) { setRemoving(im); return; }
    void job('remove', { crc: im.crc, size: im.size }, `Removing ${name(im)} from the board`);
  }
  function drop(to: number) {
    if (dragFrom === null) return;
    setDraft(moveTo(base(), dragFrom, to));
    setDragFrom(null);
  }

  const cell = 'border-t px-2 py-2';
  const cellStyle = { borderColor: 'var(--hairline)' } as const;
  const is32 = st.bus === 32;

  return (
    <div className="flex flex-col gap-3">
      <div className="rounded-[14px] border" style={{ borderColor: 'var(--line)', opacity: online ? 1 : 0.6 }}>
        <div className="flex items-center gap-2 px-3 pt-2.5">
          <span className="text-[14px] font-semibold" style={{ color: 'var(--ink)' }}>ROMs on the board</span>
          <span className="flex-1" />
          {st.images.length > 1 && (
            <button type="button" data-testid={`rom-arrange-${id}`} aria-pressed={arranging} disabled={!online}
                    onClick={() => setArranging((a) => !a)}
                    className="flex h-8 items-center rounded-[9px] border px-2.5 text-[13px] font-medium disabled:opacity-50 max-sm:min-h-11"
                    style={arranging ? { background: 'var(--ink)', color: 'var(--surface)', borderColor: 'var(--ink)' } : BOX_BTN_STYLE}>
              {arranging ? 'Done arranging' : 'Arrange'}
            </button>
          )}
          <DropdownMenu>
            <DropdownMenuTrigger data-testid={`rom-board-menu-${id}`} aria-label="More for this board"
                                 className="flex size-8 items-center justify-center rounded-[9px] hover:bg-[var(--track)] max-sm:size-11"
                                 style={{ color: 'var(--ink)' }}>
              <MoreHorizontal size={16} aria-hidden />
            </DropdownMenuTrigger>
            <DropdownMenuContent align="end" className={MENU_BOX} style={MENU_STYLE}>
              {!is32 && (
                <DropdownMenuItem className={MENU_ITEM} disabled={off} data-testid={`rom-open-menu-${id}`}
                                  onClick={() => void job('restart', { menu: true }, 'Opening the boot menu on the Amiga')}>
                  Show boot menu
                </DropdownMenuItem>
              )}
              <DropdownMenuItem className={MENU_ITEM} onClick={() => router.push(filesHref(id))}>Open in Files</DropdownMenuItem>
            </DropdownMenuContent>
          </DropdownMenu>
        </div>
        <table className="mt-1 w-full border-collapse text-[13px]">
          <thead>
            <tr className="text-left text-[11px]" style={{ color: 'var(--muted-2)' }}>
              {arranging && <th className="w-7 px-2 font-medium"><span className="sr-only">Move</span></th>}
              <th className="w-6 px-2 font-medium">#</th>
              <th className="px-2 font-medium">ROM</th>
              <th className="px-2 font-medium max-sm:hidden">Version</th>
              <th className="px-2"><span className="sr-only">State</span></th>
              <th className="w-10 px-2"><span className="sr-only">Actions</span></th>
            </tr>
          </thead>
          <tbody>
            {rows.map(({ im }, i) => {
              const k = key(im);
              const running = k === runningKey;
              const isDefault = k === defaultKey;
              const lib = libraryRomOf(im, library);
              return (
                <tr key={k} data-testid="rom-row" data-crc={im.crc} data-running={running || undefined} data-default={isDefault || undefined}
                    draggable={arranging}
                    // Firefox starts a drag only when it carries data.
                    onDragStart={(e) => { e.dataTransfer.setData('text/plain', ''); setDragFrom(i); }}
                    onDragOver={(e) => { if (arranging) e.preventDefault(); }} onDrop={(e) => { e.preventDefault(); drop(i); }}
                    style={running ? { background: 'var(--surface-2)' } : undefined}>
                  {arranging && (
                    <td className={`${cell} whitespace-nowrap`} style={cellStyle}>
                      <span className="flex items-center gap-0.5" style={{ color: 'var(--muted-2)' }}>
                        <GripVertical size={14} aria-hidden className="cursor-grab max-sm:hidden" />
                        <button type="button" aria-label={`Move ${name(im)} up`} disabled={i === 0}
                                onClick={() => setDraft(moveTo(base(), i, i - 1))}
                                className="rounded p-0.5 disabled:opacity-30 max-sm:min-h-11 max-sm:px-1.5"><ArrowUp size={13} aria-hidden /></button>
                        <button type="button" aria-label={`Move ${name(im)} down`} disabled={i === rows.length - 1}
                                onClick={() => setDraft(moveTo(base(), i, i + 1))}
                                className="rounded p-0.5 disabled:opacity-30 max-sm:min-h-11 max-sm:px-1.5"><ArrowDown size={13} aria-hidden /></button>
                      </span>
                    </td>
                  )}
                  <td className={cell} style={{ ...cellStyle, color: 'var(--muted-2)' }}>{i + 1}</td>
                  <td className={cell} style={{ ...cellStyle, color: 'var(--ink)' }}>
                    <span className="font-medium" style={{ overflowWrap: 'anywhere' }}>{name(im)}</span>
                    {isDefault && <span className="ml-1.5" style={{ color: 'var(--accent-amber)' }} title="Default: boots at power-on">★<span className="sr-only"> default</span></span>}
                    {!lib && <span className="ml-1.5 text-[11px]" style={{ color: 'var(--muted-2)' }}>not in ROM:</span>}
                    {im.once && (
                      <span className="ml-1.5 text-[11px]" style={{ color: 'var(--muted-2)' }} data-testid="rom-row-once"
                            title="Booted once from ROM: — the next reset or power-on boots the default and removes it">{ONCE_TAG}</span>
                    )}
                    {keyOf(im) > 0 && (
                      <span className="ml-1.5 rounded-[4px] border px-1 py-px font-mono text-[10px]" style={{ color: 'var(--muted)', borderColor: 'var(--line)' }}
                            data-testid="rom-row-key" title={`Hold ${keyLabel(keyOf(im))} at power-on or reset to boot it once`}>{keyLabel(keyOf(im))}</span>
                    )}
                    {itemOf(im).hidden && !isDefaultImage(st, im) && (
                      <span className="ml-1.5 text-[11px]" style={{ color: 'var(--muted-2)' }} data-testid="rom-row-hidden">hidden in menu</span>
                    )}
                    {(itemOf(im).name || itemOf(im).note) && (
                      <span className="block text-[11px]" style={{ color: 'var(--muted)' }} data-testid="rom-row-menu-name">
                        Menu name: {[itemOf(im).name, itemOf(im).note].filter(Boolean).join(' · ')}
                      </span>
                    )}
                    <span className="block text-[11px] sm:hidden" style={{ color: 'var(--muted)' }}>{romVersion(im)}</span>
                  </td>
                  <td className={`${cell} font-mono text-[12px] max-sm:hidden`} style={{ ...cellStyle, color: 'var(--muted)' }}>{romVersion(im)}</td>
                  <td className={`${cell} whitespace-nowrap`} style={cellStyle}>
                    {doing.has(k) ? (
                      <span className="text-[12px]" style={{ color: 'var(--muted)' }} data-testid="rom-row-doing">{doing.get(k)}</span>
                    ) : running ? (
                      <span className="rounded-[4px] px-1.5 py-px text-[10px] font-semibold" style={{ background: 'var(--ink)', color: 'var(--surface)' }}>running</span>
                    ) : null}
                  </td>
                  <td className={`${cell} text-right`} style={cellStyle}>
                    <DropdownMenu>
                      <DropdownMenuTrigger data-testid="rom-row-menu" aria-label={`More for ${name(im)}`}
                                           className="inline-flex size-8 items-center justify-center rounded-[8px] hover:bg-[var(--track)] max-sm:size-11"
                                           style={{ color: 'var(--ink)' }}>
                        <MoreHorizontal size={16} aria-hidden />
                      </DropdownMenuTrigger>
                      <DropdownMenuContent align="end" className={MENU_BOX} style={MENU_STYLE}>
                        {!is32 && !running && (
                          <DropdownMenuItem className={`${MENU_ITEM} h-auto flex-col items-start gap-0 py-1.5 sm:h-auto`} disabled={off}
                                            data-testid="rom-restart" onClick={() => void restart(im)}>
                            <span className="font-semibold">Restart into it now</span>
                            <span className="text-[11.5px]" style={{ color: 'var(--muted)' }}>the Amiga restarts at once</span>
                          </DropdownMenuItem>
                        )}
                        <DropdownMenuItem className={`${MENU_ITEM} h-auto flex-col items-start gap-0 py-1.5 sm:h-auto`} disabled={off || isDefault}
                                          data-testid="rom-make-default" onClick={() => setDraft(makeDefault(base(), i))}>
                          <span>★ Make default</span>
                          <span className="text-[11.5px]" style={{ color: 'var(--muted)' }}>boots from the next reset or power-on</span>
                        </DropdownMenuItem>
                        <DropdownMenuItem className={MENU_ITEM} disabled={off || i === 0} data-testid="rom-move-top"
                                          onClick={() => setDraft(moveTo(base(), i, 0))}>Move to top</DropdownMenuItem>
                        <DropdownMenuItem className={MENU_ITEM} disabled={off} data-testid="rom-menu-name"
                                          onClick={() => startNaming(im)}>Name on the Amiga…</DropdownMenuItem>
                        <DropdownMenuItem className={MENU_ITEM} disabled={off} data-testid="rom-menu-key"
                                          onClick={() => startKeying(im)}>Start-up key…</DropdownMenuItem>
                        <DropdownMenuItem className={`${MENU_ITEM} h-auto flex-col items-start gap-0 py-1.5 sm:h-auto`}
                                          disabled={off || isDefaultImage(st, im)} data-testid="rom-menu-hide"
                                          onClick={() => void saveItem(im, { hidden: !itemOf(im).hidden },
                                            itemOf(im).hidden ? `${name(im)} is shown in the Amiga's menu` : `${name(im)} is hidden from the Amiga's menu`)}>
                          <span>{itemOf(im).hidden ? "Show in the Amiga's menu" : "Hide from the Amiga's menu"}</span>
                          {isDefaultImage(st, im) && (
                            <span className="text-[11.5px]" style={{ color: 'var(--muted)' }}>the default always shows: it boots when nothing is chosen</span>
                          )}
                        </DropdownMenuItem>
                        <DropdownMenuItem className={MENU_ITEM} disabled={!lib && off} data-testid="rom-download"
                                          onClick={() => download(im)}>{lib ? 'Download' : 'Copy to ROM:'}</DropdownMenuItem>
                        <DropdownMenuItem className={MENU_ITEM} variant="destructive" disabled={off || running} data-testid="rom-remove"
                                          title={running ? 'It is running now; restart into another ROM first' : undefined}
                                          onClick={() => remove(im)}>Remove from board</DropdownMenuItem>
                      </DropdownMenuContent>
                    </DropdownMenu>
                  </td>
                </tr>
              );
            })}
            {adding.map((j) => (
              <tr key={j.id} data-testid="rom-row-adding">
                {arranging && <td className={cell} style={cellStyle} />}
                <td className={cell} style={{ ...cellStyle, color: 'var(--muted-2)' }}>·</td>
                <td colSpan={4} className={cell} style={{ ...cellStyle, color: 'var(--muted)' }}>{jobDoing(j, library, st.jobWait)}</td>
              </tr>
            ))}
            {rows.length === 0 && adding.length === 0 && (
              <tr><td colSpan={arranging ? 6 : 5} className={`${cell} text-center`} style={{ ...cellStyle, color: 'var(--muted)' }}>
                No ROMs on the board yet.
              </td></tr>
            )}
          </tbody>
        </table>
      </div>

      {dirty && draft && (
        <div className="flex flex-wrap items-center gap-x-3 gap-y-2 rounded-[12px] border px-3.5 py-2.5 text-[13px]"
             style={{ background: 'var(--dir-bg)', borderColor: 'var(--to-amiga-bg)', color: 'var(--ink)' }}
             data-testid={`rom-pending-${id}`}>
          <span className="min-w-0 flex-1">{saving ? 'Saving to adapter…' : describeDraft(draft, st, library)}</span>
          <button type="button" data-testid={`rom-save-${id}`} disabled={off || saving} onClick={() => void save()}
                  className="min-h-[34px] rounded-[10px] px-3.5 text-[13px] font-semibold disabled:opacity-50 max-sm:min-h-11"
                  style={{ background: 'var(--ink)', color: 'var(--surface)' }}>
            Save to adapter
          </button>
          <button type="button" data-testid={`rom-undo-${id}`} disabled={saving} onClick={() => setDraft(null)}
                  className={BOX_BTN} style={BOX_BTN_STYLE}>Undo</button>
        </div>
      )}

      {offer && !dismissed.has(offer.job.id) && (
        <div className="flex flex-wrap items-center gap-x-3 gap-y-2 rounded-[12px] px-3.5 py-2.5 text-[13px]"
             style={{ background: 'var(--warning-bg)', color: 'var(--warning-fg)' }} data-testid={`rom-restart-offer-${id}`}>
          <span className="min-w-0 flex-1"><strong>{offer.name}</strong> is on the board. Restart the Amiga into it?</span>
          <button type="button" disabled={off} onClick={() => { setDismissed((s) => new Set(s).add(offer.job.id)); void restart(offer.image); }}
                  className="min-h-[34px] rounded-[10px] px-3.5 text-[13px] font-semibold disabled:opacity-50 max-sm:min-h-11"
                  style={{ background: 'var(--ink)', color: 'var(--surface)' }}>Restart now</button>
          <button type="button" onClick={() => setDismissed((s) => new Set(s).add(offer.job.id))} className={BOX_BTN} style={BOX_BTN_STYLE}>
            Later
          </button>
        </div>
      )}

      {booted && !dismissed.has(booted.job.id) && (
        <div className="flex flex-wrap items-center gap-x-3 gap-y-2 rounded-[12px] px-3.5 py-2.5 text-[13px]"
             style={{ background: 'var(--success-bg)', color: 'var(--success-fg)' }} data-testid={`rom-booted-${id}`}>
          <span className="min-w-0 flex-1">{booted.words} · the next reset boots the default again</span>
          <button type="button" onClick={() => setDismissed((s) => new Set(s).add(booted.job.id))}
                  className="text-[13px] underline" style={{ color: 'var(--muted)' }}>Dismiss</button>
        </div>
      )}

      {problem && !dismissed.has(problem.job.id) && (
        <div className="flex flex-wrap items-center gap-x-3 gap-y-2 rounded-[12px] px-3.5 py-2.5 text-[13px]"
             style={{ background: 'var(--danger-bg)', color: 'var(--ink)' }} data-testid={`rom-problem-${id}`}>
          <span className="min-w-0 flex-1">{problem.words}</span>
          <button type="button" data-testid={`rom-try-again-${id}`} disabled={off}
                  onClick={() => {
                    setDismissed((s) => new Set(s).add(problem.job.id));
                    // The menu is sent from what is saved now (never the old job's args).
                    if (problem.job.kind === 'menu') void resendMenu();
                    else void job(problem.job.kind, problem.job.args);
                  }}
                  className={BOX_BTN} style={BOX_BTN_STYLE}>Try again</button>
          <button type="button" onClick={() => setDismissed((s) => new Set(s).add(problem.job.id))}
                  className="text-[13px] underline" style={{ color: 'var(--muted)' }}>Dismiss</button>
        </div>
      )}

      <div className="flex flex-wrap items-center gap-x-3 gap-y-1.5">
        <DropdownMenu>
          <DropdownMenuTrigger data-testid={`rom-add-${id}`} disabled={off} className={BOX_BTN} style={BOX_BTN_STYLE}>
            <Plus size={14} aria-hidden />Add from ROM:
          </DropdownMenuTrigger>
          <DropdownMenuContent align="start" className="w-[420px] max-w-[calc(100vw-2rem)] rounded-xl p-1.5 ring-0" style={MENU_STYLE}>
            {/* Only ROMs for this board's bus. Each: Add (not when the board holds it) and, on a 16-bit board, Boot once. */}
            {picker.filter((x) => !x.unset).map(({ rom, onBoard: has, fits, bootFits: bootRoom }) => (
              <div key={rom.id} className="flex items-center gap-1 py-0.5 pl-2.5" data-testid="rom-pick">
                {/* Library names are often dump file names: up to two lines, the whole name on hover. */}
                <span className="min-w-0 flex-1 text-[13px] leading-snug [overflow-wrap:anywhere] line-clamp-2" title={rom.name}
                      style={{ color: 'var(--ink)' }}>{rom.name}</span>
                {has ? (
                  <span className="shrink-0 px-1 text-[11px]" style={{ color: 'var(--muted-2)' }}>on the board</span>
                ) : (
                  <DropdownMenuItem className={`${MENU_ITEM} shrink-0`} disabled={!fits} data-testid="rom-add-pick"
                                    title={fits ? undefined : JOB_WORDS.no_room}
                                    onClick={() => void addRom(rom)}>{fits ? 'Add' : 'no room'}</DropdownMenuItem>
                )}
                {!is32 && (
                  <DropdownMenuItem className={`${MENU_ITEM} shrink-0`} data-testid="rom-boot-pick" disabled={!bootRoom}
                                    title={bootRoom ? 'The Amiga restarts into it now; the next reset boots the default again' : JOB_WORDS.no_room}
                                    onClick={() => void bootRom(rom)}>Boot once</DropdownMenuItem>
                )}
              </div>
            ))}
            {/* ROMs whose machine is not set: shown greyed, never Add or Boot once; set it in ROM: first. */}
            {picker.filter((x) => x.unset).map(({ rom }) => (
              <div key={rom.id} className="flex items-center gap-1 py-0.5 pl-2.5" data-testid="rom-pick-unset" title={JOB_WORDS.bus_unconfirmed}>
                <span className="min-w-0 flex-1 text-[13px] leading-snug [overflow-wrap:anywhere] line-clamp-2"
                      style={{ color: 'var(--muted-2)' }}>{rom.name}</span>
                <DropdownMenuItem className={`${MENU_ITEM} shrink-0`} data-testid="rom-pick-unset-link"
                                  onClick={() => router.push(filesHref(id))}>{PICKER_UNSET_WORDS} · ROM:</DropdownMenuItem>
              </div>
            ))}
            {picker.every((x) => x.unset) && (
              <DropdownMenuItem disabled className="h-auto flex-col items-start gap-0 px-2.5 py-1.5 text-[12px] data-disabled:opacity-100" style={{ color: 'var(--muted-2)' }}>
                <span data-testid="rom-pick-none">{pickerEmptyWords(st.bus)}</span>
                <span>Drop a Kickstart file on ROM: in Files to add one</span>
              </DropdownMenuItem>
            )}
            <DropdownMenuItem className={MENU_ITEM} onClick={() => router.push(filesHref(id))}>Open ROM: in Files</DropdownMenuItem>
          </DropdownMenuContent>
        </DropdownMenu>
        <span className="text-[12px]" style={{ color: 'var(--muted-2)' }}>
          {freeWords(st.free)} on the adapter · you can add ROMs without affecting the Amiga
        </span>
      </div>

      <Modal open={naming !== null} onOpenChange={(o) => { if (!o) setNaming(null); }} width={440} dismissible={!asking}
             testId="rom-menu-name-dialog" closeTestId="rom-menu-name-close" title="Name on the Amiga"
             subtitle={naming ? `The boot menu lists ${name(naming)} as "${menuName(name(naming))}". Leave the name empty to keep that.` : undefined}
             footer={(
               <>
                 <span className="flex-1" />
                 <button type="button" className={BOX_BTN} style={BOX_BTN_STYLE} disabled={asking} onClick={() => setNaming(null)}>Cancel</button>
                 <button type="button" data-testid="rom-menu-name-save" disabled={asking}
                         onClick={() => { const im = naming!; void saveItem(im, { name: nameDraft.name, note: nameDraft.note }, 'Saving the boot menu to the adapter').then((ok) => { if (ok) setNaming(null); }); }}
                         className="min-h-[38px] rounded-[10px] px-4 text-[13px] font-semibold disabled:opacity-50"
                         style={{ background: 'var(--ink)', color: 'var(--surface)' }}>Save</button>
               </>
             )}>
        <div className="flex flex-col gap-3 px-6 py-4">
          <label className="flex flex-col gap-1 text-[13px]" style={{ color: 'var(--muted)' }}>
            Name
            <input type="text" value={nameDraft.name} maxLength={MENU_NAME_MAX} data-testid="rom-menu-name-input"
                   placeholder={naming ? menuName(name(naming)) : undefined} onChange={(e) => setNameDraft((d) => ({ ...d, name: e.target.value }))}
                   className="min-h-[38px] rounded-[10px] border px-3 text-[13px]"
                   style={{ background: 'var(--surface)', borderColor: 'var(--line)', color: 'var(--ink)' }} />
          </label>
          <label className="flex flex-col gap-1 text-[13px]" style={{ color: 'var(--muted)' }}>
            Note (shown beside the name)
            <input type="text" value={nameDraft.note} maxLength={MENU_NOTE_MAX} data-testid="rom-menu-note-input"
                   onChange={(e) => setNameDraft((d) => ({ ...d, note: e.target.value }))}
                   className="min-h-[38px] rounded-[10px] border px-3 text-[13px]"
                   style={{ background: 'var(--surface)', borderColor: 'var(--line)', color: 'var(--ink)' }} />
          </label>
          <span className="text-[12px]" style={{ color: 'var(--muted-2)' }}>
            The Amiga draws plain Latin-1 text: other characters show as ?.
          </span>
        </div>
      </Modal>

      <Modal open={keying !== null} onOpenChange={(o) => { if (!o) setKeying(null); }} width={440} dismissible={!asking}
             testId="rom-menu-key-dialog" closeTestId="rom-menu-key-close" title="Start-up key"
             subtitle={keying ? `Hold the key at power-on or reset to boot ${name(keying)} once, without the menu. The default stays.` : undefined}
             footer={(
               <>
                 <span className="flex-1" />
                 <button type="button" className={BOX_BTN} style={BOX_BTN_STYLE} disabled={asking} onClick={() => setKeying(null)}>Cancel</button>
                 <button type="button" data-testid="rom-menu-key-save" disabled={asking}
                         onClick={() => {
                           const im = keying!;
                           void saveItem(im, { key: keyDraft || undefined },
                             keyDraft ? `Hold ${keyLabel(keyDraft)} at start-up to boot ${name(im)} once` : `${name(im)} has no start-up key`)
                             .then((ok) => { if (ok) setKeying(null); });
                         }}
                         className="min-h-[38px] rounded-[10px] px-4 text-[13px] font-semibold disabled:opacity-50"
                         style={{ background: 'var(--ink)', color: 'var(--surface)' }}>Save</button>
               </>
             )}>
        {keying && <KeyPicker value={keyDraft} taken={takenKeys(keying)} onChange={setKeyDraft} />}
      </Modal>

      <Modal open={removing !== null} onOpenChange={(o) => { if (!o) setRemoving(null); }} width={440} dismissible
             testId="rom-remove-dialog" closeTestId="rom-remove-close" title="Remove from the board?"
             subtitle={removing ? `${name(removing)} is not in ROM:, so the board holds the only copy.` : undefined}
             footer={(
               <>
                 <span className="flex-1" />
                 <button type="button" className={BOX_BTN} style={BOX_BTN_STYLE}
                         onClick={() => { const im = removing!; setRemoving(null); download(im); }}>Copy to ROM: first</button>
                 <button type="button" data-testid="rom-remove-confirm"
                         onClick={() => { const im = removing!; setRemoving(null); void job('remove', { crc: im.crc, size: im.size }, `Removing ${name(im)} from the board`); }}
                         className="min-h-[38px] rounded-[10px] px-4 text-[13px] font-semibold"
                         style={{ background: 'var(--danger-strong)', color: 'var(--surface)' }}>Remove</button>
               </>
             )}>
        <p className="px-6 py-4 text-[13px]" style={{ color: 'var(--muted)' }}>
          Copy it to ROM: first to keep it; once removed it is gone.
        </p>
      </Modal>
    </div>
  );

  async function resendMenu() {
    setAsking(true);
    try { if (await saveRomMenu(id, {})) refresh(); } finally { setAsking(false); }   // the server sends what is stored
  }

  function addRom(rom: RomRow) {
    return job('add', { sha256: rom.sha256, size: rom.size, bus: rom.bus }, `Adding ${rom.name} to the board`);
  }

  function bootRom(rom: RomRow) {
    return job('boot', { sha256: rom.sha256, size: rom.size, bus: rom.bus, crc: rom.crc32 }, `Booting ${rom.name} once`);
  }
}

/**
 * The Start-up key dialog's choices: None or F1-F10; a key another ROM on this board holds shows as taken (whose) and
 * can't be picked (the server refuses it too).
 */
export function KeyPicker({ value, taken, onChange }: { value: number; taken: Map<number, string>; onChange: (k: number) => void }) {
  const keys = [0, ...Array.from({ length: MENU_KEY_MAX }, (_, n) => n + 1)];
  return (
    <div className="flex flex-col gap-3 px-6 py-4">
      <div role="radiogroup" aria-label="Start-up key" className="grid grid-cols-4 gap-2 sm:grid-cols-6">
        {keys.map((k) => {
          const by = taken.get(k);
          const on = value === k;
          return (
            <button key={k} type="button" role="radio" aria-checked={on} disabled={!!by} data-testid={`rom-key-${k}`}
                    title={by ? `Taken by ${by}` : undefined} onClick={() => onChange(k)}
                    className="min-h-[38px] rounded-[10px] border px-2 text-[13px] disabled:cursor-not-allowed disabled:opacity-40"
                    style={on ? { background: 'var(--ink)', color: 'var(--surface)', borderColor: 'var(--ink)' }
                      : { background: 'var(--surface)', color: 'var(--ink)', borderColor: 'var(--line)' }}>
              {k ? keyLabel(k) : 'None'}
            </button>
          );
        })}
      </div>
      {taken.size > 0 && (
        <span className="text-[12px]" style={{ color: 'var(--muted-2)' }} data-testid="rom-key-taken">
          Taken on this board: {[...taken].sort((a, b) => a[0] - b[0]).map(([k, n]) => `${keyLabel(k)} ${n}`).join(' · ')}
        </span>
      )}
      <span className="text-[12px]" style={{ color: 'var(--muted-2)' }}>
        If a key that opens the boot menu is held too, the menu opens. Leave out keys a card in the Amiga uses at start-up.
      </span>
    </div>
  );
}
