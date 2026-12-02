import { listReleases } from '@/lib/firmware-releases';
import { listDevices } from '@/lib/queries';
import { buildRegistry, firmwareState, countBehind, type ReleaseRef } from '@/lib/firmware-state';
import { productOfDevice } from '@/lib/firmware-product';

/**
 * The newest WiFiFloppy release this org may install and how many of its boards are behind their own line -- the
 * SAME registries the Devices page builds, so the two pages cannot disagree (TEST builds only for
 * FIRMWARE_BENCH_ORGS, via listReleases). A ROM board is measured against wifirom's line and a combined board against
 * its own (combo), never the floppy's.
 */
export async function firmwareSummary(orgId: string): Promise<{ latest: ReleaseRef | null; boards: number; behind: number }> {
  const [floppy, rom, combo, comboRevd, devices] = await Promise.all([
    listReleases(orgId, 'floppy'), listReleases(orgId, 'rom'), listReleases(orgId, 'combo'),
    listReleases(orgId, 'combo-revd'), listDevices(orgId, { withRomBoards: true }),
  ]);
  const registry = {
    floppy: buildRegistry(floppy), rom: buildRegistry(rom), combo: buildRegistry(combo), 'combo-revd': buildRegistry(comboRevd),
  };
  const states = devices.map((d) => firmwareState(d.firmwareVersion, registry[productOfDevice(d.kind, d.board)]));
  return { latest: registry.floppy.latest, boards: devices.length, behind: countBehind(states) };
}
