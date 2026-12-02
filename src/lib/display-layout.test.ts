import { describe, it, expect } from 'vitest';
import { readFile } from 'node:fs/promises';
import {
  encodeLayout, decodeLayout, layoutMinFirmware, ELEMENT_NAMES, panelId, NFC_ELEMENT_FIRMWARE, STATUS_ICON_FIRMWARE, STATUS_OPT,
  stripHeadRecords, stripRotation, stripPages, PAGES_RECORD, ROTATION_FIRMWARE, ROTATION_RECORD, type LayoutJson,
} from './display-layout';

const FIX = 'wifi-floppy/firmware/test/fixtures/layouts';
const base = async (name: string) => JSON.parse(await readFile(`${FIX}/${name}.json`, 'utf8')) as LayoutJson;

describe('display layout encoding', () => {
  for (const name of ['default32', 'default64', 'custom64', 'custom32_nfc', 'custom32_status_icon', 'bad_bounds', 'bad_dup', 'bad_reserved']) {
    it(`${name}.json encodes to exactly ${name}.bin, and back`, async () => {
      const json = JSON.parse(await readFile(`${FIX}/${name}.json`, 'utf8')) as LayoutJson;
      const bin = new Uint8Array(await readFile(`${FIX}/${name}.bin`));
      if (name === 'bad_reserved') return;   // carries a nonzero reserved byte JSON cannot express
      expect(Buffer.from(encodeLayout(json)).equals(Buffer.from(bin))).toBe(true);
      expect(decodeLayout(bin)).toEqual(json);
    });
  }

  it('gives the nfc element id 9, after the eight 1.7.1 ids, which never move', () => {
    const b = encodeLayout({ panel: '128x32', elements: [{ id: 'nfc', visible: true, scale: 2, x: 4, y: 6, w: 0, opt: 0 }] });
    expect(Array.from(b)).toEqual([1, 0, 1, 0, 9, 3, 4, 6, 0, 0, 0, 0]);
  });

  // Fw 1.17.0's head element (id 10) was withdrawn in 1.18.0. Stored blobs and
  // old clients still carry it; no migration rewrites them -- it is dropped
  // when a layout is read for the editor or sent to a board.
  describe('the withdrawn head element (id 10)', () => {
    it('is not an element name any more, and an encoder refuses it', () => {
      expect((ELEMENT_NAMES as readonly string[]).includes('head')).toBe(false);
      expect(() => encodeLayout({ panel: '128x32', elements: [{ id: 'head' as never, visible: true, scale: 1, x: 0, y: 0, w: 0, opt: 0 }] })).toThrow();
    });
    it('decodes without it, rotation kept', async () => {
      const bin = new Uint8Array(await readFile(`${FIX}/custom32_head_rot180.bin`));
      const l = decodeLayout(bin);
      expect(l.rotation).toBe(180);
      expect(l.elements.map((e) => e.id)).toEqual((await base('default32')).elements.map((e) => e.id));
    });
    it('stripHeadRecords removes the record and fixes the count; other blobs come back unchanged', async () => {
      const bin = new Uint8Array(await readFile(`${FIX}/custom32_head_rot180.bin`));
      const out = stripHeadRecords(bin);
      expect(out.length).toBe(bin.length - 8);
      expect(out[2]).toBe(bin[2] - 1);
      expect(Array.from(out.subarray(4, 4 + 8 * 8))).toEqual(Array.from(bin.subarray(4, 4 + 8 * 8)));   // the eight elements, untouched
      expect(decodeLayout(out)).toEqual(decodeLayout(bin));
      expect(Array.from(out.subarray(-8))).toEqual(Array.from(bin.subarray(-8)));   // the rotation record stays last
      const plain = new Uint8Array(await readFile(`${FIX}/default32.bin`));
      expect(stripHeadRecords(plain)).toBe(plain);
      expect(stripHeadRecords(new Uint8Array([9, 9]))).toEqual(new Uint8Array([9, 9]));   // not a layout: untouched
    });
  });

  // The device card's bezel draws the board's screen upright, as the editor's
  // preview does: the turn is how the panel is mounted, not what it shows.
  describe('stripRotation: the blob the bezel draws', () => {
    it('drops the rotation record and fixes the count; the elements are untouched', async () => {
      const bin = new Uint8Array(await readFile(`${FIX}/custom32_head_rot180.bin`));
      const out = stripRotation(bin);
      expect(out.length).toBe(bin.length - 8);
      expect(out[2]).toBe(bin[2] - 1);
      expect(decodeLayout(out)).toEqual({ ...decodeLayout(bin), rotation: undefined });
      expect(decodeLayout(out).rotation).toBeUndefined();
    });
    it('returns an upright blob, or one that is not a layout, as it is', async () => {
      const plain = new Uint8Array(await readFile(`${FIX}/default32.bin`));
      expect(stripRotation(plain)).toBe(plain);
      expect(stripRotation(new Uint8Array([9, 9]))).toEqual(new Uint8Array([9, 9]));
    });
  });

  describe('rotation (firmware 1.17.0): a setting record after the elements', () => {
    const one = { id: 'wifi' as const, visible: true, scale: 1 as const, x: 0, y: 0, w: 0, opt: 0 };
    it('180 adds [0x80 0 0 0 0 2 0 0] and counts it in the header', () => {
      expect(ROTATION_RECORD).toBe(0x80);
      const b = encodeLayout({ panel: '128x32', rotation: 180, elements: [one] });
      expect(Array.from(b)).toEqual([1, 0, 2, 0, 2, 1, 0, 0, 0, 0, 0, 0, 0x80, 0, 0, 0, 0, 2, 0, 0]);
      expect(decodeLayout(b)).toEqual({ panel: '128x32', rotation: 180, elements: [one] });
    });
    it('0 (or none) writes no record: the bytes older boards were sent', () => {
      const plain = encodeLayout({ panel: '128x32', elements: [one] });
      expect(Array.from(encodeLayout({ panel: '128x32', rotation: 0, elements: [one] }))).toEqual(Array.from(plain));
      expect(plain.length).toBe(12);
      expect(decodeLayout(plain).rotation).toBeUndefined();
    });
    it('reads the record wherever it sits, and a record of 0 as unrotated', () => {
      const b = new Uint8Array([1, 0, 2, 0, 0x80, 0, 0, 0, 0, 2, 0, 0, 2, 1, 0, 0, 0, 0, 0, 0]);
      expect(decodeLayout(b)).toEqual({ panel: '128x32', rotation: 180, elements: [one] });
      b[9] = 0;
      expect(decodeLayout(b).rotation).toBeUndefined();
    });
  });

  describe('pages (the combined board, 2026-12-02): a setting record after the elements and any rotation', () => {
    const one = { id: 'wifi' as const, visible: true, scale: 1 as const, x: 0, y: 0, w: 0, opt: 0 };
    it('both / rom add [0x81 0 0 0 0 1|2 0 0]; floppy (or none) writes no record', () => {
      expect(PAGES_RECORD).toBe(0x81);
      expect(Array.from(encodeLayout({ panel: '128x32', pages: 'both', elements: [one] })))
        .toEqual([1, 0, 2, 0, 2, 1, 0, 0, 0, 0, 0, 0, 0x81, 0, 0, 0, 0, 1, 0, 0]);
      expect(decodeLayout(encodeLayout({ panel: '128x32', pages: 'rom', elements: [one] })))
        .toEqual({ panel: '128x32', pages: 'rom', elements: [one] });
      const plain = encodeLayout({ panel: '128x32', elements: [one] });
      expect(Array.from(encodeLayout({ panel: '128x32', pages: 'floppy', elements: [one] }))).toEqual(Array.from(plain));
      expect(decodeLayout(plain).pages).toBeUndefined();
    });
    it('rides with a rotation: rotation first, then pages; strips alone', () => {
      const b = encodeLayout({ panel: '128x64', rotation: 180, pages: 'both', elements: [one] });
      expect(b[2]).toBe(3);
      expect(Array.from(b.subarray(12, 20))).toEqual([0x80, 0, 0, 0, 0, 2, 0, 0]);
      expect(Array.from(b.subarray(20, 28))).toEqual([0x81, 0, 0, 0, 0, 1, 0, 0]);
      expect(decodeLayout(b)).toEqual({ panel: '128x64', rotation: 180, pages: 'both', elements: [one] });
      expect(decodeLayout(stripPages(b))).toEqual({ panel: '128x64', rotation: 180, elements: [one] });
    });
    it('an unknown pages value reads as the floppy page', () => {
      const b = encodeLayout({ panel: '128x32', pages: 'rom', elements: [one] });
      b[17] = 9;
      expect(decodeLayout(b).pages).toBeUndefined();
    });
  });

  it('carries the status element\'s icon choice in opt (byte 5 of its record)', () => {
    const b = encodeLayout({ panel: '128x32', elements: [{ id: 'status', visible: true, scale: 1, x: 14, y: 0, w: 0, opt: STATUS_OPT.icon }] });
    expect(Array.from(b)).toEqual([1, 0, 1, 0, 1, 1, 14, 0, 0, 1, 0, 0]);
    expect(STATUS_OPT).toEqual({ word: 0, icon: 1 });
  });

  describe('layoutMinFirmware: the oldest firmware that accepts a layout', () => {
    it('nothing beyond 1.7.1 for the defaults and a plain custom layout', async () => {
      for (const n of ['default32', 'default64', 'custom64']) expect(layoutMinFirmware(await base(n))).toBeNull();
    });
    it('the nfc element, shown or hidden: 1.10.0', async () => {
      const l = await base('custom32_nfc');
      expect(layoutMinFirmware(l)).toBe(NFC_ELEMENT_FIRMWARE);
      expect(layoutMinFirmware({ ...l, elements: l.elements.map((e) => ({ ...e, visible: false })) })).toBe(NFC_ELEMENT_FIRMWARE);
    });
    it('a status element with any opt but the word, shown or hidden: 1.15.0', async () => {
      const l = await base('custom32_status_icon');
      expect(STATUS_ICON_FIRMWARE).toBe('1.15.0');
      expect(layoutMinFirmware(l)).toBe(STATUS_ICON_FIRMWARE);
      expect(layoutMinFirmware({ ...l, elements: l.elements.map((e) => ({ ...e, visible: false })) })).toBe(STATUS_ICON_FIRMWARE);
      // Older firmware refuses ANY status opt but 0, so a later option needs 1.15.0 at least.
      expect(layoutMinFirmware({ ...l, elements: l.elements.map((e) => (e.id === 'status' ? { ...e, opt: 7 } : e)) }))
        .toBe(STATUS_ICON_FIRMWARE);
    });
    it('a 180 rotation: 1.17.0, the newest', async () => {
      expect(ROTATION_FIRMWARE).toBe('1.17.0');
      const plain = await base('default32');
      expect(layoutMinFirmware({ ...plain, rotation: 180 })).toBe(ROTATION_FIRMWARE);
      expect(layoutMinFirmware({ ...plain, rotation: 0 })).toBeNull();
      // Newer than the status icon's 1.15.0.
      const icon = await base('custom32_status_icon');
      expect(layoutMinFirmware({ ...icon, rotation: 180 })).toBe('1.17.0');
    });
    it('both: the newer of the two', async () => {
      const l = await base('custom32_status_icon');
      const nfc = (await base('custom32_nfc')).elements.find((e) => e.id === 'nfc')!;
      expect(layoutMinFirmware({ ...l, elements: [...l.elements, nfc] })).toBe(STATUS_ICON_FIRMWARE);
    });
  });

  it('maps panels to their ids', () => {
    expect(panelId('128x32')).toBe(0);
    expect(panelId('128x64')).toBe(1);
  });

  it('refuses to decode a blob whose length does not match its count', () => {
    expect(() => decodeLayout(new Uint8Array([1, 0, 1, 0]))).toThrow();
  });
});
