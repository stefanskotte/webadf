#pragma once
/*
 * SPIKE (boot menu phase 1): back up a block of chip RAM into the adapter and restore it.
 * Shared by banner/spike.S (68000) and spike.c. Throwaway quality; see the spike report.
 *
 * The program replaces the banner's block (banner_layout.h: entry at BANNER_BLOCK, FINAL loop and MAGIC
 * hand-over in the same places, so romswitch's hand_over works unchanged).
 *
 * Channel 68000 -> adapter: one byte per handshake. To send byte number n (0, 1, 2, ...) with value b,
 * the 68000 reads the ROM word at SPIKE_CHAN + 2 * ((n & 1) << 8 | b) and then polls SK_ACK until it
 * reads (n + 1) & 0xffff, reading the channel word again on every turn (each turn is a retry). The adapter
 * takes a channel read whose parity bit is n & 1 as byte n, stores it, and sets SK_ACK to n + 1; reads with
 * the other parity are the previous byte seen again (the 68000 still polling) and are ignored. So a read
 * seen twice, or missed by the adapter's sampling, costs a turn and never a byte.
 *
 * Stream:  bytes [0, SPIKE_LEN)            the region, word by word, high byte first
 *          4 bytes                          the 68000's checksum of the region (big-endian)
 *            -> adapter writes SK_CNT, SK_SUM (its own) and SK_STATUS (OK/BAD) before acking the last byte;
 *               the 68000 writes RAM only if STATUS is OK, CNT is SPIKE_LEN and SUM equals its own sum
 *          1 byte 'R'                       restore starts (for the adapter's timing)
 *          7 bytes report                   'P' or 'F', retries u32, mismatched words u16 (big-endian)
 * Checksum: s = 0; per 16-bit word w: s = rotl32(s, 1) + w.
 * Back to the image: FINAL loop / MAGIC, as the banner.
 * A reset while it runs: if the backup was confirmed, the adapter sets SK_STATUS to RESTORE and SK_ACK to the
 * byte count, so the program, started again, skips the backup and restores from the adapter's copy.
 */
#define SPIKE_REGION   0x40000   // chip RAM: 256 KB in, the middle of the first 512 KB
#define SPIKE_LEN      0x8000    // 32 KB
#define SPIKE_BUF      0x70000   // ROM offset: the adapter's copy of the region, served back as ROM
#define SPIKE_CHAN     0x78000   // ROM offset: the channel window, 512 words
#define SPIKE_CHAN_WORDS 512

// Words in the block's parameter area (BANNER_PARAMS + offset), written by the adapter.
#define SK_ACK         0x00      // bytes accepted so far, low 16 bits
#define SK_STATUS      0x02
#define SK_CNT         0x04      // u32: bytes of the region received
#define SK_SUM         0x08      // u32: the adapter's checksum of them
#define SK_FLAGS       0x0C      // set by the adapter at install, kept across a reset
#define SPIKE_FLAG_FILL 1        // TEST ONLY (RESTART 0xfd): fill the region with the pattern below first, and
                                 // check the restored region against it too
// The fill pattern: word i of the region = SPIKE_FILL_SEED + i * SPIKE_FILL_STEP (mod 2^16). The step is odd in
// both bytes' terms, so the low and the high byte each run through all 256 values (every 256 words).
#define SPIKE_FILL_SEED 0x1234
#define SPIKE_FILL_STEP 0x9E37

#define SPIKE_OK       0x600D
#define SPIKE_BAD      0xBAD5
#define SPIKE_RESTORE  0x8E57

#define SPIKE_REPORT   7
#define SPIKE_TOTAL    (SPIKE_LEN + 4 + 1 + SPIKE_REPORT)
