import { describe, expect, it } from 'vitest';
import { boardWriteWords, browseBlock, browseMark, errorWords, floppyFwAtLeast, writeBlock, writeErrorWords, WRITE_OLD_FIRMWARE } from './remote-browse';

const ok = { online: true, firmware: '1.22.0+gabc', rx: 'c', rxProto: 3, browseOn: true, name: 'A500', offlineWords: 'offline 3 h' };
describe('browseBlock', () => {
  it('is null when everything allows it', () => expect(browseBlock(ok)).toBeNull());
  it('names the first missing thing', () => {
    expect(browseBlock({ ...ok, online: false, firmware: '1.0.0' })).toBe('offline 3 h');
    expect(browseBlock({ ...ok, firmware: '1.21.1+gabc' })).toBe('Firmware 1.22 or newer is needed');
    expect(browseBlock({ ...ok, rx: 'u' })).toBe('Transfer is not running on A500');
    expect(browseBlock({ ...ok, rxProto: 2 })).toBe('Transfer 2.3 or newer is needed on A500');
    expect(browseBlock({ ...ok, browseOn: false })).toBe('Tick Read in Transfer on A500, and trust this board there (a Transfer before 2.15 trusts one board only)');
  });
});
describe('browseMark', () => {
  // Spec §5: the NET: root row says "browsable" or the one missing thing; offline and Transfer not running are already
  // the row's own marks (no "Transfer running"), so they add nothing here.
  const mark = { online: true, firmware: '1.22.0+gabc', running: true, rxProto: 3, browseOn: true };
  it('says browsable, or the missing thing in a few words', () => {
    expect(browseMark(mark)).toBe('browsable');
    expect(browseMark({ ...mark, online: false })).toBeNull();
    expect(browseMark({ ...mark, firmware: '1.21.1+gabc' })).toBe('needs firmware 1.22');
    expect(browseMark({ ...mark, running: false })).toBeNull();
    expect(browseMark({ ...mark, rxProto: 2 })).toBe('needs Transfer 2.3');
    expect(browseMark({ ...mark, browseOn: false })).toBe("Read is off, or this board isn't trusted, in Transfer");
  });
});
describe('errorWords', () => {
  it('maps codes to the pane words', () => {
    expect(errorWords('off', '', 'A500')).toBe('Tick Read in Transfer on A500, and trust this board there (a Transfer before 2.15 trusts one board only)');
    expect(errorWords('notfound', 'object not found', 'A500')).toBe('Object not found');
    expect(errorWords('timeout', '', 'A500')).toBe("A500 didn't answer — Refresh to try again");
    expect(errorWords('busy', 'object in use', 'A500')).toBe('object in use');
    expect(errorWords('io', '', 'A500')).toBe('Failed');
  });
});

// NET: volumes phase 2 (spec 2026-10-31 §4.1, §4.2).
describe('writing', () => {
  const w = { ...ok, firmware: '1.23.0+gabc', rxProto: 4, writeOn: true };
  it('a protocol 4 board still browses', () => {
    expect(browseBlock({ ...ok, rxProto: 4 })).toBeNull();
    expect(browseMark({ online: true, firmware: '1.23.0+gabc', running: true, rxProto: 4, browseOn: true })).toBe('browsable');
  });
  it('writeBlock is null when the board can write, else the missing thing', () => {
    expect(writeBlock(w)).toBeNull();
    expect(writeBlock({ ...w, browseOn: false })).toBe('Tick Read in Transfer on A500, and trust this board there (a Transfer before 2.15 trusts one board only)');
    expect(writeBlock({ ...w, online: false })).toBe('offline 3 h');
    expect(writeBlock({ ...w, firmware: '1.22.0+gabc' })).toBe('Board firmware 1.23.0 or newer writes to the Amiga');
    expect(writeBlock({ ...w, rxProto: 3 })).toBe('Transfer 2.5 or newer writes to the Amiga');
    expect(writeBlock({ ...w, writeOn: false })).toBe('Writing is off in Transfer');
  });
  it('writeErrorWords has words for each refusal code', () => {
    expect(writeErrorWords('wprot', 'Disk is write-protected', 'A500')).toBe('The disk is write-protected');
    expect(writeErrorWords('full', '', 'A500')).toBe('The disk is full');
    expect(writeErrorWords('denied', 'x', 'A500')).toBe('Protected against deletion');
    expect(writeErrorWords('busy', 'object in use', 'A500')).toBe('In use on the Amiga');
    expect(writeErrorWords('readonly', '', 'A500')).toBe('Writing is off in Transfer');
    expect(writeErrorWords('notempty', 'Directory not empty', 'A500')).toBe('The drawer is not empty');
    expect(writeErrorWords('exists', '', 'A500')).toBe('Already exists');
    expect(writeErrorWords('xvol', '', 'A500')).toBe('Rename works within one volume');
    expect(writeErrorWords('notfound', '', 'A500')).toBe('Object not found');
    expect(writeErrorWords('timeout', '', 'A500')).toBe("A500 didn't answer — Refresh to try again");
    expect(writeErrorWords('io', 'Disk error', 'A500')).toBe('Disk error');
  });
});

// Review 2026-12-02 LOW 9c: the combined board is the floppy firmware and reports the floppy's own semver.
describe('a combined board (kind combo) meets the floppy\'s firmware minimums by its version, like a floppy', () => {
  it('floppyFwAtLeast and the gates', () => {
    expect(floppyFwAtLeast('combo', '1.21.1+gabc', '1.22.0')).toBe(false);
    expect(floppyFwAtLeast('combo', '1.26.0+gabc', '1.22.0')).toBe(true);
    expect(floppyFwAtLeast('combo', null, '1.22.0')).toBe(false);
    const combo = { online: true, firmware: '1.21.1+gabc', rx: 'c', rxProto: 5, browseOn: true, name: 'Combo', offlineWords: 'offline', kind: 'combo' };
    expect(browseBlock(combo)).toBe('Firmware 1.22 or newer is needed');
    expect(browseBlock({ ...combo, firmware: '1.26.0+gabc' })).toBeNull();
  });
});

describe('a wifirom main board (kind rom, romnet phase 5): the floppy\'s firmware minimums are the floppy\'s', () => {
  // Bench 2026-11-30: NET: said "needs firmware 1.22" of a main board on 0.2.2 that serves Transfer over romnet.
  const rom = { online: true, firmware: '0.2.2+g922269c', rx: 'c', rxProto: 5, browseOn: true, name: 'wifirom', offlineWords: 'offline', kind: 'rom' };
  it('floppyFwAtLeast: a rom board meets them; a floppy by its version; an unknown kind is a floppy', () => {
    expect(floppyFwAtLeast('rom', '0.2.2', '1.23.0')).toBe(true);
    expect(floppyFwAtLeast('rom', null, '1.22.0')).toBe(true);
    expect(floppyFwAtLeast('floppy', '1.21.1', '1.22.0')).toBe(false);
    expect(floppyFwAtLeast('floppy', '1.23.0+gabc', '1.22.0')).toBe(true);
    expect(floppyFwAtLeast(undefined, '0.2.2', '1.22.0')).toBe(false);
    expect(floppyFwAtLeast(null, '1.22.0+gabc', '1.22.0')).toBe(true);
  });
  it('browses, marks browsable and writes by what it reports', () => {
    expect(browseBlock(rom)).toBeNull();
    expect(browseMark({ online: true, firmware: rom.firmware, running: true, rxProto: 5, browseOn: true, kind: 'rom' })).toBe('browsable');
    expect(writeBlock({ ...rom, writeOn: true })).toBeNull();
  });
  it('is still held by Transfer: not running, too old, Read or Write off', () => {
    expect(browseBlock({ ...rom, rx: 'u' })).toBe('Transfer is not running on wifirom');
    expect(browseBlock({ ...rom, rxProto: 2 })).toBe('Transfer 2.3 or newer is needed on wifirom');
    expect(browseBlock({ ...rom, browseOn: false })).toBe('Tick Read in Transfer on wifirom, and trust this board there (a Transfer before 2.15 trusts one board only)');
    expect(writeBlock({ ...rom, rxProto: 3, writeOn: true })).toBe('Transfer 2.5 or newer writes to the Amiga');
    expect(writeBlock({ ...rom, writeOn: false })).toBe('Writing is off in Transfer');
    expect(browseMark({ online: true, firmware: rom.firmware, running: true, rxProto: 5, browseOn: false, kind: 'rom' })).toBe("Read is off, or this board isn't trusted, in Transfer");
  });
  it('boardWriteWords: the rom board\'s reason is never the firmware', () => {
    const d = { firmwareVersion: '0.2.2', sendRx: 'c', rxProto: 5, browseOn: true, writeOn: false, name: 'wifirom' };
    expect(boardWriteWords({ ...d, kind: 'rom' })).toBe('Writing is off in Transfer');
    expect(boardWriteWords({ ...d, writeOn: true, kind: 'floppy', firmwareVersion: '1.22.5+gabc' })).toBe(WRITE_OLD_FIRMWARE);
  });
  it('a floppy on old firmware is still blocked, whatever Transfer says', () => {
    const floppy = { ...rom, kind: 'floppy', firmware: '1.21.1+gabc' };
    expect(browseBlock(floppy)).toBe('Firmware 1.22 or newer is needed');
    expect(browseBlock({ ...floppy, kind: undefined })).toBe('Firmware 1.22 or newer is needed');
    expect(browseMark({ online: true, firmware: floppy.firmware, running: true, rxProto: 5, browseOn: true, kind: 'floppy' })).toBe('needs firmware 1.22');
    expect(writeBlock({ ...floppy, firmware: '1.22.0+gabc', writeOn: true })).toBe(WRITE_OLD_FIRMWARE);
  });
});
