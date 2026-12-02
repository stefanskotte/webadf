// romnet from the web app (2026-12-02): Board settings' ROM section switches romnet -- the Amiga on IPv4 through the ROM
// adapter and this board's Wi-Fi -- on or off, on a wifirom main board (where the USB console's `rom net on|off` still
// works too) and on a combined board (which has no console). Client-safe: no database import here; the write is in
// net-store.ts.
//
// The wire (THE CONTRACT; wifi-rom mainboard net_setting.h): the board polls with ?romNetAck=<seq it holds>; every body
// to such a poll carries "romNet":{"seq":N,"on":B,"port":"A"|"B"}; a seq other than its ack is applied and kept with
// the switch and the port (a port the board hasn't fitted is ignored: it keeps its own), so a
// later console word stands until the next save here. seq 0 means never saved here: the board keeps its own switch (on
// on a combined board, off on a main board until the console or this turns it on) and only resets its ack. The board
// reports {"on","port","ack","live"} as the `rom` object's `net` (rom_state.net).
import type { RomState } from './state';

export type RomNetPort = 'A' | 'B';
export type RomNetDevice = { romNet: boolean; romNetVersion: number; romNetPort?: string; romState: RomState | null };
export type RomNetChoice = { on: boolean; port: RomNetPort };

/** The board can take the switch from here: its report carries `net` (firmware with the web app's switch). */
export function romNetCapable(d: { romState: RomState | null }): boolean {
  return !!d.romState?.net;
}

/** What the control starts from: the last save here, or the board's own switch while nothing was saved here. */
export function romNetValue(d: RomNetDevice): boolean {
  return d.romNetVersion > 0 ? d.romNet : d.romState?.net?.on ?? false;
}

/** The port the control starts from: the last save here, else the board's own. */
export function romNetPortValue(d: RomNetDevice): RomNetPort {
  const p = d.romNetVersion > 0 ? d.romNetPort : d.romState?.net?.port;
  return p === 'B' ? 'B' : 'A';
}

/** The board has two adapter ports fitted (its diag says so): only then is there a port to choose. */
export function romNetTwoPorts(d: { romState: RomState | null }): boolean {
  return (d.romState?.diag?.ports.filter((p) => p.fit).length ?? 0) >= 2;
}

/** A save the board has not taken yet: its reported ack is not the saved cursor. */
export function romNetPending(d: RomNetDevice): boolean {
  return d.romNetVersion > 0 && d.romState?.net?.ack !== d.romNetVersion;
}

/** What the board does now, in words: both values of the state (running, or why not). */
export function romNetStatus(d: { romState: RomState | null }): string {
  const n = d.romState?.net;
  if (!n) return 'Not reported yet';
  if (!n.on) return 'Off';
  return n.live ? `On: the Amiga is on the network through adapter ${n.port}`
    : `On, waiting for adapter ${n.port} to answer (the Amiga off, or its firmware has no romnet)`;
}

export const ROM_NET_OPTIONS: { value: boolean; label: string }[] = [
  { value: true, label: 'On' },
  { value: false, label: 'Off' },
];

export const ROM_NET_HINT: Record<'on' | 'off', string> = {
  on: 'The Amiga gets a network through the ROM adapter (romnet.device): address 10.42.0.2, gateway and DNS 10.42.0.1, out through this board’s Wi-Fi. Transfer can use it.',
  off: 'No network through the ROM adapter. The Amiga’s romnet.device finds no router.',
};

export type SaveRomNetOutcome = { version: number } | 'not_found' | 'not_capable';
