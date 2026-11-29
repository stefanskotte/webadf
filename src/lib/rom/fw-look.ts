// What a ROM board's card says about its firmware (wifirom OTA, Task 5): the main board's version and its automatic
// update, and each adapter's version and update state (the main board's adapter_update.h words), and whether
// "Update adapters now" is offered. Pure and client-safe (no @/db): the card, the jobs route and the tests read it.
import { firmwareLabel, type FirmwareState } from '@/lib/firmware-state';
import { isTestBuild } from '@/lib/firmware-github-release';
import type { RomState } from './state';
import type { RomJobView } from './types';
import { jobState, SETTLED_NEWS_MS } from './card-look';

/** "0.2.1+gabc1234" -> "0.2.1": the card's words drop the build suffix (the full string is the title). */
const short = (v: string) => v.replace(/\+.*$/, '');

/** The main board's own update error, in words (rom_fw.c / the floppy's fw_update.c strings). */
export function romUpdateErrorWords(error: string | null): string {
  if (!error) return 'the board did not say why';
  const failedHere = /^refused: release (\S+) failed on this board$/.exec(error);
  if (failedHere) return `${short(failedHere[1])} failed on this board before, so it is not tried again; the next release will be`;
  const reverted = /^reverted: (.*)$/.exec(error);
  if (reverted) return `the new firmware did not keep running (${reverted[1]}), so the board went back to its old firmware`;
  if (error === 'refused: this board cannot update') return 'this board cannot update over the air: install it over USB once';
  return error;
}

export interface RomMainFirmware {
  updateProtocol: number | null;
  firmwareVersion: string | null;
  desiredFirmwareVersion: string | null;
  firmwareUpdateState: string | null;
  firmwareUpdateError: string | null;
}

/**
 * The main board's firmware line. An update is automatic (fw-offer-rules.ts), so there is no button: while it runs,
 * "Updating to 0.2.1…"; a failure says why; otherwise the version against wifirom's line.
 */
export function romMainFirmwareText(d: RomMainFirmware, state: FirmwareState): { text: string; busy: boolean; warn: boolean } {
  const to = d.desiredFirmwareVersion;
  if (d.firmwareUpdateState === 'failed') {
    return { text: `${to ? `Update to ${short(to)}` : 'Update'} failed: ${romUpdateErrorWords(d.firmwareUpdateError)}`, busy: false, warn: true };
  }
  if (to && d.firmwareVersion !== to) {
    const how = d.firmwareUpdateState === 'downloading' ? ' (downloading)'
      : d.firmwareUpdateState === 'applying' ? ' (restarting into it: leave the power on)' : '';
    return { text: `Updating to ${short(to)}…${how}`, busy: true, warn: false };
  }
  // The new version runs on trial until it keeps itself (it reports "applying" until then).
  if (to && d.firmwareUpdateState === 'applying') return { text: `Updating to ${short(to)}… (trying it out)`, busy: true, warn: false };
  if (state.kind === 'behind') {
    const next = short(state.latest.version);
    // Only a bench org sees a TEST build, and only a request sends one (the card's "Update to" button).
    if (isTestBuild(state.latest.notes)) return { text: `fw ${short(state.version)} · test build ${next} available`, busy: false, warn: false };
    return d.updateProtocol && d.updateProtocol >= 1
      ? { text: `fw ${short(state.version)} · updating to ${next} by itself`, busy: true, warn: false }
      : { text: `fw ${short(state.version)} · ${next} is out: this board needs one USB install (wifirom-main-install.uf2)`, busy: false, warn: true };
  }
  return { text: firmwareLabel(state), busy: false, warn: false };
}

export type AdapterFwTone = 'ok' | 'busy' | 'warn' | 'plain';

export interface AdapterFwLine {
  /** "Adapter", or "Adapter A" / "Adapter B" for a 32-bit pair. */
  label: string;
  /** The version it runs (build suffix dropped), or null when the board doesn't know it. */
  version: string | null;
  /** Its update state in words; empty when there is nothing to say. */
  words: string;
  tone: AdapterFwTone;
  /** Due or staged: "Update adapters now" would install it. */
  updatable: boolean;
}

/** One adapter's update state (adapter_update.h) in words. Unknown words are shown as they are. */
export function adapterFwWords(state: string | null): { words: string; tone: AdapterFwTone; updatable: boolean } {
  if (!state) return { words: '', tone: 'plain', updatable: false };
  if (state === 'current') return { words: 'up to date', tone: 'ok', updatable: false };
  if (state === 'due') return { words: 'update waiting: Update adapters now installs it', tone: 'warn', updatable: true };
  const pct = /^updating (\d{1,3})%$/.exec(state);
  if (pct) return { words: `copying the new firmware… ${pct[1]}%`, tone: 'busy', updatable: false };
  const staged = /^staged (\S+)$/.exec(state);
  if (staged) {
    return { words: `${short(staged[1])} is ready: it starts when the Amiga is next switched on, or Update adapters now`, tone: 'busy', updatable: true };
  }
  const failed = /^failed: (.+)$/.exec(state);
  if (failed) return { words: `update failed: ${failed[1]}`, tone: 'warn', updatable: false };
  if (state === 'needs SWD install') {
    return { words: 'needs a one-time SWD install (tools/swd.sh install) before it can update over the link', tone: 'warn', updatable: false };
  }
  return { words: state, tone: 'plain', updatable: false };
}

/** Each adapter's firmware line, in the order of `adapters`; an absent adapter with nothing known is left out. */
export function adapterFirmwareLines(st: RomState): AdapterFwLine[] {
  const n = st.adapters.length;
  const out: AdapterFwLine[] = [];
  for (let i = 0; i < n; i++) {
    const version = st.adapterFw?.[i] ?? null;
    const w = adapterFwWords(st.adapterFwState?.[i] ?? null);
    if (st.adapters[i] === 'absent' && !version && !w.words) continue;
    out.push({ label: n === 2 ? `Adapter ${i === 0 ? 'A' : 'B'}` : 'Adapter', version: version ? short(version) : null, ...w });
  }
  return out;
}

/**
 * Whether "Update now" has something to install: an adapter due or staged (all of them, or the one on `port` of a
 * 32-bit pair; slot 0 is port A). The card shows the button, and the jobs route refuses the job, by this one rule.
 */
export function adapterFwUpdatable(st: Pick<RomState, 'adapters' | 'adapterFwState'>, port: 'a' | 'b' | null = null): boolean {
  const states = st.adapterFwState ?? [];
  const slots = port !== null && st.adapters.length === 2 ? [port === 'a' ? 0 : 1] : states.map((_, i) => i);
  return slots.some((i) => adapterFwWords(states[i] ?? null).updatable);
}

/** The confirm before "Update adapters now" (the user's rule: never under a running Amiga without asking). */
export const UPDATE_ADAPTERS_TITLE = 'Update the adapters now?';
export const UPDATE_ADAPTERS_WORDS = 'The Amiga loses its ROM for a moment and needs a reset afterwards.';
/** After the job: what to do next. */
export const ADAPTERS_UPDATED_WORDS = 'Adapters updated: reset the Amiga (Ctrl-Amiga-Amiga) to start it again.';

/**
 * The adapters' Update now job as the card shows it: on its way (the button waits), or done within the hour (say to
 * reset the Amiga). A failure is the card's job problem strip (card-look.ts jobProblem), like any other job's.
 */
export function adapterJobNews(jobs: RomJobView[], now: number): 'running' | 'done' | null {
  const newest = jobs.filter((j) => j.kind === 'fwadapter').sort((a, b) => b.seq - a.seq)[0];
  if (!newest) return null;
  const s = jobState(newest, now);
  if (s === 'pending' || s === 'sent') return 'running';
  if (s === 'done' && now - Date.parse(newest.doneAt ?? newest.createdAt) <= SETTLED_NEWS_MS) return 'done';
  return null;
}
