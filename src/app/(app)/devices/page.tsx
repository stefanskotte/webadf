import { uploadSummaries } from '@/lib/amiga-uploads';
import { cardUploadLine } from '@/lib/from-amiga-ui';
import { nowMs } from '@/lib/clock';
import { getDb } from '@/db';
import { sendSummaries } from '@/lib/transfers';
import { listSendTargets } from '@/lib/send-targets';
import { cardSendLine, receiverRunning } from '@/lib/send-ui';
import { requireOrg } from '@/lib/session';
import { getUserPrefs } from '@/lib/user-prefs';
import { listDevices } from '@/lib/queries';
import { listReleases } from '@/lib/firmware-releases';
import { firmwareState, countBehind, buildRegistry } from '@/lib/firmware-state';
import { refuseTarget } from '@/lib/firmware-update-rules';
import { isTestBuild } from '@/lib/firmware-github-release';
import { decideRomOffer, type RomOffer } from '@/lib/rom/fw-offer-rules';
import { offerProductOfDevice, productOfDevice } from '@/lib/firmware-product';
import { isRomOnly } from '@/lib/device-kind';
import { isOnline } from '@/lib/device-state';
import { readNextForDevices, nextInfo } from '@/lib/next-disk';
import { listNextCardWriters } from '@/lib/nfc/store';
import { HelpTip } from '@/components/help/help-tip';
import { PageHeader } from '@/components/shell/page-header';
import { DeviceList } from '@/components/devices/device-list';
import { PairButton } from '@/components/devices/pair-button';
import { PairingProvider } from '@/components/devices/pairing';
import { PairingGuideButton, PairingGuideDialog, PairingPanel } from '@/components/devices/pairing-guide';
import { FobButton } from '@/components/nfc/fob-button';

export default async function DevicesPage() {
  const { orgId, userId } = await requireOrg();
  // One clock for the whole render, so two cards can never disagree about what
  // "now" is and flip each other across the staleness boundary.
  const now = nowMs();
  // Independent reads, so they go together rather than in series.
  // Next-card writers, not every reader: a board before 1.6.0 cannot write one.
  // The user's own skip-password preference decides whether Update asks for
  // the password; the route checks the same preference again, so this only
  // shapes the dialog.
  // Four firmware lines (firmware-product.ts): a floppy is measured against the WiFiFloppy's releases, a ROM board
  // against wifirom's, a combined board against its own board's (combo, combo-revd), never another's.
  const [devices, releases, romReleases, comboReleases, comboRevdReleases, writers, prefs] = await Promise.all([
    listDevices(orgId, { withRomBoards: true }), listReleases(orgId, 'floppy'), listReleases(orgId, 'rom'),
    listReleases(orgId, 'combo'), listReleases(orgId, 'combo-revd'), listNextCardWriters(orgId), getUserPrefs(userId),
  ]);

  const online = devices.filter((d) => isOnline(d.lastSeenAt, now)).length;

  // The same next-disk verdict the drive chips render (multi-disk plan R3),
  // computed once here and handed down by device id rather than per card.
  const nexts = await readNextForDevices(orgId, devices);
  const nextById = Object.fromEntries(
    devices.map((d) => [d.id, nextInfo(nexts.get(d.id), d.preloadSha256, d.preloadState)]),
  );

  // The card's send line (spec §4): what waits or happened lately, and whether Transfer runs, per sending board.
  const [sendTargets, summaries] = await Promise.all([listSendTargets(getDb(), orgId, now), sendSummaries(getDb(), orgId, new Date(now))]);
  const sendLineById = Object.fromEntries(sendTargets.map((t) => {
    const s = summaries[t.id];
    return [t.id, cardSendLine(s, receiverRunning(t, (s?.sending ?? 0) > 0, now))];
  }));

  // Whether Transfer runs on the Amiga, per sending board (spec §7): the same verdict the send line is built from.
  const transferById: Record<string, { running: boolean }> = Object.fromEntries(sendTargets.map((t) => [
    t.id, { running: receiverRunning(t, (summaries[t.id]?.sending ?? 0) > 0, now) },
  ]));

  // Uploads from the Amiga (spec 2026-10-18 §4, §8): files stored within 24 h, or the update a Network board needs.
  const uploads = await uploadSummaries(getDb(), orgId, new Date(now));
  const uploadLineById = Object.fromEntries(devices.map((d) => [d.id,
    cardUploadLine(uploads[d.id], d.firmwareVersion, d.secondDriveReported === 'net')]));

  // The registry is indexed ONCE and shared, so "which release is newest" is
  // computed in exactly one place -- the notice and the cards cannot disagree
  // about it, and the per-device step is a map lookup rather than three walks
  // of the whole release list.
  const registry = buildRegistry(releases);
  const romRegistry = buildRegistry(romReleases);
  const comboRegistry = buildRegistry(comboReleases);
  const comboRevdRegistry = buildRegistry(comboRevdReleases);
  const registries = { floppy: registry, rom: romRegistry, combo: comboRegistry, 'combo-revd': comboRevdRegistry };
  const regOf = (d: { kind: string; board: string | null }) => registries[productOfDevice(d.kind, d.board)];
  const states = devices.map((d) => firmwareState(d.firmwareVersion, regOf(d)));
  // The banner is the floppy line's (it names the WiFiFloppy's newest release): a ROM board behind updates itself
  // (src/lib/rom/fw-offer-rules.ts), and a combined board's card offers its own line's release.
  const floppyStates = states.filter((_, i) => productOfDevice(devices[i].kind) === 'floppy');
  const behind = countBehind(floppyStates);
  // True when any release a BEHIND device is missing is a security release --
  // not merely when the newest one is. A security release followed by an
  // ordinary one must not go quiet for the boards still missing the fix.
  const securityPending = floppyStates.some((s) => s.kind === 'behind' && s.securityPending);

  // A ROM board is offered the newest real wifirom release by itself, so it has no Update button -- except for a TEST
  // build, which only a bench org sees and only a request sends: then its card offers "Update to <test>".
  const romTarget = romRegistry.latest && isTestBuild(romRegistry.latest.notes) ? romRegistry.latest : null;
  // What the server's automatic offer will do for each ROM board (the same rule, fw-offer-rules.ts): the card says it.
  const romOfferById: Record<string, RomOffer> = Object.fromEntries(devices.filter((d) => isRomOnly(d.kind))
    .map((d) => [d.id, decideRomOffer(d, romRegistry, now)]));

  // Computed HERE, with the same refuseTarget the batch route rejects with, so
  // the UI can never offer a checkbox for something the server would refuse.
  // A board that cannot update gets no control at all rather than a dead one.
  const selectableIds = devices.filter((d) => {
    if (offerProductOfDevice(d.kind, d.board) === null) return false;   // a combined board that hasn't said its board
    const target = isRomOnly(d.kind) ? romTarget : regOf(d).latest;
    return target !== null && refuseTarget(d, target, regOf(d)) === null;
  }).map((d) => d.id);

  return (
    <PairingProvider>
      <PageHeader
        size="lg"
        eyebrow="Hardware"
        title="Devices"
        help="boards"
        subtitle={`${devices.length} paired · ${online} online · long-poll every 25 s`}
        actions={(
          // Below sm the head's actions stack under the subtitle, full width and one line each (C7 spec §6.1); from sm
          // a row, as before. The "?" stays beside the first.
          <div className="flex w-full flex-col items-stretch gap-2 sm:w-auto sm:flex-row sm:items-center">
            {writers.length > 0 && (
              <div className="flex items-center gap-2">
                <FobButton mode="next" testId="write-next-card" title="Next-disk card" disks={[]} devices={writers} />
                <span style={{ color: 'var(--muted)' }}><HelpTip topic="nfc" /></span>
              </div>
            )}
            <PairingGuideButton />
            <PairButton />
          </div>
        )}
      />
      <div className="flex flex-col gap-6 px-4 pb-10 sm:px-7">
        <PairingPanel />
        <DeviceList devices={devices} now={now} states={states}
                    selectableIds={selectableIds} latest={registry.latest} romTarget={romTarget} comboLatest={comboRegistry.latest} comboRevdLatest={comboRevdRegistry.latest} romOfferById={romOfferById} behind={behind} security={securityPending}
                    nextById={nextById} sendLineById={sendLineById} transferById={transferById} uploadLineById={uploadLineById}
                    skipPassword={prefs.firmware.skipPassword} />
      </div>
      <PairingGuideDialog />
    </PairingProvider>
  );
}
