/**
 * Before a deploy: the pinned network driver disk (PAULANET_DISK_SHA256) must be in the disk store (2026-11-30 incident:
 * a deploy pinned a disk never uploaded; floppies in Network mode sat at "Driver disk: loading"). Runs in `pnpm build`
 * and fails it on a Vercel production build when the store says the disk is missing; elsewhere (a local or preview
 * build), and when the store can't be asked, it only warns. Older driver disks missing are warnings (still served if
 * stored: driver-disk-store.ts falls back to the newest one held). By hand:
 *   pnpm exec dotenv -e .env.local -- tsx scripts/paulanet-disk-check.ts
 */
import { diskStore } from '@/lib/storage';
import { PAULANET_DISK_OLDER, PAULANET_DISK_SHA256 } from '@/lib/paulanet-disk';

async function main(): Promise<number> {
  const strict = process.env.VERCEL_ENV === 'production' || process.argv.includes('--strict');
  let have;
  try {
    have = await diskStore.stat(PAULANET_DISK_SHA256);
  } catch (e) {
    console.warn(`paulanet-disk-check: could not ask the disk store (${e instanceof Error ? e.message : e}): not checked`);
    return 0;
  }
  if (!have) {
    const msg = `paulanet-disk-check: the pinned driver disk ${PAULANET_DISK_SHA256} is NOT in the disk store -- upload it first:\n` +
      '  tools/paulanet-disk/build.sh /tmp/PaulaNET.adf\n' +
      '  pnpm exec dotenv -e .env.local -- tsx scripts/paulanet-disk-upload.ts /tmp/PaulaNET.adf';
    console.error(msg);
    return strict ? 1 : 0;
  }
  console.log(`paulanet-disk-check: ${PAULANET_DISK_SHA256} stored (${have.sizeBytes} B)`);
  for (const sha of PAULANET_DISK_OLDER) {
    try { if (!(await diskStore.stat(sha))) console.warn(`paulanet-disk-check: older driver disk ${sha} not stored`); } catch { /* (asked above) */ }
  }
  return 0;
}
main().then((rc) => process.exit(rc), (e) => { console.error(e); process.exit(0); });
