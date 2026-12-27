import { describe, it, expect } from 'vitest';
import { renderToStaticMarkup } from 'react-dom/server';
import { HELP_TOPICS, HELP_ORDER, HELP_GROUPS, helpGroupOf, type HelpTopicId } from './topics';

const IDS: HelpTopicId[] = ['library', 'boards', 'wifi-networks', 'own-server', 'nfc', 'next-disk', 'write-back', 'write-protect', 'disk-sets', 'hd-hfe', 'display', 'second-drive', 'orig-drive', 'quick-boot', 'network', 'send', 'from-amiga', 'cover-image', 'about', 'preferences', 'agents', 'sharing', 'remote', 'files', 'stash-net', 'amiga-disks', 'rom-boards', 'boot-menu', 'boot-menu-look', 'rom-files', 'romnet', 'combo-board'];
// Internal words a reader of the help should never meet (spec §5).
const BANNED = /\b(PSRAM|TBYB|poll|sha256|cursor|WPROT)\b/i;

// Sentence ends: . ! ? followed by a space or the end -- but not "e.g." / "i.e." or a number like "1.7".
function sentences(s: string): number {
  return s.split(/(?<!\be\.g|\bi\.e)[.!?](?=\s|$)/).filter((p) => p.trim().length > 0).length;
}

function bodyText(id: HelpTopicId): string {
  return renderToStaticMarkup(HELP_TOPICS[id].body as React.ReactElement)
    .replace(/<[^>]+>/g, ' ')
    .replace(/&[a-z#0-9]+;/gi, ' ');
}

describe('help topics', () => {
  it('has exactly the spec topics', () => {
    expect(Object.keys(HELP_TOPICS).sort()).toEqual([...IDS].sort());
  });

  it('lists every topic once in the table of contents', () => {
    expect([...HELP_ORDER].sort()).toEqual([...IDS].sort());
    expect(new Set(HELP_ORDER).size).toBe(HELP_ORDER.length);
  });

  for (const id of IDS) {
    it(`${id}: a title, a 1-2 sentence short, no internal words`, () => {
      const t = HELP_TOPICS[id];
      expect(t.title.trim().length).toBeGreaterThan(0);
      expect(sentences(t.short)).toBeGreaterThanOrEqual(1);
      expect(sentences(t.short)).toBeLessThanOrEqual(2);
      expect(t.short).not.toMatch(BANNED);
    });

    it(`${id}: a body of roughly 80-200 words, no internal words`, () => {
      const text = bodyText(id);
      const words = text.split(/\s+/).filter(Boolean).length;
      expect(words).toBeGreaterThanOrEqual(60);
      // files covers two panes, the bank, filing and (NET: volumes) browsing the Amiga: it alone may run longer.
      // ... and (NET: volumes phase 2) writing to them, in one short paragraph, with what a Move removes (§9): 415 for files.
      // ... and what a disk copied onto a volume makes (spec 2026-11-02): 520.
      // ... and how files from the computer or a phone get onto a disk (tester report 2026-11-14): 565.
      // ... and the disk sign in the path and the review's Add more files on a phone (2026-11-15): 585.
      // ... and that a title's rows are disk images, whose files land in the root (ruling 2026-11-15): 605.
      // ... and that a title with one disk opens straight into it, a made disk named like its title (ruling 2026-11-16): 620.
      expect(words).toBeLessThanOrEqual(id === 'files' ? 620 : 280);
      expect(text).not.toMatch(BANNED);
    });
  }
});

// Final review fixes (2026-10-05): claims that were wrong, incomplete or unverifiable.
describe('help topics say what the app really does', () => {
  it('wifi-networks names the controls, the setup network and its time, as the section and the board say them', () => {
    const b = bodyText('wifi-networks').replace(/\s+/g, ' ');
    for (const w of ['Board settings', 'Connected now', 'Saved', 'Remove', 'Add a network', '10 minutes', 'wifi-floppy-',
      'wififloppy', 'http://192.168.4.1', 'Save', 'Done', 'Close setup page', 'passwords stay on the board',
      'Eject the disk first', 'usually for under a minute', 'up to about 3 minutes', 'the board restarts']) expect(b).toContain(w);
  });
  it('files says where progress shows: the Transfers panel on every page, and what Cancel the rest keeps (spec 2026-11-01)', () => {
    const b = bodyText('files').replace(/\s+/g, ' ');
    for (const w of ['Transfers', 'on every page', 'Cancel the rest', 'What has arrived stays', 'keeps the sources of what has not moved yet',
      'A drawer being deleted finishes first']) expect(b).toContain(w);
  });
  it('from-amiga names the firmware, the three ways to send, the key digits and the limits (spec 2026-10-18)', () => {
    const b = HELP_TOPICS['from-amiga'].short + bodyText('from-amiga');
    for (const w of ['1.19.0', 'Install', 'Send…', 'Transfer SEND', 'Trusted board AB12', 'Trust this board', 'TRUST',
      '4 MB', '500 files', '256 MB', '30 days', '24 hours', 'Add to library', 'Open title', 'Delete', 'STASH:',
      'Files page', 'Stopped at N %']) expect(b).toContain(w);
    // The Staging list's controls retired with the Upload page (Files increment 3); "Stopped at" is a row's words.
    for (const w of ['Clear all', 'Clear finished']) expect(b).not.toContain(w);
    expect(b).not.toMatch(/\bStop\b/);
  });
  it('send describes the Files page: the Send drop zone, copies into NET:, the board\'s rows, Delete (increment 3)', () => {
    const b = bodyText('send').replace(/\s+/g, ' ');
    for (const w of ['Files page', 'Send files to the Amiga', 'Choose files', 'NET:', 'STASH:', 'Send .adf to Amiga',
      'Delete on a waiting or sending file cancels it', 'copy it into NET: again']) expect(b).toContain(w);
    for (const w of ['Retry', 'Clear finished', 'To the Amiga']) expect(b).not.toContain(w);
  });
  it('no topic names the retired Upload page or its Staging list (Files increment 3)', () => {
    for (const id of IDS) {
      const b = HELP_TOPICS[id].short + bodyText(id);
      expect(b, id).not.toMatch(/Upload page|Staging/);
    }
  });
  it('from-amiga lists every extension the library takes', () => {
    expect(bodyText('from-amiga')).toMatch(/ADF, DSK, ADZ, DMS, DMZ and HFE/);
  });
  it('from-amiga says Transfer trusts the first board it meets and the four digits are how to check it', () => {
    const b = bodyText('from-amiga');
    expect(b).toMatch(/first board/);
    expect(b).toMatch(/four digits/);
    // Plan-writer ruling 8 (Files increment 3): the digits moved from the Staging footer to the board's row under NET:.
    expect(b).toMatch(/board s row under NET: in Files/);
    expect(b).not.toMatch(/digits appear under the Staging list/);
  });
  it('library describes the table: folders, the way up, the card controls, filing by drag, and the default view (2026-10-21)', () => {
    const b = HELP_TOPICS.library.short + bodyText('library');
    for (const w of ['folder', '↑ Library', 'All titles', 'Library opens in', '⋯', 'version history', 'mount', 'NFC',
      'remove from the collection', 'delete', 'grid only']) expect(b).toContain(w);
  });
  it('library describes selecting: the toggle, nothing until you confirm, titles in a drive kept (multi-select 2026-10-26)', () => {
    const b = bodyText('library').replace(/\s+/g, ' ');
    for (const w of ['Select titles', 'move or delete', 'nothing changes until you confirm', 'in a drive are kept']) expect(b).toContain(w);
  });
  it('preferences names the default library view', () => {
    const b = bodyText('preferences');
    expect(b).toContain('Library opens in');
    expect(b).toMatch(/Grid or Table/);
  });
  it('preferences names the three start pages, says they follow the person, and that a collection keeps its order', () => {
    const b = bodyText('preferences');
    for (const w of ['Library', 'Devices', 'Files']) expect(b).toContain(w);
    expect(b).not.toContain('Upload');
    expect(b).toMatch(/every browser/);
    expect(b).toMatch(/collection keeps its own order/);
  });
  it('display names the turn (1.17.0) and the counter\'s side arrow, and no longer a head element', () => {
    const t = bodyText('display');
    expect(t).toMatch(/Rotation/);
    expect(t).toMatch(/180°/);
    expect(t).toMatch(/upside down/);
    expect(t).toMatch(/1\.17\.0/);
    expect(t).toMatch(/arrow/);
    expect(t).toMatch(/side/);
    expect(t).toMatch(/42↑79/);
    expect(t).not.toMatch(/\bhead\b/);
    expect(t).not.toMatch(/40\.1/);
  });
  it('nfc names the tag types that work: MIFARE Classic 1K, and NTAG213/215/216 from fw 1.18.1', () => {
    const b = HELP_TOPICS.nfc.short + bodyText('nfc');
    expect(b).toMatch(/MIFARE Classic 1K/);
    expect(b).toMatch(/NTAG213, NTAG215 or NTAG216/);
    expect(b).toMatch(/1\.18\.1/);
    expect(b).not.toMatch(/not recognised/);
  });
  it('nfc: another kind of tag shows "Tag: not supported"; a blank one "Tag: not a disk tag" (fw 1.18.1 nfc_ui.c)', () => {
    const b = bodyText('nfc');
    expect(b).toMatch(/Tag: not supported/);
    expect(b).toMatch(/Tag: not a disk tag/);
  });
  it('nfc explains the reader line on the board card (fw 1.17.0 boot scan: 0x28, and 0x24 for a PN532)', () => {
    const b = bodyText('nfc');
    expect(b).toMatch(/0x28/);
    expect(b).toMatch(/0x24/);
    expect(b).toMatch(/1\.17\.0/);
  });
  it('nfc: the Si512 works; PN532 support is new in 1.18.0 and still being tested (no PN532 has run on hardware)', () => {
    const b = HELP_TOPICS.nfc.short + bodyText('nfc');
    expect(b).toMatch(/Si512/);
    expect(b).toMatch(/PN532/);
    expect(b).toMatch(/1\.18\.0/);
    expect(b).toMatch(/being tested/);
    expect(b).not.toMatch(/Both kinds of red reader module work/);
    expect(b).not.toMatch(/PN532[^.]*not supported/);
  });
  it('nfc: a PN532 is looked for only at start-up (fw 1.18.0 needs the boot scan to see 0x24)', () => {
    expect(bodyText('nfc')).toMatch(/restart the board after connecting/);
  });
  it('library: says where the DF0 pill sits in the grid and in the table, and that it reads amber while fetching', () => {
    const b = bodyText('library').replace(/\s+/g, ' ');
    expect(b).toMatch(/on the card.{0,3}s picture/);
    expect(b).toMatch(/in the table after the name/);
    expect(b).toMatch(/amber DF0…/);
    expect(b).not.toMatch(/shows a DF0 pill on its picture/);
  });
  it('boards gives the setup network password and the Update + password step', () => {
    const b = bodyText('boards');
    expect(b).toMatch(/wififloppy/);
    expect(b).toMatch(/Update/);
    expect(b).toMatch(/password/);
    expect(b).toMatch(/give the board a name/);
  });
  it('boards and preferences say the firmware password can be turned off in Settings, and what that costs', () => {
    expect(bodyText('boards')).toMatch(/unless you turned that off in Settings/);
    const p = bodyText('preferences');
    expect(p).toMatch(/Firmware updates/);
    expect(p).toMatch(/takes your password/);
    expect(p).toMatch(/signed-in browser/);
  });
  it('write-protect makes no unconfirmed claim about prompts to click through', () => {
    expect(bodyText('write-protect')).not.toMatch(/click through|put the volume back/i);
  });
  it('next-disk ties "Saving, then N/M" to the Next-disk card, the only case that shows it', () => {
    const b = bodyText('next-disk');
    const sentence = b.split(/(?<=[.!?])\s+/).find((s) => s.includes('Saving, then'));
    expect(sentence).toBeDefined();
    expect(sentence).toMatch(/Next-disk card/);
    expect(sentence).not.toMatch(/Saving, then disk/);   // firmware 1.15.0 dropped the word
  });
  it('next-disk says a disk change shows an empty drive first, so the insert request closes by itself', () => {
    const b = bodyText('next-disk');
    expect(b).toMatch(/empty drive\s+for about a second/);
    expect(b).toMatch(/Please insert volume/);
    expect(b).toMatch(/Before firmware 1\.15\.0/);
  });
  it('disk-sets describes the board line without the word Disk, as firmware 1.15.0 prints it', () => {
    const b = bodyText('disk-sets');
    expect(b).toMatch(/2\/13 Locale/);
    expect(b).toMatch(/before 1\.15\.0/);
  });
  it('hd-hfe says the board must be able to play HD', () => {
    expect(bodyText('hd-hfe')).toMatch(/boards? that can play HD/i);
  });
});

describe('boards address note', () => {
  it('boards says the address may change once after 1.11.0 (plan 2026-10-12 ruling 26)', () => {
    expect(bodyText('boards')).toMatch(/1\.11\.0[^.]*new network address once/);
  });
});

describe('second-drive states every caveat the operator asked for', () => {
  const all = () => HELP_TOPICS['second-drive'].short + ' ' + bodyText('second-drive');
  it('DF1 is read-only: saves fail as write-protected', () => expect(all()).toMatch(/write-protected/i));
  it('takes effect at the next Amiga restart, cold or warm', () => {
    expect(all()).toMatch(/restart/i);
    expect(all()).toMatch(/Ctrl-Amiga-Amiga|warm/i);
  });
  it('only when no other drive is DF1, naming both kinds', () => {
    expect(all()).toMatch(/external drive/i);
    expect(all()).toMatch(/second internal drive/i);
  });
  it('big boxes: the external port is DF2 there', () => expect(all()).toMatch(/DF2/));
  it('DF1 empties for a few seconds on Next disk (until the following disk has loaded)', () => expect(all()).toMatch(/few seconds after\s+Next disk/i));
  it('the next disk of the set, or a disk you mount into DF1 (spec 2026-10-14)', () => {
    expect(all()).toMatch(/next disk of the set/i);
    expect(all()).toMatch(/mount[^.]*into DF1/i);
    expect(all()).toMatch(/Eject DF1/);
    expect(all()).toMatch(/standard DD disks only/i);
    expect(all()).toMatch(/1\.12\.0/);
  });
  // A4 (2026-10-23) brings back the approved board's names in place of D4's "On": both choices are the stored 'df1'.
  it('names the choices Next disk of the set and Any disk', () => {
    expect(bodyText('second-drive')).toMatch(/choose\s+Next disk of the set/);
    expect(bodyText('second-drive')).toMatch(/choose\s+Any disk\s+and mount/);
    expect(bodyText('second-drive')).not.toMatch(/Choose\s+On\s+under/);
  });
  it('the refusal and its override', () => {
    expect(all()).toMatch(/refuse/i);
    expect(all()).toMatch(/anyway/i);
  });
  it('names the firmware it needs', () => expect(all()).toMatch(/1\.9\.0/));
  it('older firmware keeps the stored setting (final review I2)', () => {
    expect(all()).toMatch(/older firmware keeps the DF1 setting/i);
  });
  it('an HD next disk leaves DF1 empty', () => expect(all()).toMatch(/HD disk, DF1 stays empty|HD[^.]*empty/i));
});

describe('network says what a regular user needs (spec 2026-10-12 §5)', () => {
  const all = () => HELP_TOPICS.network.short + ' ' + bodyText('network');
  it('names the setting and the restart', () => {
    expect(all()).toMatch(/Network \(PaulaNET\)/);
    expect(all()).toMatch(/restart/i);
  });
  it('what you need: a TCP/IP stack and no other DF1 -- and DF0 may be empty (ruling 6)', () => {
    expect(all()).toMatch(/AmiTCP_NG/); expect(all()).toMatch(/Roadshow/);
    expect(all()).toMatch(/no other drive/i);
    expect(all()).toMatch(/DF0 can be empty/i);
    expect(all()).not.toMatch(/keep a disk|waiting for a disk/i);
  });
  it('the three steps', () => {
    expect(all()).toMatch(/Install/); expect(all()).toMatch(/AddNetInterface eth0/); expect(all()).toMatch(/User-Startup/);
  });
  it('honest numbers and the mouse', () => {
    expect(all()).toMatch(/45 KB\/s/); expect(all()).toMatch(/half/i); expect(all()).toMatch(/250 ms/);
    expect(all()).toMatch(/mouse/i);
  });
  it('the download and the credit', () => {
    expect(renderToStaticMarkup(HELP_TOPICS.network.body as React.ReactElement)).toContain('href="/api/paulanet-disk"');
    expect(bodyText('network')).toMatch(/LZ4/);
    expect(bodyText('network')).toMatch(/installed PaulaNET before, run Install again from the driver disk in DF1/i);
    expect(all()).toMatch(/Rob Smith/);
  });
  it('names the firmware it needs', () => expect(all()).toMatch(/1\.11\.0/));
});

describe('send names the limits, Transfer, the expiry and the accepted risk', () => {
  it('send names the limits, Transfer, the expiry and the accepted risk', () => {
    const s = HELP_TOPICS.send.short + bodyText('send');
    expect(s).toMatch(/Transfer/);
    expect(s).toContain('Transfer RECEIVE');                  // the Shell form (Transfer 2.1)
    expect(s).not.toMatch(/\bReceive\b/);                     // beta testers never had Receive: no migration note
    expect(s).toMatch(/4 MB/);
    expect(s).toMatch(/24 hours/);
    expect(s).toMatch(/1\.15\.0/);
    expect(s).toMatch(/any computer on your network/);
    expect(s).toMatch(/keeps its older driver disk until the Amiga has been off/);
  });
});

describe('second-drive names the third option (spec 2026-10-12 §5)', () => {
  it('Network (PaulaNET), linked to its topic', () => {
    expect(HELP_TOPICS['second-drive'].short + bodyText('second-drive')).toMatch(/Network \(PaulaNET\)/);
    expect(renderToStaticMarkup(HELP_TOPICS['second-drive'].body as React.ReactElement)).toContain('href="/help#network"');
  });
});

describe('cover-image says what the upload accepts and what Revert does', () => {
  const all = () => HELP_TOPICS['cover-image'].short + ' ' + bodyText('cover-image');
  it('names the four types and the 2 MB cap', () => {
    expect(all()).toMatch(/PNG/); expect(all()).toMatch(/JPEG/); expect(all()).toMatch(/GIF/); expect(all()).toMatch(/WebP/);
    expect(all()).toMatch(/2 MB/);
  });
  it('names both buttons as they read on the page', () => {
    expect(all()).toMatch(/Change image/); expect(all()).toMatch(/Revert to default/);
  });
  it('says the choice is per organization, and that people you share with see it', () => {
    expect(all()).toMatch(/belongs to your organization/i);
    expect(all()).toMatch(/share your library with see yours/i);
  });
});

// Disk at startup (2026-10-19, src/lib/boot-disk.ts): the setting, what No disk does, and when it does not apply.
describe('boards explains Disk at startup', () => {
  it('names both choices, that No disk waits for a tap, and that an update or a network drop keeps the disk', () => {
    const b = bodyText('boards');
    expect(b).toMatch(/Disk at startup/);
    expect(b).toMatch(/Last disk/);
    expect(b).toMatch(/No disk/);
    expect(b).toMatch(/insert-disk screen/);
    expect(b).toMatch(/firmware update/);
    expect(b).toMatch(/Wi-Fi/);
    expect(b).toMatch(/1\.18\.1/);
  });
});

describe('help names Board settings (Devices C2)', () => {
  it('boards sends Disk at startup and deleting a board to Board settings, not to the card or a trash icon', () => {
    const b = bodyText('boards');
    expect(b).toMatch(/Board settings/);
    expect(b).toMatch(/Save to board/);
    expect(b).toMatch(/Delete device…\s+in\s+Board settings/);
    expect(b).not.toMatch(/trash icon/);
  });
  it('nfc: "No reader found?" names Board settings and its dot', () => {
    const b = bodyText('nfc');
    expect(b).toMatch(/Board settings/);
    expect(b).toMatch(/dot/);
  });
});

describe('boards explains the stuck-start line (fw 1.18.2 boot trail)', () => {
  it('names the card line and the firmware', () => {
    const t = bodyText('boards');
    expect(t).toMatch(/Previous start stopped at/);
    expect(t).toMatch(/1\.18\.2/);
  });
});

describe('help groups (C5 spec §3.1, Ruling 14)', () => {
  it("are the board's four plus Kickstart ROMs (2026-11-28), in this order, with these topics", () => {
    expect(HELP_GROUPS.map((g) => [g.id, g.name])).toEqual([
      ['drives', 'Drives'], ['roms', 'Kickstart ROMs'], ['disks', 'Library and disks'], ['network', 'Amiga networking'],
      ['server', 'This server'],
    ]);
    expect(HELP_GROUPS[0].topics).toEqual(['boards', 'wifi-networks', 'display', 'second-drive', 'orig-drive', 'quick-boot', 'next-disk', 'nfc', 'write-protect']);
    expect(HELP_GROUPS[1].topics).toEqual(['rom-boards', 'boot-menu', 'boot-menu-look', 'rom-files', 'romnet', 'combo-board']);
    expect(HELP_GROUPS[2].topics).toEqual(['library', 'files', 'write-back', 'disk-sets', 'hd-hfe', 'cover-image']);
    expect(HELP_GROUPS[3].topics).toEqual(['network', 'stash-net', 'amiga-disks', 'send', 'from-amiga']);
    expect(HELP_GROUPS[4].topics).toEqual(['preferences', 'agents', 'sharing', 'remote', 'own-server', 'about']);
  });
  it('put every topic in exactly one group, and HELP_ORDER is the groups flattened', () => {
    const all = HELP_GROUPS.flatMap((g) => g.topics);
    expect([...all].sort()).toEqual([...IDS].sort());
    expect(new Set(all).size).toBe(32);
    expect(HELP_ORDER).toEqual(all);
    expect(helpGroupOf('library').name).toBe('Library and disks');
    expect(helpGroupOf('write-protect').id).toBe('drives');
  });
});

describe('Kickstart ROM help (2026-11-28)', () => {
  it('rom-boards names the card, the row menu, Arrange, Add from ROM: and the quick switch', () => {
    const b = bodyText('rom-boards').replace(/\s+/g, ' ');
    for (const w of ['running', '★', 'not in ROM:', 'Restart into it now', 'Make default', 'Save to adapter', 'Arrange',
      'Add from ROM:', 'Remove from board', 'Ctrl+Amiga+Amiga', '8 s', 'Boot menu', 'Pair a device', 'wifirom-', 'wifirom-setup',
      'Board is offline', 'Amiga is off', 'Boot once', 'gone at the next reset', 'Boot once only restarts into it', '16-bit boards for now'])
      expect(b).toContain(w);
  });
  it('rom-files names both volumes, adding, removing and copying back, and that ROMs are copied', () => {
    const b = bodyText('rom-files').replace(/\s+/g, ' ');
    for (const w of ['ROM:', 'WIFIROM:', 'dump layout', 'Rename', 'download', 'add it', 'take it off', 'sends it back', 'never moved',
      'Machine: not set', '16-bit or 32-bit', 'reaches no board until you do'])
      expect(b).toContain(w);
  });
  it('boot-menu names the ways in, the keys, Set default staying open, the settings and the chip RAM kept', () => {
    const b = bodyText('boot-menu').replace(/\s+/g, ' ');
    for (const w of ['Show boot menu', 'right mouse button', 'Help', 'Return', 'Set default', 'menu stays', 'Esc',
      'Board settings', 'Name on the Amiga', "Hide from the Amiga", '5-60 s', 'without Wi-Fi', 'Amiga is on', '32 KB', 'RAD:'])
      expect(b.replace(/&apos;|’/g, "'")).toContain(w.replace(/’/g, "'"));
  });
  it('boot-menu names the trigger choices and why, the start-up keys, the menu winning and the firmware needed (2026-11-28)', () => {
    const b = bodyText('boot-menu').replace(/\s+/g, ' ').replace(/&apos;|’/g, "'");
    for (const w of ['Some cards use these too', 'Hotkey for boot menu', 'right button (default)', 'left button', 'Del',
      'right button or Help', 'Start-up keys', 'Start-up key…', 'F1-F10', 'one ROM per key',
      'Hold that key at power-on or reset to boot the ROM once', 'the default stays', 'the menu wins',
      "need the latest firmware", 'refuses the left button and Del', 'ignores start-up keys'])
      expect(b).toContain(w);
  });
  it('each topic says a board belongs to one machine: its own card, menu settings and ROM: folder (webadf#8)', () => {
    const norm = (id: HelpTopicId) => bodyText(id).replace(/\s+/g, ' ');
    expect(norm('rom-boards')).toContain('Each board belongs to one Amiga, with its own card');
    expect(norm('boot-menu')).toContain('ROM: lists your ROMs for that Amiga');
    expect(norm('boot-menu')).toContain('Kept per board');
    expect(norm('rom-files')).toContain('lists your ROM boards, each in its own Amiga');
    expect(norm('rom-files')).toContain('offers Boot once on each 16-bit board for its machine');
  });
  it('boot-menu names the ROM: folder: 16-bit boards, pages as you scroll, on board at once, others fetched, Esc back then out (2026-11-28)', () => {
    const b = bodyText('boot-menu').replace(/\s+/g, ' ');
    for (const w of ['The ROM: folder', 'On a 16-bit board', 'pages loading as you scroll', 'marked on board', 'boot at once',
      'fetched over Wi-Fi', 'boot once (K keeps one)', 'Esc or Cancel goes back out of the folder', 'again leaves the menu'])
      expect(b).toContain(w);
    // The inline library rows are gone.
    expect(b).not.toContain('stops on a ROM: row');
  });
});

describe('sharing and remote help', () => {
  it('sharing names the reachability options, the certificates, what recipients can do, and Revoke', () => {
    const b = HELP_TOPICS.sharing.short + ' ' + bodyText('sharing').replace(/\s+/g, ' ');
    for (const w of ['443', 'reverse proxy', 'Tailscale Funnel', 'Cloudflare Tunnel', 'internal certificate', 'link', 'copy', 'Revoke']) expect(b).toContain(w);
  });
  it('remote names Add, Mount, Send, Download, the copy that becomes yours, and Access ended', () => {
    const b = HELP_TOPICS.remote.short + ' ' + bodyText('remote').replace(/\s+/g, ' ');
    for (const w of ['Add', 'Mount', 'Send', 'Download', 'yours', 'Access ended']) expect(b).toContain(w);
  });
  it('preferences names the Files section (increment 4)', () => {
    expect(bodyText('preferences')).toMatch(/Files\.\s+Its own section sets the panes Files opens with/);
  });
});

describe('Files help (increment 4)', () => {
  it('files names the three places, copy and move, Shift after the drag starts, the strip, the filter, the keys and the phone', () => {
    const b = bodyText('files').replace(/\s+/g, ' ');
    for (const w of ['STASH:', 'NET:', 'LIBRARY:', 'Copy', 'Move', 'hold Shift after the drag has started', 'Replace, Skip or Keep both',
      'one new version', 'Undo', 'Eject to edit', 'Protect', 'Info', 'filter box', 'Show .info', 'F5', 'F6', 'F7', 'F2', '/ filters',
      'Space', 'Backspace', 'Tab', 'Left', 'Right', 'Copy to…', 'Move to…', 'Settings › Account › Files']) expect(b).toContain(w);
  });
  it('files says how to go up: the Up one level row and the left edge, and no arrow in the title bar (spec 2026-11-02)', () => {
    const b = bodyText('files').replace(/\s+/g, ' ');
    for (const w of ['Up one level', 'left edge']) expect(b).toContain(w);
    expect(b).not.toMatch(/title bar[^.]*(arrow|↑)|(arrow|↑)[^.]*title bar/);
  });
  it('files names the source and destination, the device column, filing into collections and Create ADF (Files 2 §6)', () => {
    const b = bodyText('files').replace(/\s+/g, ' ');
    for (const w of ['source', 'dark title bar', 'device column', 'collections as folders', 'Move a title onto a collection',
      'Copy files it in both', 'Makedir on LIBRARY: makes a collection', 'Create ADF…', 'STASH: join the library']) expect(b).toContain(w);
    expect(b).not.toMatch(/→|←|middle column/);
  });
  it('library never says a disk was already in the library (a disk it had reads Added like any other, spec §5)', () => {
    expect(bodyText('library').replace(/\s+/g, ' ')).not.toMatch(/already in the library/i);
  });
  it('stash-net names the limits, archives, Add to library, the marks, sending by copy and the key digits', () => {
    const b = HELP_TOPICS['stash-net'].short + bodyText('stash-net').replace(/\s+/g, ' ');
    for (const w of ['30 days', '500 files', '256 MB', '20 MB', '4 MB', '1,000 files', '128 MB', 'read-only', 'Add to library',
      'dropped', '1.15.0', 'Delete cancels', 'key AB12', 'cannot be undone', 'paste a URL',
      'Nothing is copied out of a board’s Queue', 'On firmware 1.19.0 or newer a board s row shows four digits of its key'])
      expect(b).toContain(w);
  });
  it('library says Add disks takes a URL', () => {
    expect(bodyText('library').replace(/\s+/g, ' ')).toContain('Add disks , which also takes a URL');
  });
  it('the new topics never say drive in their title or short (the help filter test pins drive to four topics)', () => {
    for (const id of ['files', 'stash-net', 'amiga-disks'] as const) expect(HELP_TOPICS[id].title + HELP_TOPICS[id].short).not.toMatch(/drive/i);
  });

  it('files points to the Amiga\'s disks topic for browsing and writing, and no longer explains them itself', () => {
    const b = bodyText('files').replace(/\s+/g, ' ');
    expect(b).toContain('The Amiga’s disks');
    for (const w of ['Ctrl-R', 'Firmware 1.23', 'Let the web app change my disks']) expect(b).not.toContain(w);
  });

  // NET: volumes (spec 2026-10-30, 2026-10-31 incl. §9) and Transfer 2.7 (plan 2026-11-01-transfer-2-7): reading, writing,
  // what Move and Delete take, and Transfer as a commodity.
  it('amiga-disks says how to browse: its needs, the Read box, Refresh, the 2-minute cache', () => {
    const b = bodyText('amiga-disks').replace(/\s+/g, ' ');
    for (const w of ['firmware 1.22', 'Transfer 2.3', 'Read', 'a few seconds', '2 minutes', 'Refresh', 'Ctrl-R', 'Queue'])
      expect(b).toContain(w);
  });
  it('amiga-disks says how to write: its needs, the Write box, Delete cannot be undone, what a Move removes', () => {
    const b = bodyText('amiga-disks').replace(/\s+/g, ' ');
    for (const w of ['Firmware 1.23', 'Transfer 2.5', 'Write', 'Makedir', 'Rename', 'Protect', 'cannot be undone',
      'the .info', 'write-protected', 'only what it copied', 'Transfer 2.6', 'kept']) expect(b).toContain(w);
    expect(b).not.toContain('Let the web app change my disks');
  });
  it('amiga-disks says unticking Write stops a copy and leaves the old file, and how to start Transfer from Workbench', () => {
    const b = bodyText('amiga-disks').replace(/\s+/g, ' ');
    for (const w of ['Unticking Write', 'old file', 'Transfer 2.7', 'WBStartup', 'CX_POPUP=NO', 'Exchange', 'Ctrl-Alt-W'])
      expect(b).toContain(w);
  });

  it("stash-net points to Files for a board's volumes, and sends go into its Queue (NET: volumes)", () => {
    const b = bodyText('stash-net').replace(/\s+/g, ' ');
    for (const w of ['Queue', 'The Amiga’s disks']) expect(b).toContain(w);
  });

  it('files says a title already in the target collection is skipped and stays put', () => {
    expect(bodyText('files').replace(/\s+/g, ' ')).toMatch(/already (there|in it)[^.]*skipped|skipped[^.]*already/i);
  });

  it('library says collection names must differ, ignoring case', () => {
    expect(bodyText('library').replace(/\s+/g, ' ')).toMatch(/names? must differ[^.]*case/i);
  });

  it('files: a disk copied onto a volume, in the words the person meets (spec 2026-11-02)', () => {
    const text = bodyText('files');
    for (const said of ['folder named like its row', 'Show All Files', 'Replace leaves other files in the folder', 'At most 8 disks at a time', 'damaged directory', 'file over 4 MB', 'cannot be read whole']) expect(text).toContain(said);
  });
});

describe('Boot menu look help (2026-11-30)', () => {
  it('boot-menu-look names where, the layouts, the presets and the four roles, rounding, Show and the firmware needed', () => {
    const b = bodyText('boot-menu-look').replace(/\s+/g, ' ').replace(/&apos;|’/g, "'");
    for (const w of ['Board settings', 'Look', 'preview', 'List', 'Icons', 'up to four ROM chips', 'Kickstart version',
      'The ROM: folder is the last icon', 'opens as a list', 'Kickstart 2.0', 'Workbench 1.3', 'Dark', 'Background', 'Text',
      'Light', 'Accent', '4 bits a channel', 'notes column', 'key hints line', "latest firmware", 'Amiga is on'])
      expect(b).toContain(w);
  });
});

// Review 2026-12-02 item 20: what the 280-word cap had cut from boards is back; the combined board has its own topic.
describe('boards and the combined board (review 2026-12-02)', () => {
  it('boards names Get started, the setup page address and Your own server, and links the combined board', () => {
    const b = bodyText('boards').replace(/\s+/g, ' ');
    expect(b).toMatch(/A new board shows Get started/);
    expect(b).toMatch(/http:\/\/192\.168\.4\.1/);
    expect(b).toMatch(/your own server/i);
    const html = renderToStaticMarkup(HELP_TOPICS.boards.body as React.ReactElement);
    expect(html).toContain('href="/help#own-server"');
    expect(html).toContain('href="/help#combo-board"');
  });
  it('rom-boards has its cut lines back and leaves the rescue to combo-board', () => {
    const b = bodyText('rom-boards').replace(/\s+/g, ' ');
    for (const w of ['boot menu s name and hiding', 'without affecting the Amiga', 'reported its ROMs yet']) expect(b).toContain(w);
    expect(b).not.toMatch(/SWD/);
  });
  it('combo-board says the card Power words and the rescue line as the card shows them', async () => {
    const { floppyPowerText } = await import('@/lib/floppy-power');
    const b = bodyText('combo-board').replace(/\s+/g, ' ');
    expect(b).toContain(floppyPowerText(true)!);
    expect(b).toContain(floppyPowerText(false)!);
    expect(b).toContain('rescuing over SWD… NN%');
    expect(b).toMatch(/once per power-on/);
    expect(b).toMatch(/never over an adapter with working firmware/);
  });
});
