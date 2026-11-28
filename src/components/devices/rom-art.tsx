import { useId } from 'react';

/**
 * The ROM board's drawing (wifirom#16), in the drive art's manner (drive-art.tsx): a picture of hardware, so its
 * colours are literal; only the status LED follows the tokens. The wifirom adapter as it sits in the Amiga: a green
 * board in the black DIP-40 Kickstart socket, the RP2350 and its flash chip on it, the SWD header, a status LED, and a
 * Kickstart sticker with the running image's version. A 32-bit board (A1200/A4000) is a pair: two adapters, HI and LO.
 *
 * LED: green online; amber when the board is up but the Amiga is off (or an adapter isn't answering yet); red offline.
 */
export type RomArtLed = 'online' | 'amiga_off' | 'offline';

export const ROM_ART_W = 304;
const H1 = 132;   // one adapter
const H2 = 176;   // a pair

export function RomArt({ name, led, bus, version }: {
  name: string; led: RomArtLed; bus: 16 | 32;
  /** The running image's version for the sticker, e.g. "40.63"; null: none known. */
  version: string | null;
}) {
  const uid = useId().replace(/:/g, '');
  const pcbId = `raPcb${uid}`, glowId = `raGlow${uid}`, stickerId = `raSticker${uid}`;
  const ledColour = led === 'online' ? 'var(--online-dot)' : led === 'amiga_off' ? 'var(--amber-text)' : 'var(--danger-fg)';
  const pair = bus === 32;
  const h = pair ? H2 : H1;
  const aria = `${name}, ${led === 'online' ? 'online' : led === 'amiga_off' ? 'online, Amiga off' : 'offline'}, ` +
    `${pair ? 'a 32-bit pair of adapters' : 'one adapter'}${version ? `, running Kickstart ${version}` : ''}`;
  return (
    <svg viewBox={`0 0 ${ROM_ART_W} ${h}`} width="100%" role="img" aria-label={aria} data-testid="rom-art"
         style={{ display: 'block', height: 'auto', maxWidth: ROM_ART_W }}>
      <defs>
        <linearGradient id={pcbId} x1="0" y1="0" x2="0" y2="1">
          <stop offset="0" stopColor="#2E7D4F" /><stop offset="1" stopColor="#1F5E3A" />
        </linearGradient>
        <linearGradient id={stickerId} x1="0" y1="0" x2="0" y2="1">
          <stop offset="0" stopColor="#FBF8F1" /><stop offset="1" stopColor="#EDE6D6" />
        </linearGradient>
        <radialGradient id={glowId}>
          <stop offset="0" style={{ stopColor: ledColour }} stopOpacity="0.7" />
          <stop offset="1" style={{ stopColor: ledColour }} stopOpacity="0" />
        </radialGradient>
      </defs>
      <ellipse cx="152" cy={h - 8} rx="140" ry="6" fill="#24211B" opacity="0.10" />
      {pair ? (
        <>
          <Adapter y={6} pcb={pcbId} sticker={stickerId} glow={glowId} led={ledColour} version={version} half="HI" />
          <Adapter y={90} pcb={pcbId} sticker={stickerId} glow={glowId} led={ledColour} version={version} half="LO" />
        </>
      ) : (
        <Adapter y={18} pcb={pcbId} sticker={stickerId} glow={glowId} led={ledColour} version={version} half={null} />
      )}
    </svg>
  );
}

/** One adapter in its socket, its top edge at y: 80 units tall with the socket's pins. */
function Adapter({ y, pcb, sticker, glow, led, version, half }: {
  y: number; pcb: string; sticker: string; glow: string; led: string; version: string | null; half: 'HI' | 'LO' | null;
}) {
  const pins = Array.from({ length: 20 }, (_, i) => 34 + i * 12);
  return (
    <g transform={`translate(0 ${y})`}>
      {/* The socket: black, its legs showing under the board's long edges. */}
      {pins.map((x) => (
        <g key={x}>
          <rect x={x} y="4" width="5" height="7" rx="1" fill="#B9B3A6" />
          <rect x={x} y="67" width="5" height="7" rx="1" fill="#B9B3A6" />
        </g>
      ))}
      <rect x="26" y="9" width="252" height="60" rx="4" fill="#1C1B18" />
      {/* The adapter board. */}
      <rect x="16" y="14" width="272" height="52" rx="6" fill={`url(#${pcb})`} />
      <rect x="16.5" y="14.5" width="271" height="51" rx="5.5" fill="none" stroke="#ffffff" strokeOpacity="0.18" />
      {/* Traces, faint. */}
      <g stroke="#5FAF7E" strokeOpacity="0.35" strokeWidth="1" fill="none">
        <path d="M70 26 H104 V22 H132" /><path d="M70 54 H110 V58 H140" /><path d="M200 30 H232 V46 H250" />
      </g>
      {/* The RP2350 (QFN), and its flash chip (SOIC-8). */}
      <rect x="32" y="22" width="36" height="36" rx="3" fill="#121212" />
      <rect x="34" y="24" width="32" height="32" rx="2" fill="none" stroke="#3A3A3A" />
      <circle cx="38" cy="28" r="1.6" fill="#555" />
      <text x="50" y="43" textAnchor="middle" fontFamily="var(--font-mono), monospace" fontSize="5.5" fill="#8A8A8A">RP2350</text>
      <rect x="78" y="30" width="20" height="20" rx="2" fill="#151515" />
      {[33, 38, 43, 48].map((yy) => (
        <g key={yy}>
          <rect x="75" y={yy - 1} width="3" height="2" fill="#C8B98A" />
          <rect x="98" y={yy - 1} width="3" height="2" fill="#C8B98A" />
        </g>
      ))}
      {/* The Kickstart sticker. */}
      <rect x="112" y="20" width="104" height="40" rx="3" fill={`url(#${sticker})`} />
      <rect x="112" y="20" width="104" height="40" rx="3" fill="none" stroke="#CFC5B0" />
      <text x="164" y="35" textAnchor="middle" fontFamily="var(--font-mono), monospace" fontSize="9" letterSpacing="1.4" fill="#3B362C">
        KICKSTART
      </text>
      <text x="164" y="50" textAnchor="middle" fontFamily="var(--font-mono), monospace" fontSize="9" fill="#7A7262"
            data-testid="rom-art-version">
        {version ?? '—'}
      </text>
      {half && (
        <text x="236" y="58" textAnchor="middle" fontFamily="var(--font-mono), monospace" fontSize="8" fontWeight="700" fill="#E9F3EC">
          {half}
        </text>
      )}
      {/* The SWD header and the status LED. */}
      {[0, 1, 2].map((i) => (
        <rect key={i} x={256 + i * 8} y="22" width="5" height="5" rx="1" fill="#D9C27A" />
      ))}
      <circle cx="266" cy="48" r="11" fill={`url(#${glow})`} />
      <circle cx="266" cy="48" r="3.4" style={{ fill: led }} data-testid="rom-art-led" />
      <text x="236" y="30" textAnchor="middle" fontFamily="var(--font-mono), monospace" fontSize="6" letterSpacing="1" fill="#E9F3EC" opacity="0.8">
        wifirom
      </text>
    </g>
  );
}
