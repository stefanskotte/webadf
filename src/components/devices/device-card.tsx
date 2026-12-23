import { firmwareCardText, needsGetStarted, networkCell, shortVersion, signalCell, statusPill } from '@/lib/devices-look';
import { NO_SECOND_DRIVE } from '@/lib/drive-numbers';
import { deviceState, isOnline, relative } from '@/lib/device-state';
import { firmwareLabel, updateLabel, type FirmwareState } from '@/lib/firmware-state';
import { isDefaultDeviceName } from '@/lib/device-name';
import { firmwareAtLeast } from '@/lib/firmware-version';
import { NET_PICK_FW } from '@/lib/paulanet-disk';
import type { DeviceListItem } from '@/lib/queries';
import type { NextInfo } from '@/lib/next-disk';
import { preloadText } from '@/lib/drive-chips';
import { describeJoinFail } from '@/lib/join-fail';
import { describeLastBoot } from '@/lib/last-boot';
import { describeWriteFail } from '@/lib/write-fail';
import { SecondDriveSetting } from './second-drive-setting';
import { BoardSettings } from './board-settings';
import { HelpTip } from '@/components/help/help-tip';
import { DeviceAlias } from './device-alias';
import { DriveFront } from './drive-front';
import { DriveBox } from './drive-box';
import { QuickBootRow } from './quick-boot-row';
import { TransferBox } from './transfer-box';
import { GetStarted } from './get-started';
import { AttentionStrip } from './attention-strip';
import { floppyPowerText } from '@/lib/floppy-power';
import { RomAdapterFirmware, RomBoardCard, RomChipTile } from './rom-board-card';
import { romHeaderLine } from '@/lib/rom/card-look';
import { hasFloppy, hasRom, isRomOnly } from '@/lib/device-kind';
import { romMainFirmwareText } from '@/lib/rom/fw-look';
import type { RomOffer } from '@/lib/rom/fw-offer-rules';
import type { ReleaseRef } from '@/lib/firmware-state';
import { DEFAULT_MENU, lookSummary, startupSummary } from '@/lib/rom/menu-config';

/**
 * The Devices card (spec §2, simplified 2026-11-12 so a new user grasps it at once): the drive tile and the info
 * column on top, then the offline strip, Get started (until the first disk), the drive box (DF0 in words, its
 * protection switch and actions), one Needs attention strip (last error, stuck start), a standalone Transfer box, and
 * the DF1 box. Board settings (Display, Drive numbers, Disk at startup, NFC reader, the full firmware version and MAC,
 * Delete device) is a button in the heading row that opens a modal. The disk is always named in words in the drive
 * box; the glass is a canvas.
 */
export function DeviceCard(
  { device, now, firmware, selection, onUpdate, updateTarget, romOffer = null, onCancelUpdate, next, sendLine, transfer, uploadLine, openSettings, floppies = [] }: {
    device: DeviceListItem; now: number; firmware: FirmwareState;
    /** A wifirom's card: the org's WiFiFloppies, for "Same Amiga as" (amiga-link-setting.tsx). */
    floppies?: { id: string; name: string }[];
    /** What "Update to" asks for: the board's line's release (DeviceList targetOf); the floppy's latest when absent. */
    updateTarget?: ReleaseRef | null;
    /** A ROM board's automatic offer decision (fw-offer-rules.ts): its firmware words say what will happen. */
    romOffer?: RomOffer | null;
    /** Only when two or more boards can be updated (page-level multi-select); absent otherwise -- no checkbox. */
    selection?: { selected: boolean; onToggle: (id: string) => void };
    /** Absent when this board cannot be updated: "Update to <version>" opens the confirm dialog for this board alone. */
    onUpdate?: (id: string) => void;
    /** Absent when no update is pending. */
    onCancelUpdate?: (id: string) => void;
    /** The next-disk verdict (multi-disk plan R3), or null/absent when there is none. */
    next?: NextInfo | null;
    /** Send to Amiga's one line (spec §4), or null when nothing waits or happened lately. */
    sendLine?: string | null;
    /** Whether Transfer runs on the Amiga; null for a board that cannot take files. */
    transfer?: { running: boolean } | null;
    uploadLine?: { text: string; href: boolean } | null;
    /** True once, when the header drive panel's gear asked for this board's Board settings (C8 spec §4.4). */
    openSettings?: boolean;
  },
) {
  const state = deviceState(device, now);
  const online = isOnline(device.lastSeenAt, now);
  // The boot trail (fw 1.18.2): only when the previous boot stopped where it should not have; null otherwise.
  const lastBoot = describeLastBoot(device.lastBoot);
  // Wi-Fi joins that failed before the board got online (2026-12-23).
  const joinFail = describeJoinFail(device.lastBoot?.join, now);
  // Disk writes the board lost (2026-12-20): the Amiga is never told, so this note is the only place it shows.
  const writeFail = describeWriteFail({ count: device.writeFailCount, track: device.writeFailTrack,
    why: device.writeFailWhy, at: device.writeFailAt }, now);

  // An update in flight REPLACES the firmware line: there is no value in
  // telling someone watching a download that they are two releases behind.
  const update = updateLabel({
    state: device.firmwareUpdateState,
    mounted: device.mountedSha256 !== null,
    target: device.desiredFirmwareVersion,
    error: device.firmwareUpdateError,
  });

  // The preload line is about the disk in the drive, which only a converged board has. Not in Network mode before
  // fw 1.12.1: the spare slot held the driver disk then (plan 2026-10-12 ruling 19). From 1.12.1 the driver disk has
  // DF1's own slot and DF0's next disk preloads as in the other modes.
  const preload = next?.preload && state === 'converged'
    && (device.secondDriveReported !== 'net' || firmwareAtLeast(device.firmwareVersion, NET_PICK_FW))
    ? { text: preloadText(next.diskNo, next.preload), kind: next.preload }
    : null;

  const pill = statusPill(online);
  const signal = signalCell(device.rssi, online);
  // The board reports Network (and can take the setting): its Transfer box sits in the DF1 box's Network panel.
  const inNetwork = device.secondDriveReported === 'net' && device.secondDriveCapable;
  // A ROM board (rom boards spec, "Devices: the ROM board card"): its chip and ROM list in place of the drive pieces;
  // the alias, Board settings, the online pill and the facts are shared. Its main board updates itself (wifirom OTA):
  // its own firmware words, no Update button but for a bench org's TEST build.
  // A combined board (spec 2026-12-02 §6, src/lib/device-kind.ts) is a floppy with the ROM board's section added: the
  // drive pieces AND the ROM header, adapters, boot menu and ROM list. Its firmware is the floppy's flow (an Update
  // click) on its own line, so it gets none of the ROM main board's self-update words.
  const romOnly = isRomOnly(device.kind);
  const drive = hasFloppy(device.kind);
  const rom = hasRom(device.kind);
  const romFw = romOnly ? romMainFirmwareText(device, firmware, romOffer) : null;
  const behind = romFw ? romFw.warn : update !== null || firmware.kind === 'behind';
  const target = updateTarget ?? (firmware.kind === 'behind' ? firmware.latest : null);
  const offerUpdate = onUpdate && target && (romFw ? !romFw.busy : !update && firmware.kind === 'behind');

  return (
    <article id={`device-${device.id}`} aria-label={device.name}
             className="glass-card flex scroll-mt-24 flex-col overflow-hidden"
             style={{ borderRadius: 20, boxShadow: '0 24px 48px -28px rgb(36 33 27 / .35)' }}
             data-testid={`device-${device.id}`}
             data-state={state}>
      {/* TOP ROW: the drive tile and the info column. A column below md. */}
      <div className="flex flex-col gap-5 px-5 pb-6 pt-6 sm:px-7 sm:pt-7 md:flex-row md:items-center md:gap-8">
        {romOnly ? <RomChipTile device={device} now={now} /> : <DriveFront device={device} online={online} />}
        <div className="flex min-w-0 flex-1 flex-col gap-3.5">
          <div className="flex flex-wrap items-center gap-x-2.5 gap-y-2">
            <div className="min-w-0 max-w-full">
              <DeviceAlias deviceId={device.id} name={device.name}
                           isDefault={isDefaultDeviceName(device.name, device.macAddress)} />
            </div>
            <span className="flex-1" />
            <BoardSettings device={device} openOnArrival={openSettings} now={now} />
            {/* Both values of "is this device online" are words in a pill, never an absent icon (Ruling 10). */}
            <span className="inline-flex w-fit shrink-0 items-center gap-1.5 rounded-full px-2.5 py-1 text-[13px] font-semibold"
                  style={{ background: pill.bg, color: pill.fg }}
                  data-testid={`device-status-${device.id}`}>
              <span className="size-2 rounded-full" style={{ background: pill.dot, boxShadow: `0 0 0 3px ${pill.halo}` }} />
              {pill.label}
            </span>
          </div>
          {rom && device.romState && (
            <p className="text-[13px]" style={{ color: 'var(--muted)' }} data-testid={`rom-header-${device.id}`}>
              {romHeaderLine(device.romState, device.romLibrary)}
            </p>
          )}
          {/* The facts in words (operator 2026-11-12). Online: Network | Signal, then Firmware across both columns (the
              Online pill says when it was seen). Offline: a 2x2 grid with Last seen. Two columns, not four: four equal
              columns split the version at 1024-1440. */}
          <dl className="grid grid-cols-2 gap-x-6 gap-y-4" data-testid={`device-facts-${device.id}`}>
            <div className="min-w-0">
              <dt className="text-[12px]" style={{ color: 'var(--muted-2)' }}>Network</dt>
              <dd className="text-[13px]" style={{ color: 'var(--ink)' }} data-testid={`device-network-${device.id}`}>
                {networkCell(online)}
              </dd>
            </div>
            <div className="min-w-0">
              <dt className="text-[12px]" style={{ color: 'var(--muted-2)' }}>Signal</dt>
              <dd className="flex items-center gap-1.5 text-[13px]" style={{ color: 'var(--ink)' }}
                  title={signal.title ?? undefined} data-testid={`device-signal-${device.id}`}>
                <span className="flex items-end gap-[2px]" aria-hidden="true">
                  {[5, 8, 11].map((h, i) => (
                    <span key={h} style={{
                      width: 3, height: h, borderRadius: 1,
                      background: i < signal.lit ? 'var(--ink)' : 'var(--line-strong)',
                    }} />
                  ))}
                </span>
                {signal.text}
                {signal.title && <span className="sr-only">{` (${signal.title})`}</span>}
              </dd>
            </div>
            <div className={online ? 'col-span-2 min-w-0' : 'min-w-0'}>
              <dt className="text-[12px]" style={{ color: 'var(--muted-2)' }}>Firmware</dt>
              <dd className="flex min-w-0 flex-col items-start gap-1.5">
                {/* min-w-0 plus overflow-wrap: break-word -- a failure reason holding a URL has no break point and
                    pushed the page sideways at 390 px (fix round 1). The build suffix is dropped from the words
                    (firmwareCardText); the full version is the title and is in Board settings. */}
                <span className="flex w-full min-w-0 items-start gap-1">
                  <span className="block min-w-0 text-[13px]"
                        style={{ overflowWrap: 'break-word', color: behind ? 'var(--amber-text)' : 'var(--ink)' }}
                        title={device.firmwareVersion ? `Firmware ${device.firmwareVersion}` : undefined}
                        data-testid={`device-firmware-${device.id}`}>
                    {firmwareCardText(romFw ? romFw.text : update ?? firmwareLabel(firmware))}
                  </span>
                  <HelpTip topic={romOnly ? 'rom-boards' : 'boards'} className="-mt-1" />
                </span>
                {offerUpdate && (
                  <button type="button" onClick={() => onUpdate(device.id)} data-testid={`device-update-${device.id}`}
                          title={`Update to ${target.version}`}
                          className="flex min-h-[34px] items-center rounded-[10px] px-3 text-[13px] font-semibold max-sm:min-h-11"
                          style={{ background: 'var(--ink)', color: 'var(--surface)' }}>
                    Update to {shortVersion(target.version)}
                  </button>
                )}
                {selection && (
                  <label className="flex items-center gap-2 text-[12px] max-sm:min-h-11" style={{ color: 'var(--muted)' }}>
                    <input type="checkbox" checked={selection.selected}
                           onChange={() => selection.onToggle(device.id)}
                           data-testid={`device-select-${device.id}`} />
                    Select for update
                  </label>
                )}
                {update && onCancelUpdate && (
                  <button type="button" onClick={() => onCancelUpdate(device.id)}
                          data-testid={`device-cancel-update-${device.id}`}
                          className="text-[12px] underline max-sm:min-h-11"
                          style={{ color: 'var(--muted)' }}>
                    Cancel update
                  </button>
                )}
              </dd>
            </div>
            {!online && (
              <div className="min-w-0">
                <dt className="text-[12px]" style={{ color: 'var(--muted-2)' }}>Last seen</dt>
                <dd className="text-[13px]" style={{ color: 'var(--ink)' }} data-testid={`device-seen-${device.id}`}>
                  {relative(device.lastSeenAt, now)}
                </dd>
              </div>
            )}
            {/* Rev D's power: from the floppy connector, or the ROM socket alone (both values in words; nothing from a
                board without the sense). */}
            {floppyPowerText(device.floppyPower) && (
              <div className="col-span-2 min-w-0">
                <dt className="flex items-center gap-1.5 text-[12px]" style={{ color: 'var(--muted-2)' }}>
                  Power <HelpTip topic="combo-board" />
                </dt>
                <dd className="text-[13px]" style={{ color: device.floppyPower ? 'var(--ink)' : 'var(--amber-text)' }}
                    data-testid={`device-floppy-power-${device.id}`}>
                  {floppyPowerText(device.floppyPower)}
                </dd>
              </div>
            )}
            {rom && device.romState && <RomAdapterFirmware device={device} now={now} />}
            {rom && (
              <div className="col-span-2 min-w-0">
                <dt className="text-[12px]" style={{ color: 'var(--muted-2)' }}>Boot menu</dt>
                <dd className="text-[13px]" style={{ color: 'var(--ink)' }} data-testid={`rom-startup-${device.id}`}>
                  {/* What opens the Amiga's boot menu at start-up (Board settings sets it). */}
                  {startupSummary((device.romMenu ?? DEFAULT_MENU).startup, device.romMenu?.resetHold)}
                  {/* A look other than the default (Board settings › Boot menu › Look), in a word or two. */}
                  {lookSummary(device.romMenu?.look) && (
                    <span className="block text-[12px]" style={{ color: 'var(--muted)' }} data-testid={`rom-look-${device.id}`}>
                      {lookSummary(device.romMenu?.look)}
                    </span>
                  )}
                </dd>
              </div>
            )}
          </dl>
        </div>
      </div>

      {/* Offline strip (spec §9.3): the card keeps every control, requests queue. Only offline cards carry
          device-last-seen. */}
      {romOnly && (
        <>
          <RomBoardCard device={device} now={now} floppies={floppies} />
          <AttentionStrip deviceId={device.id} error={device.lastError} lastBoot={lastBoot} writeFail={writeFail} joinFail={joinFail} />
        </>
      )}

      {drive && !online && (
        <div className="mx-3 mb-3 rounded-[14px] px-4 py-3" style={{ background: 'var(--danger-bg)' }}
             data-testid={`device-offline-${device.id}`}>
          <p className="text-[14px] font-semibold" style={{ color: 'var(--ink)' }}>{device.name} is offline</p>
          <p className="text-[13px]" style={{ color: 'var(--muted)' }}>
            <span data-testid={`device-last-seen-${device.id}`}>
              {device.lastSeenAt === null ? 'It has not been seen yet.' : `It was last seen ${relative(device.lastSeenAt, now)}.`}
            </span>
            {' '}Mounts, ejects and settings you change now reach it when it reconnects. Check its power and Wi-Fi.
          </p>
        </div>
      )}

      {drive && needsGetStarted(device) && (
        <div className="mx-3 mb-3"><GetStarted deviceId={device.id} /></div>
      )}

      {drive && (<>
      <div className="mx-3 mb-3">
        <DriveBox device={device} state={state} next={next ?? null} preload={preload} />
      </div>

      {/* Quick boot (spec 2026-12-01): the disk the board keeps in its flash for every power-on. Absent for a board
          whose firmware cannot hold one. */}
      <div className="mx-3 mb-3 empty:hidden">
        <QuickBootRow device={device} />
      </div>

      <AttentionStrip deviceId={device.id} error={device.lastError} lastBoot={lastBoot} writeFail={writeFail} joinFail={joinFail} />

      {/* A standalone Transfer box only when the board does not report Network: otherwise it sits in the DF1 box's
          Network panel (spec §2, §7). */}
      {!inNetwork && (sendLine || uploadLine) && (
        <TransferBox className="mx-3 mb-3" deviceId={device.id} transfer={transfer ?? null}
                     sendLine={sendLine ?? null} uploadLine={uploadLine ?? null} />
      )}

      <div className="mx-3 mb-3">
        {/* At DF3 (src/lib/drive-numbers.ts) there is no next drive number, so the setting is not offered -- in
            words, with where to change it, rather than a disabled control. */}
        {device.driveBase === 3 && device.secondDrive === 'off' ? (
          <div className="flex flex-col gap-[3px] rounded-[14px] border px-4 py-3.5" style={{ borderColor: 'var(--line)' }}
               data-testid={`device-df1-none-${device.id}`}>
            <span className="text-[14px] font-semibold" style={{ color: 'var(--ink)' }}>Second drive: none</span>
            <span className="text-[12px]" style={{ color: 'var(--muted-2)' }}>
              {NO_SECOND_DRIVE}. Change <em>Drive numbers</em> in Board settings to use one.
            </span>
          </div>
        ) : (
          <SecondDriveSetting device={device} next={next} now={now}
                              transfer={inNetwork ? transfer ?? null : null}
                              sendLine={inNetwork ? sendLine ?? null : null}
                              uploadLine={inNetwork ? uploadLine ?? null : null} />
        )}
      </div>
      </>)}

      {/* A combined board: the ROM board's section after the drives (the same component a ROM board's card uses; never
          linked to another board, so no floppies). */}
      {drive && rom && <RomBoardCard device={device} now={now} />}
    </article>
  );
}
