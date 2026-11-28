// The bus a ROM's name suggests. Client-safe and pure (Files shows it beside a ROM whose machine is not set).

/**
 * The 32-bit machine a ROM's name says it was made for: the A1200, A3000(T), A4000(T) or CD32 say so in its file name as
 * a rule ("kick.a1200.46", "A4000.47.102", "Kickstart v3.1 rev 40.70 (1993)(Commodore)(A4000)"). A whole token only;
 * null when the name says nothing. Only ever a suggestion: people build their own ROMs and name them as they like.
 */
export function machineFromName(name: string | null | undefined): { bus: 32; machine: string } | null {
  if (!name) return null;
  const m = /(?:^|[^a-z0-9])(a1200|a3000t?|a4000t?|cd32)(?:[^a-z0-9]|$)/i.exec(name);
  return m ? { bus: 32, machine: m[1].toUpperCase() } : null;
}

/** The bus a name suggests (32 for a 32-bit machine's name), or null. */
export function busFromName(name: string | null | undefined): 16 | 32 | null {
  return machineFromName(name)?.bus ?? null;
}
