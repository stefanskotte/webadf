/**
 * Signs and publishes an already-built firmware image (spec §3.4).
 *
 * The version is read out of the GENERATED HEADER, never from an argument, so
 * the published version is by construction the one inside the image. Passing
 * it in would reintroduce exactly the drift this increment removed.
 *
 * It writes to the registry through publishRelease() rather than through an
 * admin HTTP route, because such a route is guarded by a session cookie and
 * there is no honest way to hand a CLI one. This script already needs
 * DATABASE_URL and BLOB_READ_WRITE_TOKEN -- strictly more authority than the
 * route would grant -- so routing through HTTP would add a hop and an auth
 * problem without adding a control.
 *
 * The artifact is the raw `.bin`, not the `.uf2`: picotool reads it directly
 * for the TBYB/hash/debug-command checks (spec D10), and the signature covers
 * a manifest over the same bytes the board downloads and verifies (spec D4),
 * so the published blob and the signed bytes must be identical.
 *
 * Usage:  pnpm firmware:publish [--product floppy|rom|combo] [--board pim726|revd] [--build-dir <dir>] [--notes "..."] [--security] [--dry-run] [--no-github] [--github-only] [--allow-local-storage]
 *
 * --product rom (wifirom OTA plan, Task 5): wifirom's line instead of the WiFiFloppy's (the default). The version is
 * WIFIROM_FW_VERSION, read from the main board's generated header and checked against the image itself and
 * wifi-rom/firmware/VERSION (src/lib/rom-firmware-release.ts refuseRomVersion); the image is the main board's TBYB
 * wifirom_main.bin (checked along its own block loop, never by scanning the file: it embeds the adapter's image);
 * the blob goes to firmware/rom/<version>.bin, the row to product 'rom' (its own sequence), and the GitHub release is
 * rom-<semver> (romGithubReleasePlan). TEST builds ("TEST build" notes) never go to GitHub, as on the floppy's line.
 *
 * --product combo (combined board spec 2026-12-02 §6): the combined board's line. The image is the floppy firmware's
 * own wifi_floppy.bin built with WF_ROM_HOST=ON, so the file name says nothing: it is read from its own build directory
 * (--build-dir, default wifi-floppy/firmware/build-combo, where `pnpm combo:build` puts it), and that directory's
 * CMakeCache.txt must say WF_ROM_HOST=ON (refuseBuildFlavour; a floppy publish refuses a build that says ON). The blob
 * goes to firmware/combo/<version>.bin, the row to product 'combo' (its own sequence), the GitHub release is
 * combo-<semver>. Otherwise every check is the floppy's.
 *
 * --board pim726|revd (with --product combo; default pim726): the combined board's lines are one per board (a wrong
 * image halts and reverts): pim726 is the rev B trial's line 'combo' (build-combo, `pnpm combo:build`), revd rev D's
 * line 'combo-revd' (build-combo-revd, `pnpm combo:build:revd`; blob firmware/combo-revd/<version>.bin, GitHub
 * combo-revd-<semver>). The build's CMakeCache.txt must say that board (WF_BOARD; refuseBuildFlavour). Both lines count
 * the floppy's one sequence. --product combo-revd is the same as --product combo --board revd.
 *
 * --build-dir: the floppy firmware's CMake build directory to publish from (floppy and combo only).
 *
 * --allow-local-storage: publish even though file storage resolves to local disk
 * (no BLOB_READ_WRITE_TOKEN). Only a self-hoster publishing into their own
 * instance wants this; without the flag the script refuses, because the row
 * would land in DATABASE_URL's registry while the image landed in this
 * machine's ./data/blobs -- a release no board could download.
 *
 * After a release is recorded it is also published as the GitHub release fw-<semver>
 * with the SAME signed wifi_floppy.bin and its manifest (src/lib/firmware-github-release.ts); TEST builds never
 * are. The release also carries wifi-floppy-install-<semver>.uf2, the single
 * drag-and-drop first-install file: the same commit built WITHOUT TBYB, so it is
 * USB-only and never goes to the registry (refuseRegistryArtifact). --github-only (re)attaches an already-published version's files, checked
 * byte-for-byte against the registry; --no-github skips the GitHub step.
 */
import { execFileSync } from 'node:child_process';
import { createHash, createPrivateKey, createPublicKey, sign as edSign } from 'node:crypto';
import { readFileSync, existsSync, statSync, writeFileSync, mkdtempSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join, resolve } from 'node:path';
import { parseArgs } from 'node:util';
import { and, eq } from 'drizzle-orm';
import { getDb } from '@/db';
import { user } from '@/db/schema/auth';
import { firmwareStore, storageLabel } from '@/lib/storage';
import { publishRelease, readExistingReleases, readSpaceSequences } from '@/lib/firmware-releases';
import { decidePublish, PublishRefused } from '@/lib/firmware-publish-rules';
import {
  firmwareManifest, refuseReleaseImage, refuseRegistryArtifact, refuseInstallImage, refuseInstallImageMismatch,
} from '@/lib/firmware-manifest';
import { isAllowed, parseAllowlist } from '@/lib/superadmin-allowlist';
import { semverOf } from '@/lib/firmware-version';
import { firmwareReleases } from '@/db/schema/firmware';
import {
  githubReleasePlan, assertSameBytes, checkInstallUf2, INSTALL_UF2_BUILD_NAME, type GithubReleaseInput,
} from '@/lib/firmware-github-release';
import { signingKeyId, PRIVATE_KEY_PATH } from './firmware-signing-key';
import {
  COMBO_BOARDS, comboProduct, isComboProduct, parseProduct, refuseBuildFlavour, releaseBlobPath,
  type ComboBoard, type FirmwareProduct,
} from '@/lib/firmware-product';
import {
  ROM_BUILD, readRomVersionHeader, refuseRomVersion, refuseRomReleaseImage, refuseRomRegistryArtifact,
  refuseRomAdapterInstall, romGithubReleasePlan,
} from '@/lib/rom-firmware-release';

const repoRoot = process.cwd();

function die(msg: string): never {
  console.error(msg);
  process.exit(1);
}

// parseArgs rather than scanning argv by hand: it rejects an unknown flag
// (a typo in --dry-run would otherwise do a REAL publish) and rejects
// `--notes` with no value instead of silently swallowing the next flag as
// the note text.
let args;
try {
  ({ values: args } = parseArgs({
    options: {
      product: { type: 'string', default: 'floppy' },
      board: { type: 'string' },
      'build-dir': { type: 'string' },
      notes: { type: 'string' },
      security: { type: 'boolean', default: false },
      'dry-run': { type: 'boolean', default: false },
      'no-github': { type: 'boolean', default: false },
      'github-only': { type: 'boolean', default: false },
      'allow-local-storage': { type: 'boolean', default: false },
    },
    strict: true,
  }));
} catch (e) {
  die(`${(e as Error).message}\n\nUsage: pnpm firmware:publish [--product floppy|rom|combo] [--board pim726|revd] [--build-dir <dir>] [--notes "..."] [--security] [--dry-run] [--no-github] [--github-only] [--allow-local-storage]`);
}
const asked = parseProduct(args.product) ?? die(`--product must be floppy, rom or combo, not ${args.product}`);
if (args.board !== undefined && !isComboProduct(asked)) die('--board is for the combined board (--product combo).');
if (args.board !== undefined && !(COMBO_BOARDS as readonly string[]).includes(args.board)) {
  die(`--board must be ${COMBO_BOARDS.join(' or ')}, not ${args.board}`);
}
const product: FirmwareProduct = isComboProduct(asked) && args.board !== undefined ? comboProduct(args.board as ComboBoard) : asked;
if (asked === 'combo-revd' && product !== 'combo-revd') die("--product combo-revd is rev D's line: --board revd or none.");
const rom = product === 'rom';
const combo = isComboProduct(product);
const at = (p: string) => join(repoRoot, p);
if (rom && args['build-dir']) die('--build-dir is for the floppy firmware (--product floppy or combo), not wifirom.');
// The line's files. The floppy's are where they always were; the combined board's are the same project's, built with
// WF_ROM_HOST=ON into a directory of their own.
const buildDir = rom ? at(ROM_BUILD.dir)
  : args['build-dir'] ? resolve(repoRoot, args['build-dir'])
  : at(product === 'combo-revd' ? 'wifi-floppy/firmware/build-combo-revd' : combo ? 'wifi-floppy/firmware/build-combo' : 'wifi-floppy/firmware/build');
const headerPath = rom ? at(ROM_BUILD.header) : join(buildDir, 'generated/wifi_floppy_version.h');
const binPath = rom ? at(ROM_BUILD.bin) : join(buildDir, 'wifi_floppy.bin');
// The first-install image (non-TBYB) and the UF2 that carries it: GitHub only.
const installBinPath = rom ? at(ROM_BUILD.installBin) : join(buildDir, 'wifi_floppy_install.bin');
const installUf2Path = rom ? at(ROM_BUILD.installUf2) : join(buildDir, INSTALL_UF2_BUILD_NAME);
const buildHint = rom ? 'pnpm wifirom:build' : product === 'combo-revd' ? 'pnpm combo:build:revd' : combo ? 'pnpm combo:build' : 'pnpm firmware:build';
console.log(`product   ${product}`);
if (!rom) {
  // Which flavour this build directory holds (the images share one file name): refused before anything else is read.
  console.log(`build     ${buildDir}`);
  const cachePath = join(buildDir, 'CMakeCache.txt');
  const flavour = refuseBuildFlavour(isComboProduct(product) ? product : 'floppy', existsSync(cachePath) ? readFileSync(cachePath, 'utf8') : null);
  if (flavour) die(`Publish refused: ${flavour} (${buildDir}).`);
}
const dryRun = args['dry-run'] ?? false;
const notes = args.notes ?? null;
const security = args.security ?? false;
const noGithub = args['no-github'] ?? false;
const githubOnly = args['github-only'] ?? false;
const allowLocalStorage = args['allow-local-storage'] ?? false;

// 0. Where the image would go -- checked before anything else, and before any
//    database call. Before file storage became pluggable, a missing
//    BLOB_READ_WRITE_TOKEN made the SDK throw; now it selects local disk, so
//    the refusal has to be explicit here.
const storage = storageLabel();
console.log(`storage   ${storage}`);
if (storage === 'Local disk' && !allowLocalStorage) {
  die(
    'File storage is Local disk (BLOB_READ_WRITE_TOKEN is not set): the image would be written to this\n'
    + "machine's ./data/blobs while the release row goes to DATABASE_URL's registry. Set the token, or pass\n"
    + '--allow-local-storage if you are publishing into your own self-hosted instance.',
  );
}

// 1. Read the version from the image's own header.
//
// The git work tree is NOT checked here. The generator already bakes -dirty
// into the version when the FIRMWARE sources are dirty, and decidePublish
// refuses that string -- whereas a repo-wide `git status` would refuse a
// perfectly clean, correctly-versioned image because an unrelated web-app file
// had moved.
if (!existsSync(headerPath)) {
  die(`No generated header at ${headerPath}.\nRun ${buildHint} first.`);
}
const headerText = readFileSync(headerPath, 'utf8');
const headerVersion = rom ? readRomVersionHeader(headerText) : /#define WF_FIRMWARE_VERSION "([^"]+)"/.exec(headerText)?.[1];
if (!headerVersion) die(`Could not read ${rom ? 'WIFIROM_FW_VERSION' : 'WF_FIRMWARE_VERSION'} from ${headerPath}.`);
const version: string = headerVersion;
const semver = semverOf(version);
if (!semver) die(`Cannot read a semver out of ${version}.`);

// 2. The artifact must be the image this header describes.
//
// The version header is regenerated BEFORE compilation (it is an ALL target
// the executable depends on), so a build that fails after that point leaves a
// NEW header beside the PREVIOUS successful .bin. Publishing then records the
// new version against the old image's digest -- a version that does not match
// its image, which is the whole class of lie this increment removes. The
// version string is embedded in the image, so the check is exact rather than
// a timestamp heuristic.
if (!existsSync(binPath)) die(`No artifact at ${binPath}.\nRun ${buildHint} first.`);
const bytes = readFileSync(binPath);
if (rom) {
  // wifirom: the version is the image's own (and the embedded adapter's, the same), and VERSION's semver.
  const adapterPath = at(ROM_BUILD.adapterBin);
  if (!existsSync(adapterPath)) die(`No adapter image at ${adapterPath}.\nBuild the main board (it builds the adapter it carries).`);
  const versionRefusal = refuseRomVersion({
    header: version, versionFile: readFileSync(at(ROM_BUILD.versionFile), 'utf8'), mainBin: bytes, adapterBin: readFileSync(adapterPath),
  });
  if (versionRefusal) die(`Publish refused: ${versionRefusal}`);
}
if (!bytes.includes(Buffer.from(version, 'ascii'))) {
  die(
    `${binPath} does not contain the version ${version} from the generated header.\n`
    + `The header is regenerated before compilation, so this usually means the last\n`
    + `build FAILED and left the previous image in place. Re-run ${buildHint}\n`
    + `and check it succeeds.`,
  );
}

// picotool reads the image itself for the safety properties a build cannot
// otherwise be trusted to have (spec D10): TBYB (so a bad update reverts
// rather than bricking the board), a hash for the boot ROM to check, and no
// debug-only firmware command compiled in.
let info: string;
try {
  info = execFileSync('picotool', ['info', '-a', binPath, '-t', 'bin'], { encoding: 'utf8' });
} catch (e) {
  die(`picotool not found or failed: ${(e as Error).message} — install picotool 2.x (brew install picotool)`);
}
const refusal = rom ? refuseRomReleaseImage(info, bytes, notes) : refuseReleaseImage(info, bytes.byteLength, bytes, notes);
if (refusal) die(`Publish refused: ${refusal}`);

if (statSync(binPath).mtimeMs < statSync(headerPath).mtimeMs) {
  die(`${binPath} is older than the generated header. Re-run ${buildHint}.`);
}
const sha256 = createHash('sha256').update(bytes).digest('hex');

// The registry (and so every board's OTA) only ever takes wifi_floppy.bin --
// never wifi_floppy_install.bin, which has no TBYB. refuseReleaseImage above
// already refuses a non-TBYB image; this guards the path itself too.
const registryRefusal = rom ? refuseRomRegistryArtifact(binPath) : refuseRegistryArtifact(binPath);
if (registryRefusal) die(`Publish refused: ${registryRefusal}`);

// Checked up front (unless GitHub is skipped), so a missing or stale install
// UF2 stops the run before anything is signed or recorded.
if (!noGithub) {
  const installRefusal = installArtifactsRefusal(version);
  if (installRefusal) die(`Publish refused: ${installRefusal}\nRun ${buildHint}, or pass --no-github.`);
}

// --github-only: attach an ALREADY-published version's files to its GitHub
// release. Nothing is signed or recorded; the registry row supplies the
// signature, and the built .bin must be byte-identical to the published one.
if (githubOnly) {
  const [row] = await getDb().select().from(firmwareReleases)
    .where(and(eq(firmwareReleases.product, product), eq(firmwareReleases.version, version))).limit(1);
  if (!row) die(`${version} is not in the registry; publish it first.`);
  try { assertSameBytes(row.sha256, sha256); } catch (e) { die((e as Error).message); }
  publishToGithub({
    version, semver, sequence: row.sequence, sha256, signature: row.signature,
    signingKeyId: row.signingKeyId, notes: row.notes, security: row.security,
  });
  process.exit(0);
}

// 3. Load the signing key. An absent key stops the publish here -- before
//    anything else runs -- and it never falls back to publishing unsigned,
//    because a registry with a mix of signed and unsigned rows cannot be
//    checked by increment 2 at all. The manifest itself is signed later, once
//    `sequence` is known (spec D4: the signature covers the sequence).
if (!existsSync(PRIVATE_KEY_PATH)) {
  die(`No signing key at ${PRIVATE_KEY_PATH}.\nRun pnpm firmware:keygen first.`);
}
const key = createPrivateKey(readFileSync(PRIVATE_KEY_PATH));
const keyId = signingKeyId(createPublicKey(key));

const blobPath = releaseBlobPath(product, version);

console.log(`version   ${version}`);
console.log(`semver    ${semver}`);
console.log(`sha256    ${sha256}`);
console.log(`size      ${bytes.byteLength} bytes`);
console.log(`blob      ${blobPath}`);
console.log(`notes     ${notes ?? '(none)'}`);
if (security) console.log('security  YES');

// 4. Decide BEFORE uploading anything.
//
// The upload used to come first, which meant every refusal left an orphaned
// blob at a path `allowOverwrite: false` would not let a retry re-use -- so a
// fixable refusal permanently wedged that version, which is derived from the
// commit hash and cannot be chosen. Deciding first also makes --dry-run able
// to report the refusal the real publish would hit, which is the entire point
// of a dry run.
const existing = await readExistingReleases(product);
// The floppy's and the combined board's lines count one sequence (sequenceSpace: one board moves between them and keeps
// one installed sequence); wifirom's its own.
const space = await readSpaceSequences(product);
let sequence: number;
try {
  sequence = decidePublish(existing, { version, semver }, space);
} catch (e) {
  if (e instanceof PublishRefused) die(`\nPublish refused: ${e.detail ?? e.reason}`);
  throw e;
}
console.log(`sequence  ${sequence}`);

// The manifest, not the bare digest, is what the board verifies (spec D4):
// binding the sequence into the signed bytes is what makes the board's own
// anti-rollback check (readFirmwareInstruction's `sequence`) trustworthy even
// if the server were compromised.
const manifest = firmwareManifest({ version, sequence, sha256, sizeBytes: bytes.byteLength });
const signature = edSign(null, Buffer.from(manifest, 'ascii'), key).toString('base64');
console.log(`signature ${signature.slice(0, 16)}... (${keyId})`);

if (dryRun) {
  console.log('\n--dry-run: nothing uploaded, nothing recorded.');
  process.exit(0);
}

// 5. Whose publish this is. Recorded so the admin list can say who shipped a
//    release. There is no session here, so it comes from the allowlist -- and
//    is looked up lowercased, because isAllowed() compares lowercased while
//    better-auth stores the address as the user typed it.
const admins = parseAllowlist(process.env.SUPERADMIN_EMAILS);
if (admins.length === 0) die('SUPERADMIN_EMAILS is not set; refusing to publish anonymously.');
const email = process.env.WEBADF_PUBLISHER?.trim().toLowerCase() ?? admins[0];
if (!isAllowed(email, process.env.SUPERADMIN_EMAILS)) {
  die(`${email} is not in SUPERADMIN_EMAILS.`);
}
if (admins.length > 1 && !process.env.WEBADF_PUBLISHER) {
  console.warn(
    `\nNote: SUPERADMIN_EMAILS lists ${admins.length} addresses; attributing this release to`
    + ` ${email}.\nSet WEBADF_PUBLISHER to record a different one.`,
  );
}
const rows = await getDb().select({ id: user.id }).from(user).where(eq(user.email, email));
if (rows.length === 0) die(`No user row for ${email}; sign in once before publishing.`);
const userId = rows[0].id;

// 6. Upload, then record. This order matters for the crash case: an orphaned
//    blob is recoverable, whereas a registry row pointing at nothing is an
//    image increment 2 would try to flash. A blob already present is reused
//    ONLY when its content matches this build's digest -- it is then
//    genuinely content this script uploaded on an earlier attempt, and
//    refusing forever would strand the version. Without the digest check, a
//    blob left behind by an earlier attempt (the sequence-moved refusal below
//    fires AFTER this upload, so a retry is the expected path) would be
//    reused unchecked while a REBUILD in between -- which embeds a new build
//    date -- changed the bytes: the manifest signed above covers the new
//    bytes, but the object a board would download is the old ones. A release
//    no board could ever verify.
const already = await firmwareStore.stat(blobPath).catch(() => null);
if (!already) {
  await firmwareStore.put(blobPath, bytes, { overwrite: false });
} else {
  // Read through the same store the download route serves from, rather than
  // trusting `head`'s size/etag -- the content itself is what has to match.
  const existingBytes = await firmwareStore.read(blobPath);
  if (!existingBytes) {
    die(`${blobPath} is present in the blob store but could not be read. Delete it and re-run.`);
  }
  const existingSha256 = createHash('sha256').update(existingBytes).digest('hex');
  if (existingSha256 !== sha256) {
    die(
      `${blobPath} already exists in the blob store but its content does not match this build\n`
      + `(stored sha256 ${existingSha256}, built sha256 ${sha256}). It is very likely left over\n`
      + `from an earlier, differently-built attempt. Delete ${blobPath} from the blob store and re-run.`,
    );
  }
  console.log('blob already present from an earlier attempt, with matching content; reusing it.');
}

try {
  const published = await publishRelease(
    {
      product, version, semver, sha256, sizeBytes: bytes.byteLength, blobPath, signature, signingKeyId: keyId, notes,
      security, signatureFormat: 2,
    },
    userId,
    sequence,
  );
  console.log(`\nPublished ${version} as sequence ${published.sequence}.`);
  if (noGithub) console.log('GitHub release skipped (--no-github).');
  else {
    // The registry is the source of truth; a GitHub failure is reported, not
    // fatal -- `pnpm firmware:publish --github-only` repairs it afterwards.
    try {
      publishToGithub({ version, semver, sequence: published.sequence, sha256, signature, signingKeyId: keyId, notes, security });
    } catch (e) {
      console.error(`GitHub release NOT published: ${(e as Error).message}\nRepair with: pnpm firmware:publish${product === 'floppy' ? '' : ` --product ${product}`}${args['build-dir'] ? ` --build-dir ${args['build-dir']}` : ''} --github-only`);
    }
  }
} catch (e) {
  if (e instanceof PublishRefused) die(`\nPublish refused: ${e.detail ?? e.reason}`);
  throw e;
}

// GitHub: the same signed wifi_floppy.bin the web app serves, plus the USB files (src/lib/firmware-github-release.ts).
// wifirom's: wifirom_main.bin and the main board's and adapter's install files (src/lib/rom-firmware-release.ts).
function publishToGithub(r: GithubReleaseInput): void {
  if (rom) { publishRomToGithub(r); return; }
  const plan = githubReleasePlan(r, isComboProduct(product) ? product : 'floppy');
  if (!plan.publish) { console.log(`GitHub release skipped: ${plan.reason}`); return; }
  const files = ['wifi_floppy.bin', 'wifi_floppy.uf2', 'wifi_floppy_pt.uf2'].map((f) => join(buildDir, f));
  for (const f of files) if (!existsSync(f)) throw new Error(`missing ${f}`);
  const installRefusal = installArtifactsRefusal(r.version);
  if (installRefusal) throw new Error(installRefusal);
  const tmp = mkdtempSync(join(tmpdir(), 'wf-gh-'));
  const manifestPath = join(tmp, 'manifest.json');
  writeFileSync(manifestPath, JSON.stringify(plan.manifest, null, 2) + '\n');
  // The single drag-and-drop first-install file, named by semver.
  const installAsset = join(tmp, plan.installAsset);
  writeFileSync(installAsset, readFileSync(installUf2Path));
  const assets = [...files, installAsset, manifestPath];
  // The release points at the build's own commit (the g<hash> in the version).
  const short = /\+g([0-9a-f]+)$/.exec(r.version)?.[1];
  const commit = short ? execFileSync('git', ['rev-parse', short], { encoding: 'utf8' }).trim() : 'master';
  const gh = (a: string[]) => execFileSync('gh', a, { stdio: ['ignore', 'pipe', 'pipe'], encoding: 'utf8' });
  let exists = true;
  try { gh(['release', 'view', plan.tag]); } catch { exists = false; }
  // A combined board's release never becomes the repo's "Latest" (plan.latest): that is the floppy's download.
  const latest = plan.latest ? [] : ['--latest=false'];
  if (exists) {
    gh(['release', 'edit', plan.tag, '--title', plan.title, '--notes', plan.body, ...latest]);
    gh(['release', 'upload', plan.tag, ...assets, '--clobber']);
  } else {
    gh(['release', 'create', plan.tag, ...assets, '--target', commit, '--title', plan.title, '--notes', plan.body, ...latest]);
  }
  console.log(`GitHub release ${plan.tag} ${exists ? 'updated' : 'created'} with the published files.`);
}

function publishRomToGithub(r: GithubReleaseInput): void {
  const plan = romGithubReleasePlan(r);
  if (!plan.publish) { console.log(`GitHub release skipped: ${plan.reason}`); return; }
  const installRefusal = installArtifactsRefusal(r.version);
  if (installRefusal) throw new Error(installRefusal);
  const tmp = mkdtempSync(join(tmpdir(), 'wr-gh-'));
  const assets: string[] = [];
  for (const a of plan.assets) {
    const src = at(ROM_BUILD[a.from]);
    if (!existsSync(src)) throw new Error(`missing ${src}`);
    // Every asset under its release name, copied (a rename of the build's file would break the next build).
    const out = join(tmp, a.name);
    writeFileSync(out, readFileSync(src));
    assets.push(out);
  }
  const manifestPath = join(tmp, 'manifest.json');
  writeFileSync(manifestPath, JSON.stringify(plan.manifest, null, 2) + '\n');
  assets.push(manifestPath);
  const short = /\+g([0-9a-f]+)$/.exec(r.version)?.[1];
  const commit = short ? execFileSync('git', ['rev-parse', short], { encoding: 'utf8' }).trim() : 'master';
  const gh = (a: string[]) => execFileSync('gh', a, { stdio: ['ignore', 'pipe', 'pipe'], encoding: 'utf8' });
  let exists = true;
  try { gh(['release', 'view', plan.tag]); } catch { exists = false; }
  if (exists) {
    gh(['release', 'edit', plan.tag, '--title', plan.title, '--notes', plan.body]);
    gh(['release', 'upload', plan.tag, ...assets, '--clobber']);
  } else {
    gh(['release', 'create', plan.tag, ...assets, '--target', commit, '--title', plan.title, '--notes', plan.body]);
  }
  console.log(`GitHub release ${plan.tag} ${exists ? 'updated' : 'created'} with the published files.`);
}

// The first-install UF2 must carry THIS version's non-TBYB image, all in the
// absolute family and clear of the settings sectors. null when it does.
function installArtifactsRefusal(v: string): string | null {
  if (rom) {
    for (const f of [ROM_BUILD.ptUf2, ROM_BUILD.adapterInstallBin, ROM_BUILD.adapterPtBin]) if (!existsSync(at(f))) return `missing ${at(f)}`;
    const adapterRefusal = refuseRomAdapterInstall(v, readFileSync(at(ROM_BUILD.adapterInstallBin)));
    if (adapterRefusal) return adapterRefusal;
  }
  if (!existsSync(installBinPath)) return `missing ${installBinPath}`;
  if (!existsSync(installUf2Path)) return `missing ${installUf2Path}`;
  const installBin = readFileSync(installBinPath);
  if (!installBin.includes(Buffer.from(v, 'ascii'))) return `${installBinPath} is not version ${v}`;
  let installInfo: string;
  try {
    installInfo = execFileSync('picotool', ['info', '-a', installBinPath, '-t', 'bin'], { encoding: 'utf8' });
  } catch (e) {
    return `picotool failed on ${installBinPath}: ${(e as Error).message}`;
  }
  const imageRefusal = refuseInstallImage(installInfo);
  if (imageRefusal) return imageRefusal;
  // Review I1: byte for byte the release image, except the TBYB flag and the
  // hash -- so a stale, debug or DF1-default install image cannot slip through.
  const mismatch = refuseInstallImageMismatch(readFileSync(binPath), installBin);
  if (mismatch) return mismatch;
  const uf2Refusal = checkInstallUf2(readFileSync(installUf2Path), v);
  if (uf2Refusal) return `${installUf2Path}: ${uf2Refusal}`;
  if (statSync(installUf2Path).mtimeMs < statSync(installBinPath).mtimeMs) {
    return `${installUf2Path} is older than ${installBinPath}; re-run ${buildHint}`;
  }
  return null;
}
