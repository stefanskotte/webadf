// One Amiga, two boards: the link preference, client-safe (amiga-link.ts has the server side).
export const LINK_PREFERS = ['auto', 'floppy', 'rom'] as const;
export type LinkPrefer = (typeof LINK_PREFERS)[number];
export const asLinkPrefer = (v: string | null | undefined): LinkPrefer => (v === 'floppy' || v === 'rom' ? v : 'auto');
