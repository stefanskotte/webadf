'use client';
import { Fragment, useEffect, useMemo, useRef, useState, useTransition, type RefObject } from 'react';
import { useRouter } from 'next/navigation';
import { Trash2 } from 'lucide-react';
import { toast } from 'sonner';
import type { DeviceListItem } from '@/lib/queries';
import { describeI2cScan } from '@/lib/i2c-scan';
import type { BootDisk } from '@/lib/boot-disk';
import { Modal } from '@/components/ui/modal';
import { HelpTip } from '@/components/help/help-tip';
import { BootDiskSetting } from './boot-disk-setting';
import { DriveNumbersSetting } from './drive-numbers-setting';
import { OrigDriveSetting } from './orig-drive-setting';
import type { OrigDriveMode } from '@/lib/orig-drive';
import type { DriveBase } from '@/lib/drive-numbers';
import { DeleteDeviceConfirm } from './delete-device-dialog';
import { DisplayEditor } from './display-editor';
import { WifiNetworksSetting } from './wifi-networks-setting';
import { RomMenuSetting, type MenuDraft } from './rom-menu-setting';
import { RomNetSetting } from './rom-net-setting';
import { RomLinkDetails } from './rom-link-details';
import { romNetCapable, romNetPortValue, romNetTwoPorts, romNetValue, type RomNetChoice } from '@/lib/rom/net';
import { saveRomMenu } from './rom-board-actions';
import { DEFAULT_MENU, MENU_RESET_HOLD_DEFAULT, lookOf } from '@/lib/rom/menu-config';
import { hasFloppy, hasRom } from '@/lib/device-kind';
import { panelHeight } from '@/lib/display-editor-geometry';

/** The boot menu settings the Board settings draft starts from (defaults for a board that has none saved). */
function pickMenu(device: DeviceListItem): MenuDraft {
  const m = device.romMenu ?? DEFAULT_MENU;
  return { title: m.title, countdown: m.countdown, startup: m.startup, resetHold: m.resetHold ?? MENU_RESET_HOLD_DEFAULT, look: lookOf(m) };
}

/** The NFC line is known to be wrong: the attention dot's rule (spec §8.3). A board that sends no scan is unknown,
 *  not wrong, so it gets no dot. */
function needsAttention(device: DeviceListItem): boolean {
  const i2c = describeI2cScan(device.nfcReader, device.i2cAddrs, device.firmwareVersion);
  return i2c !== null && !i2c.ok;
}

/**
 * Board settings (spec §8): the button in the card's heading row and the modal it opens. Display (moved off the card
 * 2026-11-12) opens the display editor as a dialog on top of this one, so closing it comes back here with focus on
 * Change display; it saves on its own, not through Save to board. "This board" names the full firmware version and the
 * MAC address the card no longer shows. Disk at startup is a draft
 * that "Save to board" sends (Ruling 20); the NFC reader line is read-only (Ruling 22); "Delete device…" closes this
 * modal and opens the delete confirmation (Ruling 23). Cancel, the X, Escape and the backdrop send nothing, and none
 * of them works while the save runs.
 */
export function BoardSettings({ device, openOnArrival = false, now = 0 }: {
  device: DeviceListItem;
  /** The header drive panel's gear (C8 spec §4.4, Ruling 12) landed here as /devices?settings=<this id>. */
  openOnArrival?: boolean;
  /** The page's clock (device-card's): Wi-Fi networks reads online and the setup page's close time against it. */
  now?: number;
}) {
  const id = device.id;
  const router = useRouter();
  const [, startRefresh] = useTransition();
  const [open, setOpen] = useState(false);
  const [deleteOpen, setDeleteOpen] = useState(false);
  const [displayOpen, setDisplayOpen] = useState(false);
  const displayToggle = useRef<HTMLButtonElement>(null);
  const [draft, setDraft] = useState<BootDisk>(device.bootDisk);
  const [busy, setBusy] = useState(false);
  const [failed, setFailed] = useState<string | null>(null);
  const [base, setBase] = useState<DriveBase>(device.driveBase);
  const [baseFailed, setBaseFailed] = useState<string | null>(null);
  const [orig, setOrig] = useState<OrigDriveMode>(device.origDrive);
  const menuNow: MenuDraft = pickMenu(device);
  const [menu, setMenu] = useState<MenuDraft>(menuNow);
  const [origFailed, setOrigFailed] = useState<string | null>(null);
  const romNetNow = (): RomNetChoice => ({ on: romNetValue(device), port: romNetPortValue(device) });
  const [romNet, setRomNet] = useState<RomNetChoice>(romNetNow);
  const [romNetFailed, setRomNetFailed] = useState<string | null>(null);
  const triggerRef = useRef<HTMLButtonElement>(null);
  const cancelRef = useRef<HTMLButtonElement>(null);
  const deleting = useRef(false);
  const wasDeleted = useRef(false);
  // Focus returns to the opener whenever the modal or the confirmation closes; while the confirmation is the next
  // thing, the modal hands focus on to its Cancel button instead.
  const finalFocus = useMemo(() => ({
    get current() { return deleting.current ? cancelRef.current : triggerRef.current; },
  }) as RefObject<HTMLElement | null>, []);

  // What the board is made of (src/lib/device-kind.ts): a combined board gets both the floppy's settings and the boot menu.
  const drive = hasFloppy(device.kind);
  const rom = hasRom(device.kind);
  const attention = drive && needsAttention(device);
  const i2c = describeI2cScan(device.nfcReader, device.i2cAddrs, device.firmwareVersion);
  const bootDirty = draft !== device.bootDisk;
  const baseDirty = base !== device.driveBase;
  const origDirty = device.origDriveCapable && orig !== device.origDrive;
  const menuDirty = rom && (menu.title !== menuNow.title || menu.countdown !== menuNow.countdown || menu.startup !== menuNow.startup ||
    menu.resetHold !== menuNow.resetHold || JSON.stringify(menu.look) !== JSON.stringify(menuNow.look));
  const romNetDirty = rom && romNetCapable(device) &&
    (romNet.on !== romNetValue(device) || (romNetTwoPorts(device) && romNet.port !== romNetPortValue(device)));
  const dirty = bootDirty || baseDirty || origDirty || menuDirty || romNetDirty;

  function show() {
    setDraft(device.bootDisk);
    setBase(device.driveBase);
    setOrig(device.origDrive);
    setMenu(pickMenu(device));
    setRomNet(romNetNow());
    setFailed(null);
    setBaseFailed(null);
    setOrigFailed(null);
    setRomNetFailed(null);
    setOpen(true);
  }

  // Opened once on arrival from the header's gear: the card into the middle of the view, then the modal, with its own
  // initial focus; Cancel returns focus to this card's Board settings button (finalFocus). In a frame, because
  // setting state in the effect body trips react-hooks/set-state-in-effect; NOT cancelled on cleanup, because
  // DeviceList strips the parameter in the same commit and that re-render must not take the open back.
  useEffect(() => {
    if (!openOnArrival) return;
    requestAnimationFrame(() => {
      document.getElementById(`device-${id}`)?.scrollIntoView({ block: 'center' });
      setDraft(device.bootDisk);
      setBase(device.driveBase);
      setOrig(device.origDrive);
      setFailed(null);
      setBaseFailed(null);
      setOrigFailed(null);
      setOpen(true);
    });
  }, [openOnArrival, id, device.bootDisk, device.driveBase, device.origDrive]);

  // Each changed setting is its own PATCH; a refusal stays on its own section and keeps the modal open. A setting
  // that saved stays saved (the refresh shows it), so a retry sends only what is still different.
  async function patch(path: string, body: object, fail: (m: string) => void): Promise<boolean> {
    try {
      const res = await fetch(`/api/devices/${id}/${path}`, {
        method: 'PATCH', headers: { 'content-type': 'application/json' }, body: JSON.stringify(body),
      });
      if (res.ok) return true;
      const j = await res.json().catch(() => null) as { reason?: string } | null;
      fail(j?.reason ?? `Could not save (HTTP ${res.status})`);
    } catch {
      fail('Could not reach the server');
    }
    return false;
  }

  async function saveMenu(): Promise<boolean> {
    return (await saveRomMenu(id, menu)) !== null;
  }

  async function save() {
    setBusy(true);
    setFailed(null);
    setBaseFailed(null);
    setOrigFailed(null);
    setRomNetFailed(null);
    try {
      const baseOk = !baseDirty || await patch('drive-base', { base }, setBaseFailed);
      const origOk = !origDirty || await patch('orig-drive', { mode: orig }, setOrigFailed);
      const bootOk = !bootDirty || await patch('boot-disk', { mode: draft }, setFailed);
      // A ROM board's boot menu: stored and sent to the adapter as one `menu` job (a refusal is toasted, nothing saved).
      const menuOk = !menuDirty || await saveMenu();
      // romnet: the board takes it from its next poll and switches at once.
      // (the port only from a board with two: a one-port board keeps the saved one)
      const romNetOk = !romNetDirty || await patch('rom-net',
        romNetTwoPorts(device) ? { on: romNet.on, port: romNet.port } : { on: romNet.on }, setRomNetFailed);
      startRefresh(() => router.refresh());
      if (!baseOk || !origOk || !bootOk || !menuOk || !romNetOk) return;
      setOpen(false);
      if (romNetDirty && !menuDirty && !bootDirty && !baseDirty && !origDirty) {
        toast.success(romNet.on ? 'romnet on: the board switches it on now.' : 'romnet off: the board switches it off now.');
        return;
      }
      if (menuDirty && !bootDirty && !baseDirty && !origDirty) { toast.success('Saving the boot menu to the adapter'); return; }
      toast.success(bootDirty && !baseDirty && !origDirty ? 'Disk at startup saved. The board uses it at its next start.'
        : bootDirty ? 'Board settings saved. Disk at startup applies at the board\'s next start.'
        : origDirty ? 'Board settings saved. Original drive applies the next time the Amiga is switched on.'
        : 'Board settings saved.');
    } finally { setBusy(false); }
  }

  // Focus rule after a successful delete (the card is about to go): the next card's Board settings button, else the
  // page heading, else Pair a device. Chosen now, from the DOM that still has this card, and applied once it is gone.
  function deleted() {
    const cards = Array.from(document.querySelectorAll<HTMLElement>('article[data-testid^="device-"]'));
    const at = cards.findIndex((c) => c.id === `device-${id}`);
    const nextId = at >= 0 ? cards[at + 1]?.id.replace('device-', '') : undefined;
    const targets = [nextId ? `[data-testid="board-settings-${nextId}"]` : '', 'h1', '[data-testid="pair-device"]'].filter(Boolean);
    wasDeleted.current = true;
    const stale = triggerRef.current;
    let frames = 0;
    const tick = () => {
      if (stale?.isConnected && frames++ < 240) return void requestAnimationFrame(tick);
      for (const t of targets) {
        const el = document.querySelector<HTMLElement>(t);
        if (el) { el.focus(); return; }
      }
    };
    requestAnimationFrame(tick);
  }

  function deleteOpenChange(next: boolean) {
    setDeleteOpen(next);
    if (!next) {
      deleting.current = false;
      if (!wasDeleted.current) requestAnimationFrame(() => triggerRef.current?.focus());
    }
  }

  return (
    <>
      <button ref={triggerRef} type="button" data-testid={`board-settings-${id}`} aria-haspopup="dialog"
              onClick={show}
              className="relative inline-flex h-8 max-sm:min-h-11 shrink-0 items-center gap-1.5 rounded-[9px] border bg-transparent px-2.5 text-[13px] font-medium hover:bg-[var(--track)]"
              style={{ borderColor: 'var(--line)', color: 'var(--ink)' }}>
        <svg width="14" height="14" viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="2"
             strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
          <circle cx="12" cy="12" r="3" />
          <path d="M19.4 15a1.7 1.7 0 0 0 .3 1.8l.1.1a2 2 0 1 1-2.8 2.8l-.1-.1a1.7 1.7 0 0 0-1.8-.3 1.7 1.7 0 0 0-1 1.5V21a2 2 0 1 1-4 0v-.1a1.7 1.7 0 0 0-1.1-1.5 1.7 1.7 0 0 0-1.8.3l-.1.1a2 2 0 1 1-2.8-2.8l.1-.1a1.7 1.7 0 0 0 .3-1.8 1.7 1.7 0 0 0-1.5-1H3a2 2 0 1 1 0-4h.1a1.7 1.7 0 0 0 1.5-1.1 1.7 1.7 0 0 0-.3-1.8l-.1-.1a2 2 0 1 1 2.8-2.8l.1.1a1.7 1.7 0 0 0 1.8.3H9a1.7 1.7 0 0 0 1-1.5V3a2 2 0 1 1 4 0v.1a1.7 1.7 0 0 0 1 1.5 1.7 1.7 0 0 0 1.8-.3l.1-.1a2 2 0 1 1 2.8 2.8l-.1.1a1.7 1.7 0 0 0-.3 1.8V9a1.7 1.7 0 0 0 1.5 1H21a2 2 0 1 1 0 4h-.1a1.7 1.7 0 0 0-1.5 1z" />
        </svg>
        Board settings
        {attention && (
          <>
            <span aria-hidden="true" data-testid={`board-settings-attention-${id}`}
                  className="absolute -right-0.5 -top-0.5 size-[7px] rounded-full" style={{ background: 'var(--fetch-dot)' }} />
            <span className="sr-only">: needs attention</span>
          </>
        )}
      </button>

      <Modal open={open} onOpenChange={setOpen} width={620} testId="board-settings-dialog"
             attrs={{ 'data-device-id': id }} closeTestId="board-settings-close" dismissible={!busy}
             finalFocus={finalFocus} title="Board settings"
             subtitle={`${device.name} · nothing changes until you save.`}
             footer={(
               <>
                 <button type="button" data-testid={`device-delete-${id}`} disabled={busy}
                         aria-label={`Delete ${device.name}`} title={`Delete ${device.name}`}
                         onClick={() => { deleting.current = true; setOpen(false); setDeleteOpen(true); }}
                         className="flex min-h-[38px] items-center gap-1.5 whitespace-nowrap rounded-[10px] px-2 text-[13px] font-medium hover:bg-[var(--danger-bg)] disabled:opacity-50"
                         style={{ color: 'var(--danger-fg)' }}>
                   <Trash2 size={14} strokeWidth={1.75} aria-hidden />
                   Delete device…
                 </button>
                 <span className="min-w-0 flex-1" />
                 <button type="button" data-testid="board-settings-cancel" disabled={busy}
                         onClick={() => setOpen(false)}
                         className="min-h-[38px] whitespace-nowrap rounded-[10px] border px-3.5 text-[13px] font-medium disabled:opacity-50"
                         style={{ background: 'var(--surface)', borderColor: 'var(--line)', color: 'var(--ink)' }}>
                   Cancel
                 </button>
                 <button type="button" data-testid="board-settings-save" disabled={!dirty || busy}
                         onClick={() => void save()}
                         className="min-h-[38px] whitespace-nowrap rounded-[10px] px-4 text-[13px] font-semibold disabled:opacity-50"
                         style={{ background: 'var(--ink)', color: 'var(--surface)' }}>
                   {busy ? 'Saving…' : 'Save to board'}
                 </button>
               </>
             )}>
        <div className="flex flex-col gap-[22px] px-6 py-5">
          {/* A ROM board has no drive, display or NFC reader: only its Wi-Fi networks and what it is (rom boards). */}
          {drive && (<>
          <div className="flex flex-col gap-2">
            <span className="flex items-center gap-1 text-[14px] font-semibold" style={{ color: 'var(--ink)' }}>
              Display
              <HelpTip topic="display" />
            </span>
            <div className="flex flex-wrap items-center gap-3 rounded-[12px] px-3.5 py-3" style={{ background: 'var(--surface-2)' }}>
              <span className="min-w-0 flex-1 text-[13px]" style={{ color: 'var(--ink)' }} data-testid={`display-panel-${id}`}>
                Board display · {panelHeight(device.displayPanel) === 64 ? '128×64' : '128×32'}
              </span>
              <button type="button" ref={displayToggle} onClick={() => setDisplayOpen(true)} aria-haspopup="dialog"
                      aria-expanded={displayOpen} data-testid={`display-toggle-${id}`} disabled={busy}
                      className="flex min-h-[38px] items-center gap-1.5 rounded-[10px] border px-3.5 text-[13px] font-medium disabled:opacity-50 max-sm:min-h-11"
                      style={{ background: 'var(--surface)', borderColor: 'var(--line)', color: 'var(--ink)' }}>
                <svg width="14" height="14" viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="2"
                     strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
                  <rect x="3" y="5" width="18" height="12" rx="2" /><path d="M8 21h8M12 17v4" />
                </svg>
                Change display
              </button>
            </div>
            <span className="text-[12px]" style={{ color: 'var(--muted-2)' }}>
              What the board&apos;s own screen shows. Saved to the board from the display editor.
            </span>
            {/* Nested in this dialog (Base UI stacks it): Escape or Cancel closes only the editor. */}
            {displayOpen && <DisplayEditor device={device} onOpenChange={setDisplayOpen} finalFocus={displayToggle} />}
          </div>
          <DriveNumbersSetting device={device} value={base} onChange={setBase} error={baseFailed} busy={busy} />
          <OrigDriveSetting device={device} value={orig} onChange={setOrig} error={origFailed} busy={busy} />
          <BootDiskSetting device={device} value={draft} onChange={setDraft} error={failed} busy={busy} />
          </>)}
          {rom && <RomMenuSetting device={device} value={menu} onChange={setMenu} busy={busy} />}
          {rom && <RomNetSetting device={device} value={romNet} onChange={setRomNet} error={romNetFailed} busy={busy} />}
          <WifiNetworksSetting device={device} serverNow={now} busy={busy} />
          {drive && (
          <div className="flex flex-col gap-2">
            <span className="text-[14px] font-semibold" style={{ color: 'var(--ink)' }}>NFC reader</span>
            <div className="flex items-center gap-3 rounded-[12px] px-3.5 py-3" style={{ background: 'var(--surface-2)' }}>
              {i2c ? (
                <>
                  <span aria-hidden="true" className="size-2 shrink-0 rounded-full"
                        style={{ background: i2c.ok ? 'var(--online-dot)' : 'var(--danger-fg)' }} />
                  <span className="flex min-w-0 flex-col gap-0.5" style={{ overflowWrap: 'anywhere' }}
                        data-testid={`device-nfc-${id}`} data-ok={i2c.ok}>
                    <span className="text-[13px] font-semibold" style={{ color: 'var(--ink)' }}>{i2c.line}</span>
                    {i2c.seen && (
                      <span className="font-mono text-[12px]" style={{ color: 'var(--muted)' }}
                            data-testid={`device-i2c-${id}`}>{i2c.seen}</span>
                    )}
                  </span>
                </>
              ) : (
                <span className="text-[13px]" style={{ color: 'var(--muted)' }} data-testid={`device-nfc-unknown-${id}`}>
                  This firmware does not report its reader (needs 1.17.0 or newer).
                </span>
              )}
            </div>
            <span className="flex items-start gap-1 text-[12px]" style={{ color: 'var(--muted-2)' }}>
              Tap a card written from a title to mount it; a Next-disk card moves to the next disk of the set.
              <HelpTip topic="nfc" className="-mt-1" />
            </span>
          </div>
          )}
          <div className="flex flex-col gap-2">
            <span className="text-[14px] font-semibold" style={{ color: 'var(--ink)' }}>This board</span>
            <dl className="grid grid-cols-[auto_minmax(0,1fr)] gap-x-4 gap-y-1.5 rounded-[12px] px-3.5 py-3 text-[13px]"
                style={{ background: 'var(--surface-2)' }}>
              <dt style={{ color: 'var(--muted)' }}>Firmware</dt>
              <dd className="font-mono" style={{ color: 'var(--ink)', overflowWrap: 'anywhere' }} data-testid={`device-firmware-full-${id}`}>
                {device.firmwareVersion ?? 'Not reported yet'}
              </dd>
              {device.romState?.adapterFw?.some((v) => v) && device.romState.adapterFw.map((v, i) => (
                <Fragment key={i}>
                  <dt style={{ color: 'var(--muted)' }}>{device.romState!.adapterFw!.length > 1 ? `Adapter ${'AB'[i] ?? i + 1}` : 'Adapter'}</dt>
                  <dd className="font-mono" style={{ color: 'var(--ink)', overflowWrap: 'anywhere' }} data-testid={`device-adapter-firmware-${i}-${id}`}>
                    {v ?? 'Not reported'}
                  </dd>
                </Fragment>
              ))}
              <dt style={{ color: 'var(--muted)' }}>MAC address</dt>
              <dd className="font-mono" style={{ color: 'var(--ink)', overflowWrap: 'anywhere' }} data-testid={`device-mac-${id}`}>
                {device.macAddress ?? 'Not reported yet'}
              </dd>
            </dl>
          </div>
          {rom && <RomLinkDetails device={device} />}
        </div>
      </Modal>

      <DeleteDeviceConfirm deviceId={id} name={device.name} open={deleteOpen} onOpenChange={deleteOpenChange} onDeleted={deleted}
                           cancelRef={cancelRef} />
    </>
  );
}
