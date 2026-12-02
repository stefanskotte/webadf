import { describe, it, expect } from 'vitest';
import {
  FIRMWARE_PRODUCTS, buildBoard, buildHasRomHost, comboProduct, offerProductOfDevice, parseProduct, productLabel, productOfDevice,
  refuseBuildFlavour, releaseBlobPath, releaseImageName, releaseTagPrefix, sequenceSpace,
} from './firmware-product';

describe('firmware lines', () => {
  it('has four lines: the three kinds, the combined board one per board', () => {
    expect([...FIRMWARE_PRODUCTS]).toEqual(['floppy', 'rom', 'combo', 'combo-revd']);
  });

  it("a combined board's line is its board's: revd combo-revd; the trial, or a board that hasn't said, combo", () => {
    expect(productOfDevice('combo', 'revd')).toBe('combo-revd');
    expect(productOfDevice('combo', 'pim726')).toBe('combo');
    expect(productOfDevice('combo', null)).toBe('combo');
    expect(productOfDevice('combo')).toBe('combo');
    expect(productOfDevice('floppy', 'revd')).toBe('floppy');   // (a board column left over: the kind decides)
    expect(productOfDevice('rom', 'revd')).toBe('rom');
    expect(comboProduct('revd')).toBe('combo-revd');
    expect(comboProduct('pim726')).toBe('combo');
  });

  it('a combined board is OFFERED a line only once it has reported its board (offerProductOfDevice)', () => {
    expect(offerProductOfDevice('combo', 'revd')).toBe('combo-revd');
    expect(offerProductOfDevice('combo', 'pim726')).toBe('combo');
    expect(offerProductOfDevice('combo', null)).toBeNull();
    expect(offerProductOfDevice('combo')).toBeNull();
    expect(offerProductOfDevice('combo', 'revz')).toBeNull();
    expect(offerProductOfDevice('floppy', null)).toBe('floppy');
    expect(offerProductOfDevice('rom', null)).toBe('rom');
    expect(offerProductOfDevice(null)).toBe('floppy');
  });

  it("rev D's line: combo-revd- tag, firmware/combo-revd/ blob, wifi_floppy.bin, its own label", () => {
    expect(releaseTagPrefix('combo-revd')).toBe('combo-revd-');
    expect(releaseBlobPath('combo-revd', '1.0.0+gabc')).toBe('firmware/combo-revd/1.0.0+gabc.bin');
    expect(releaseImageName('combo-revd')).toBe('wifi_floppy.bin');
    expect(productLabel('combo-revd')).toBe('WiFiFloppy + ROM (rev D)');
    expect(parseProduct('combo-revd')).toBe('combo-revd');
  });

  it("a device's line is its kind; anything else is a floppy", () => {
    expect(productOfDevice('floppy')).toBe('floppy');
    expect(productOfDevice('rom')).toBe('rom');
    expect(productOfDevice('combo')).toBe('combo');
    expect(productOfDevice(null)).toBe('floppy');
    expect(productOfDevice(undefined)).toBe('floppy');
    expect(productOfDevice('toaster')).toBe('floppy');
  });

  it('parses the three names and nothing else', () => {
    expect(parseProduct('combo')).toBe('combo');
    expect(parseProduct('rom')).toBe('rom');
    expect(parseProduct('floppy')).toBe('floppy');
    expect(parseProduct('Combo')).toBeNull();
    expect(parseProduct(null)).toBeNull();
  });

  it('the combined line: combo- tag, firmware/combo/ blob, wifi_floppy.bin image, its own label', () => {
    expect(releaseTagPrefix('combo')).toBe('combo-');
    expect(releaseBlobPath('combo', '1.0.0+gabc')).toBe('firmware/combo/1.0.0+gabc.bin');
    expect(releaseImageName('combo')).toBe('wifi_floppy.bin');
    expect(productLabel('combo')).toBe('WiFiFloppy + ROM');
  });

  // Review 2026-12-02 HIGH 2: the board keeps ONE installed sequence and refuses any offer at or below it, and a
  // WiFiFloppy becomes a combined board (and back) by its reports: the two lines must count one sequence.
  it('the floppy and the combined board count one sequence; wifirom its own', () => {
    expect([...sequenceSpace('floppy')]).toEqual(['floppy', 'combo', 'combo-revd']);
    expect([...sequenceSpace('combo')]).toEqual(['floppy', 'combo', 'combo-revd']);
    expect([...sequenceSpace('combo-revd')]).toEqual(['floppy', 'combo', 'combo-revd']);
    expect([...sequenceSpace('rom')]).toEqual(['rom']);
  });

  it('the older lines are unchanged', () => {
    expect(releaseTagPrefix('floppy')).toBe('fw-');
    expect(releaseTagPrefix('rom')).toBe('rom-');
    expect(releaseBlobPath('floppy', '1.2.3+g1')).toBe('firmware/1.2.3+g1.bin');
    expect(releaseBlobPath('rom', '0.2.0+g1')).toBe('firmware/rom/0.2.0+g1.bin');
    expect(releaseImageName('floppy')).toBe('wifi_floppy.bin');
    expect(releaseImageName('rom')).toBe('wifirom_main.bin');
    expect(productLabel('floppy')).toBe('WiFiFloppy');
    expect(productLabel('rom')).toBe('WiFiROM');
  });
});

describe('which flavour a floppy-firmware build is (CMakeCache.txt WF_ROM_HOST)', () => {
  const cache = (line: string) => `# This is the CMakeCache file.\nCMAKE_BUILD_TYPE:STRING=Release\n${line}\nPICO_BOARD:STRING=x\n`;

  it('reads WF_ROM_HOST from the cache', () => {
    expect(buildHasRomHost(cache('WF_ROM_HOST:BOOL=ON'))).toBe(true);
    expect(buildHasRomHost(cache('WF_ROM_HOST:BOOL=1'))).toBe(true);
    expect(buildHasRomHost(cache('WF_ROM_HOST=yes'))).toBe(true);
    expect(buildHasRomHost(cache('WF_ROM_HOST:BOOL=OFF'))).toBe(false);
    expect(buildHasRomHost(cache('WF_ROM_HOST:BOOL=0'))).toBe(false);
    expect(buildHasRomHost(cache('SOMETHING_ELSE:BOOL=ON'))).toBe(false);
    expect(buildHasRomHost(cache('XWF_ROM_HOST:BOOL=ON'))).toBe(false);
  });

  it('a combo publish needs a combined build', () => {
    expect(refuseBuildFlavour('combo', cache('WF_ROM_HOST:BOOL=ON'))).toBeNull();
    expect(refuseBuildFlavour('combo', cache('WF_ROM_HOST:BOOL=OFF'))).toMatch(/not combined/);
    expect(refuseBuildFlavour('combo', cache(''))).toMatch(/not combined/);
    expect(refuseBuildFlavour('combo', null)).toMatch(/no CMakeCache/);
  });

  it("a combined publish needs its board's build (WF_BOARD; unset is pim726)", () => {
    const both = (b: string) => cache(`WF_ROM_HOST:BOOL=ON\n${b}`);
    expect(buildBoard(both('WF_BOARD:STRING=revd'))).toBe('revd');
    expect(buildBoard(both(''))).toBe('pim726');
    expect(buildBoard(both('WF_BOARD:STRING=revz'))).toBeNull();
    expect(refuseBuildFlavour('combo-revd', both('WF_BOARD:STRING=revd'))).toBeNull();
    expect(refuseBuildFlavour('combo', both('WF_BOARD:STRING=pim726'))).toBeNull();
    expect(refuseBuildFlavour('combo', both(''))).toBeNull();
    expect(refuseBuildFlavour('combo', both('WF_BOARD:STRING=revd'))).toMatch(/--board revd/);
    expect(refuseBuildFlavour('combo-revd', both('WF_BOARD:STRING=pim726'))).toMatch(/--board pim726/);
    expect(refuseBuildFlavour('combo-revd', both(''))).toMatch(/--board pim726/);
    expect(refuseBuildFlavour('combo-revd', cache('WF_ROM_HOST:BOOL=OFF'))).toMatch(/not combined/);
    expect(refuseBuildFlavour('combo-revd', null)).toMatch(/no CMakeCache/);
  });

  it('a floppy publish refuses a combined build, and allows a plain or unknown one', () => {
    expect(refuseBuildFlavour('floppy', cache('WF_ROM_HOST:BOOL=ON'))).toMatch(/--product combo/);
    expect(refuseBuildFlavour('floppy', cache('WF_ROM_HOST:BOOL=OFF'))).toBeNull();
    expect(refuseBuildFlavour('floppy', cache(''))).toBeNull();
    expect(refuseBuildFlavour('floppy', null)).toBeNull();
  });
});
