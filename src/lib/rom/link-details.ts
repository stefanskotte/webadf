// Board settings' "ROM link details" (2026-12-02): the `rom` object's diag (wifi-rom mainboard rom_report.h
// rom_diag_t) and its adapter firmware, in words -- what the main board's USB console showed with `rom status`, the
// ports line and `rom net stats`, for every board that hosts adapters (the combined board has no console). Client-safe.
import type { RomState } from './state';

/** link_status.h's codes, as the console words them (adapter_link.c link_status_str). */
export function linkStatusWord(code: number | undefined): string {
  switch (code) {
    case undefined: return 'not asked';
    case 0: return 'ok';
    case 1: return 'unknown command';
    case 2: return 'bad arguments';
    case 3: return 'no space';
    case 4: return 'CRC mismatch';
    case 5: return 'out of order';
    case 6: return 'flash write failed';
    case 7: return 'busy';
    case 100: return 'not powered';
    case 101: return 'no answer';
    case 102: return 'garbled answer';
    case 103: return 'link in use';
    case 104: return 'banner or boot menu up';
    default: return `status ${code}`;
  }
}

/** The link clock, in words: "4.0 MHz (fast)", "1.0 MHz (fell back from fast)". */
export function linkClockWords(sck: number | undefined, fellBack: boolean | undefined): string {
  if (!sck) return 'not set';
  const mhz = `${(sck / 1e6).toFixed(1)} MHz`;
  if (fellBack) return `${mhz} (fell back from fast after errors)`;
  return sck >= 4_000_000 ? `${mhz} (fast)` : `${mhz} (slow: the adapter's firmware is older, or not answered yet)`;
}

export type DetailRow = { label: string; value: string; testId: string };
export type DetailGroup = { title: string; rows: DetailRow[] };

/** The details as groups of rows: one per adapter port, then romnet. [] when the board sends no diag. */
export function romLinkDetails(st: RomState | null): DetailGroup[] {
  const d = st?.diag;
  if (!d) return [];
  const groups: DetailGroup[] = [];
  d.ports.forEach((p, i) => {
    const port = 'AB'[i] ?? String(i + 1);
    const key = port.toLowerCase();
    if (!p.fit) {
      groups.push({ title: `Port ${port}`, rows: [{ label: 'Port', value: 'Not fitted on this board', testId: `rom-diag-${key}-fit` }] });
      return;
    }
    // adapterFw / adapterFwState run in the order of `adapters`: by port on a pair, the one powered port otherwise.
    const slot = st!.adapterFw && st!.adapterFw.length > 1 ? i : 0;
    const rows: DetailRow[] = [
      { label: 'Power', value: p.pw ? 'On' : 'Off (the Amiga is off, or no adapter)', testId: `rom-diag-${key}-power` },
      { label: 'Hello / list', value: `${linkStatusWord(p.hello)} / ${linkStatusWord(p.list)}`, testId: `rom-diag-${key}-answers` },
      { label: 'Missed in a row', value: String(p.miss ?? 0), testId: `rom-diag-${key}-miss` },
      { label: 'Link clock', value: linkClockWords(p.sck, p.fb), testId: `rom-diag-${key}-clock` },
    ];
    if (p.reads !== undefined) {
      rows.push({
        label: 'Amiga bus',
        value: `${p.reads.toLocaleString('en-US')} reads, ${(p.late ?? 0).toLocaleString('en-US')} late, ${(p.sw ?? 0).toLocaleString('en-US')} ROM switches`,
        testId: `rom-diag-${key}-bus`,
      });
    }
    if (p.pw) {
      rows.push({ label: 'Adapter firmware', value: st!.adapterFw?.[slot] ?? 'Not reported', testId: `rom-diag-${key}-fw` });
      const fwState = st!.adapterFwState?.[slot];
      if (fwState) rows.push({ label: 'Firmware update', value: fwState, testId: `rom-diag-${key}-fwstate` });
    }
    groups.push({ title: `Port ${port}`, rows });
  });
  const rn = d.rn;
  if (rn) {
    const n = (v: number) => v.toLocaleString('en-US');
    groups.push({
      title: 'romnet',
      rows: [
        { label: 'Link', value: rn.on ? `On, adapter ${rn.port}${rn.open ? ': the Amiga’s driver is talking' : ': no session open'}` : 'Off', testId: 'rom-diag-rn-link' },
        { label: 'Frames', value: `${n(rn.up)} up, ${n(rn.down)} down, ${n(rn.drop)} dropped, ${n(rn.refused)} refused, ${n(rn.err)} link errors (${n(rn.polls)} polls)`, testId: 'rom-diag-rn-frames' },
        { label: 'NAT', value: `${n(rn.natOut)} out, ${n(rn.natIn)} in, ${n(rn.natDrop)} dropped, ${n(rn.live)} live`, testId: 'rom-diag-rn-nat' },
      ],
    });
  }
  return groups;
}
