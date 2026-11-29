import { describe, it, expect } from 'vitest';
import {
  readRomVersionHeader, refuseRomAdapterInstall, refuseRomRegistryArtifact, refuseRomReleaseImage, refuseRomVersion,
  romGithubReleasePlan, romInstallAssetName, versionsInImage, ROM_RELEASE_FILE,
} from './rom-firmware-release';
import { releaseBlobPath, releaseImageName, releaseTagPrefix } from './firmware-product';
import { decidePublish } from './firmware-publish-rules';

const V = '0.2.1+gabc1234';

/** A picobin block (pico-sdk boot/picobin.h): IMAGE_TYPE (flags), optionally HASH_VALUE, LAST, linking to itself. */
function block(flags: number, hash = true): Buffer {
  const w: number[] = [0xffffded3, 0x42 | (1 << 8) | (flags << 16)];
  if (hash) { w.push(0x4b | (9 << 8)); for (let i = 0; i < 8; i++) w.push(0x11111111 * (i + 1)); }
  const itemWords = w.length - 1;
  w.push(0xff | (itemWords << 8), 0, 0xab123579);   // LAST, link 0 (a loop of one), END
  const b = Buffer.alloc(w.length * 4);
  w.forEach((x, i) => b.writeUInt32LE(x >>> 0, i * 4));
  return b;
}
const TBYB = 0x8000 | 0x1021;
const PLAIN = 0x1021;

/** An image: its block at 0x100 (in the first 4 KB, as the SDK's), its version string, then whatever it embeds. */
function image(flags: number, opts: { version?: string; hash?: boolean; embed?: Buffer } = {}): Buffer {
  const head = Buffer.alloc(0x100);
  return Buffer.concat([head, block(flags, opts.hash ?? true), Buffer.from(`\0${opts.version ?? V}\0`, 'latin1'),
    Buffer.alloc(4096), opts.embed ?? Buffer.alloc(0)]);
}
const adapter = image(TBYB, { version: V });
const mainBin = image(TBYB, { embed: adapter });
const PICOTOOL = ' tbyb:                not bought\n hash:                verified\n';

describe('the version: the image\'s own WIFIROM_FW_VERSION', () => {
  it('reads the generated header', () => {
    expect(readRomVersionHeader(`#pragma once\n#define WIFIROM_FW_VERSION "${V}"\n`)).toBe(V);
    expect(readRomVersionHeader('#define WF_FIRMWARE_VERSION "1.0.0+g1"')).toBeNull();
  });
  it('finds every generator version string in an image', () => {
    expect(versionsInImage(mainBin)).toEqual([V]);
    expect(versionsInImage(Buffer.from('x 0.2.0+g12ab-dirty y 0.2.0+nogit 2.3.0 sdk'))).toEqual(['0.2.0+g12ab-dirty', '0.2.0+nogit']);
  });
  const ok = { header: V, versionFile: '0.2.1\n', mainBin, adapterBin: adapter };
  it('a clean build whose image, adapter and VERSION agree is taken', () => {
    expect(refuseRomVersion(ok)).toBeNull();
  });
  it('refuses a dirty or git-less build', () => {
    const dirty = `${V}-dirty`;
    expect(refuseRomVersion({ ...ok, header: dirty, mainBin: image(TBYB, { version: dirty }) })).toMatch(/uncommitted/);
    expect(refuseRomVersion({ ...ok, header: '0.2.1+nogit' })).toMatch(/uncommitted changes \(or without git\)/);
  });
  it('refuses a version VERSION does not name', () => {
    expect(refuseRomVersion({ ...ok, versionFile: '0.2.0' })).toMatch(/VERSION's 0\.2\.0/);
  });
  it('refuses an image that does not carry the header\'s version (a failed build left the old image)', () => {
    expect(refuseRomVersion({ ...ok, mainBin: image(TBYB, { version: '0.2.0+g01d0000' }) })).toMatch(/does not carry/);
    // Its own version old, the adapter it embeds new: still refused (two versions in one image).
    expect(refuseRomVersion({ ...ok, mainBin: image(TBYB, { version: '0.2.0+g01d0000', embed: adapter }) })).toMatch(/another version too/);
  });
  it('refuses a main image whose embedded adapter is another version', () => {
    const old = image(TBYB, { version: '0.2.0+g01d0000' });
    expect(refuseRomVersion({ ...ok, mainBin: image(TBYB, { embed: old }), adapterBin: old })).toMatch(/another version too/);
  });
  it('refuses an adapter image that is not the one embedded', () => {
    const other = Buffer.concat([image(TBYB, { version: V }), Buffer.from('changed')]);
    expect(refuseRomVersion({ ...ok, adapterBin: other })).toMatch(/not the adapter image the main board carries/);
  });
  it('the adapter\'s SWD install image must be this version', () => {
    expect(refuseRomAdapterInstall(V, image(PLAIN, { version: V }))).toBeNull();
    expect(refuseRomAdapterInstall(V, image(PLAIN, { version: '0.2.0+g01d0000' }))).toMatch(/rebuild wifi-rom\/firmware\/adapter/);
  });
});

describe('the release image: along the main image\'s own block loop', () => {
  it('a TBYB, hashed main image is taken, though the adapter it embeds is not TBYB-checked', () => {
    // The embedded image here is NOT TBYB: a scan of the whole file would find its IMAGE_DEF and refuse.
    expect(refuseRomReleaseImage(PICOTOOL, image(TBYB, { embed: image(PLAIN) }), null)).toBeNull();
  });
  it('a main image without TBYB is refused even when the embedded one has it', () => {
    expect(refuseRomReleaseImage(PICOTOOL, image(PLAIN, { embed: adapter }), null)).toMatch(/not TBYB/);
  });
  it('no hash in the main loop: refused', () => {
    expect(refuseRomReleaseImage(PICOTOOL, image(TBYB, { hash: false, embed: adapter }), null)).toMatch(/no hash/);
  });
  it('no block loop at all: refused', () => {
    expect(refuseRomReleaseImage(PICOTOOL, Buffer.alloc(8192), null)).toMatch(/block loop/);
  });
  it("picotool's reading must agree (its hash check)", () => {
    expect(refuseRomReleaseImage(' tbyb: not bought\n hash: incorrect\n', mainBin, null)).toMatch(/hash/);
  });
  it('over 2 MB: refused', () => {
    expect(refuseRomReleaseImage(PICOTOOL, Buffer.concat([mainBin, Buffer.alloc(2 * 1024 * 1024)]), null)).toMatch(/2 MB/);
  });
  it('only wifirom_main.bin goes to the registry', () => {
    expect(refuseRomRegistryArtifact('/x/wifi-rom/firmware/mainboard/build/wifirom_main.bin')).toBeNull();
    expect(refuseRomRegistryArtifact('/x/build/wifirom_main_install.bin')).toMatch(/USB-only/);
    expect(refuseRomRegistryArtifact('/x/build/wifi_floppy.bin')).toMatch(/only wifirom_main\.bin/);
    expect(ROM_RELEASE_FILE).toBe(releaseImageName('rom'));
  });
});

describe('the line: blob path, tag, sequence', () => {
  it('blob firmware/rom/<version>.bin; the floppy\'s stays where it was', () => {
    expect(releaseBlobPath('rom', V)).toBe(`firmware/rom/${V}.bin`);
    expect(releaseBlobPath('floppy', '1.0.0+g1')).toBe('firmware/1.0.0+g1.bin');
    expect(releaseTagPrefix('rom')).toBe('rom-');
  });
  it('the first rom release is sequence 1 whatever the floppy\'s line holds (each line counts its own)', () => {
    // publishRelease passes only the line's own rows (readExistingReleases(product)).
    expect(decidePublish([], { version: V })).toBe(1);
    expect(decidePublish([{ version: '0.2.0+gaaa', semver: '0.2.0', sequence: 1 }], { version: V })).toBe(2);
  });
});

describe('the GitHub release rom-<semver>', () => {
  const base = { version: V, semver: '0.2.1', sequence: 2, sha256: 'a'.repeat(64), signature: 's', signingKeyId: 'wf-k', notes: 'Faster boot.', security: false };
  it('carries the signed image and its manifest, the main board install UF2 and the adapter\'s files', () => {
    const p = romGithubReleasePlan(base);
    if (!p.publish) throw new Error('not published');
    expect(p.tag).toBe('rom-0.2.1');
    expect(p.title).toBe('WiFiROM firmware 0.2.1');
    expect(p.body.split('\n')[0]).toBe(`wifirom firmware ${V} (sequence 2).`);
    expect(p.body).toContain('Faster boot.');
    expect(p.assets.map((a) => a.name)).toEqual([
      'wifirom_main.bin', romInstallAssetName('0.2.1'), 'wifirom_main_pt.uf2', 'romserve.bin', 'romserve_install.bin', 'romserve_pt.bin',
    ]);
    expect(romInstallAssetName('0.2.1')).toBe('wifirom-main-install-0.2.1.uf2');
    expect(p.manifest).toMatchObject({ version: V, semver: '0.2.1', sequence: 2, file: 'wifirom_main.bin', signatureFormat: 2 });
  });
  it('a TEST build is never a GitHub release', () => {
    expect(romGithubReleasePlan({ ...base, notes: 'TEST build: bench' }).publish).toBe(false);
  });
  it('a non-release semver is not either', () => {
    expect(romGithubReleasePlan({ ...base, semver: '0.2' }).publish).toBe(false);
  });
});
