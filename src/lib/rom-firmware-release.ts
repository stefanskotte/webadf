// `pnpm firmware:publish --product rom` (wifirom OTA plan, Task 5): the pure checks and the GitHub release plan for
// wifirom's line. scripts/firmware-release.ts does the I/O; the floppy's line keeps firmware-manifest.ts and
// firmware-github-release.ts. Same signing key and manifest (webadf-fw-v1) as the floppy: the board verifies it with
// the floppy's fw_verify.c, compiled in place.
//
// The release image is the main board's TBYB OTA image, wifirom_main.bin. It carries the adapter's TBYB image as data
// (one version covers both, build-enforced), so it holds TWO picobin IMAGE_DEFs: the checks here follow the main
// image's own block loop (the first block in its first 4 KB, then its links: what the boot ROM reads), never a scan of
// the whole file for an image header, which would find the adapter's (Task 3's make_install_uf2.py lesson).
import { FIRMWARE_MAX_BYTES, picobinBlockLoop, refuseReleaseImage } from '@/lib/firmware-manifest';
import { isTestBuild, type GithubReleaseInput } from '@/lib/firmware-github-release';
import { semverOf, identifiesItsSource } from '@/lib/firmware-version';

/** Where the wifirom builds put their files, relative to the repo root. */
export const ROM_BUILD = {
  /** The main board's build (it builds the adapter too, in its adapter/ folder: the image it embeds). */
  dir: 'wifi-rom/firmware/mainboard/build',
  versionFile: 'wifi-rom/firmware/VERSION',
  header: 'wifi-rom/firmware/mainboard/build/generated/wifirom_version.h',
  /** The release image: TBYB, hashed, signed, the only file the registry ever takes. */
  bin: 'wifi-rom/firmware/mainboard/build/wifirom_main.bin',
  /** The first install's image (not TBYB) and its drag-and-drop UF2 (partition table + image): GitHub only. */
  installBin: 'wifi-rom/firmware/mainboard/build/wifirom_main_install.bin',
  installUf2: 'wifi-rom/firmware/mainboard/build/wifirom-main-install.uf2',
  ptUf2: 'wifi-rom/firmware/mainboard/build/wifirom_main_pt.uf2',
  /** The adapter's TBYB update image the main board carries (the main board build's own adapter build). */
  adapterBin: 'wifi-rom/firmware/mainboard/build/adapter/romserve.bin',
  /** The adapter's first install over SWD (tools/swd.sh install): its own build, not TBYB, and its partition table. */
  adapterInstallBin: 'wifi-rom/firmware/adapter/build/romserve_install.bin',
  adapterPtBin: 'wifi-rom/firmware/adapter/build/romserve_pt.bin',
} as const;

/** The release image's file name: the only one the registry takes for wifirom (and the manifest's `file`). */
export const ROM_RELEASE_FILE = 'wifirom_main.bin';

/** WIFIROM_FW_VERSION from the generated header, or null. */
export function readRomVersionHeader(text: string): string | null {
  return /#define WIFIROM_FW_VERSION "([^"]+)"/.exec(text)?.[1] ?? null;
}

const VERSION_IN_IMAGE = /\d+\.\d+\.\d+\+(?:g[0-9a-f]+(?:-dirty)?|nogit)/g;

/** Every version string the generator can produce (gen_version_header.cmake) found in an image, deduplicated. */
export function versionsInImage(bytes: Buffer): string[] {
  return [...new Set(bytes.toString('latin1').match(VERSION_IN_IMAGE) ?? [])];
}

/**
 * The version to publish is the one the image itself carries, the string the main board compares an offer's version
 * with EXACTLY (and reports). The header names it; the main image must carry that string and no other version string
 * (its own WIFIROM_FW_VERSION and the embedded adapter's ROMSERVE_VERSION, equal by build); the adapter image must be
 * the very one embedded (byte for byte) and of the same version; VERSION must be its semver. A dirty or git-less build
 * is refused (decidePublish refuses it again). Null when it is fine, else why not.
 */
export function refuseRomVersion(v: {
  header: string | null; versionFile: string; mainBin: Buffer; adapterBin: Buffer;
}): string | null {
  const version = v.header;
  if (!version) return 'no WIFIROM_FW_VERSION in the generated header';
  const semver = semverOf(version);
  if (!semver) return `cannot read a semver out of ${version}`;
  if (semver !== v.versionFile.trim()) return `the build's version ${version} is not wifi-rom/firmware/VERSION's ${v.versionFile.trim()}: rebuild`;
  if (!identifiesItsSource(version)) {
    return `${version} is a build of uncommitted changes (or without git): commit wifi-rom/firmware and the floppy sources it uses, then rebuild`;
  }
  const inMain = versionsInImage(v.mainBin);
  if (!inMain.includes(version)) {
    return `${ROM_RELEASE_FILE} does not carry ${version}: the last build probably failed and left an older image; rebuild`;
  }
  const other = inMain.filter((x) => x !== version);
  if (other.length) return `${ROM_RELEASE_FILE} carries another version too (${other.join(', ')}): the adapter it embeds is not this build's`;
  const inAdapter = versionsInImage(v.adapterBin);
  if (inAdapter.length !== 1 || inAdapter[0] !== version) {
    return `romserve.bin is version ${inAdapter.join(', ') || 'unknown'}, not ${version}`;
  }
  if (!v.mainBin.includes(v.adapterBin)) return 'romserve.bin is not the adapter image the main board carries: rebuild the main board';
  return null;
}

/**
 * The adapter's first-install image (its own build, tools/swd.sh install) goes on the release beside the main board's:
 * it must be this version too, or a stale standalone adapter build would ride along. Null when it is.
 */
export function refuseRomAdapterInstall(version: string, adapterInstallBin: Buffer): string | null {
  const v = versionsInImage(adapterInstallBin);
  if (v.length !== 1 || v[0] !== version) {
    return `romserve_install.bin is version ${v.join(', ') || 'unknown'}, not ${version}: rebuild wifi-rom/firmware/adapter`;
  }
  return null;
}

const ITEM_IMAGE_TYPE = 0x42;
const ITEM_HASH_VALUE = 0x4b;
const IMAGE_TYPE_TBYB = 0x8000;

/**
 * The release image's safety properties, from the main image's OWN block loop (picobinBlockLoop) and from picotool's
 * reading of it (which follows the same loop): TBYB (a bad update reverts instead of bricking the board), a hash the
 * boot ROM checks, no bench-only marker, at most 2 MB. Null when it is fine.
 */
export function refuseRomReleaseImage(picotoolInfo: string, bytes: Buffer, notes: string | null): string | null {
  if (bytes.byteLength > FIRMWARE_MAX_BYTES) return `image is ${bytes.byteLength} bytes; the limit is 2 MB`;
  const loop = picobinBlockLoop(bytes);
  if (!loop) return 'could not read the main image\'s picobin block loop';
  const items = loop.flatMap((b) => b.items);
  const types = items.filter((i) => i.type === ITEM_IMAGE_TYPE);
  if (types.length === 0) return 'the main image\'s block loop has no IMAGE_TYPE item';
  if (!types.every((i) => bytes.readUInt16LE(i.offset + 2) & IMAGE_TYPE_TBYB)) {
    return 'the main image is not TBYB (try-before-you-buy): publish wifirom_main.bin, never the install image';
  }
  if (!items.some((i) => i.type === ITEM_HASH_VALUE)) return 'the main image\'s block loop carries no hash for the boot ROM to check';
  return refuseReleaseImage(picotoolInfo, bytes.byteLength, bytes, notes);
}

/** The registry takes wifirom_main.bin and nothing else (never the install image, which has no TBYB). */
export function refuseRomRegistryArtifact(path: string): string | null {
  const name = path.split(/[\\/]/).pop() ?? '';
  if (name !== ROM_RELEASE_FILE) {
    return `only ${ROM_RELEASE_FILE} is ever published to wifirom's line, not ${name}`
      + (/install/i.test(name) ? ' (the install image is USB-only and has no TBYB)' : '');
  }
  return null;
}

/** The release asset name of the main board's drag-and-drop first-install UF2. */
export function romInstallAssetName(semver: string): string {
  return `wifirom-main-install-${semver}.uf2`;
}

export type RomGithubReleasePlan =
  | { publish: false; reason: string }
  | {
      publish: true; tag: string; title: string; body: string; manifest: Record<string, unknown>;
      /** Each asset: the build file (ROM_BUILD key) and the name it has on the release. */
      assets: { from: keyof typeof ROM_BUILD; name: string }[];
    };

/**
 * The GitHub release rom-<semver>: the SAME signed wifirom_main.bin the web app serves over the air and its manifest,
 * the main board's drag-and-drop first-install UF2, and the adapter's files (its update image, carried by the main
 * board anyway, and its first SWD install with the partition table). A TEST build never is one.
 */
export function romGithubReleasePlan(r: GithubReleaseInput): RomGithubReleasePlan {
  if (isTestBuild(r.notes)) return { publish: false, reason: 'TEST build: never published to GitHub' };
  if (!/^\d+\.\d+\.\d+$/.test(r.semver)) return { publish: false, reason: `not a release semver: ${r.semver}` };
  const install = romInstallAssetName(r.semver);
  const body = [
    `wifirom firmware ${r.version} (sequence ${r.sequence}).`,
    '',
    ...(r.notes ? [r.notes, ''] : []),
    `First install of the main board: hold BOOT, plug it into USB, and drag ${install} onto the drive that appears.`,
    'It writes the partition table and this firmware and restarts by itself; its Wi-Fi settings and pairing stay. Later',
    'versions arrive over the air by themselves, and the main board then brings each adapter up to the same version.',
    'An adapter made before over-the-air updates needs one SWD install (wifi-rom/firmware/tools/swd.sh install, with',
    'romserve_install.bin and romserve_pt.bin); after that it updates over the link too.',
    '',
    `wifirom_main.bin is the signed image the web app installs over the air; manifest.json carries its version, sequence,`,
    'size, sha256 and ed25519 signature. romserve.bin is the adapter\'s update image the main board carries inside it.',
    `${install} holds a USB-only build of the same commit without the try-before-you-buy flag; it is never sent over the air.`,
  ].join('\n');
  return {
    publish: true,
    tag: `rom-${r.semver}`,
    title: `WiFiROM firmware ${r.semver}`,
    body,
    assets: [
      { from: 'bin', name: ROM_RELEASE_FILE },
      { from: 'installUf2', name: install },
      { from: 'ptUf2', name: 'wifirom_main_pt.uf2' },
      { from: 'adapterBin', name: 'romserve.bin' },
      { from: 'adapterInstallBin', name: 'romserve_install.bin' },
      { from: 'adapterPtBin', name: 'romserve_pt.bin' },
    ],
    manifest: {
      version: r.version,
      semver: r.semver,
      sequence: r.sequence,
      file: ROM_RELEASE_FILE,
      sha256: r.sha256,
      signature: r.signature,
      signingKeyId: r.signingKeyId,
      signatureFormat: 2,
      notes: r.notes,
      security: r.security,
    },
  };
}
