#pragma once
/*
 * LINKTEST (link proto 8, command 0x18): the link's throughput self-test, a sink and a source with no Amiga involved
 * (romnet phase 2: docs/superpowers/specs/2026-11-30-romnet-design.md). Shared by the adapter (link.c) and the main
 * board (link_stream.c), so both build and check the same frames. Little-endian, as every link field.
 *
 *   0x18 0 RESET            -> nothing. The sink's next sequence number 0, the counters cleared.
 *   0x18 1 SINK seq u32, n u16, data[n] (n <= LT_SINK_MAX), crc u32 (CRC-32 of seq, n and data)
 *                           -> res u8, expected u32, bytes u32. res: LT_TAKEN (seq was the one expected: taken, expected
 *                              moves on), LT_DUP (an earlier one again: its answer was lost; nothing taken), LT_CRC (the
 *                              frame is damaged: nothing taken, send it again), LT_GAP (seq is past the one expected:
 *                              frames were lost; nothing taken, go back to `expected`). bytes: taken since RESET.
 *                              The status is always 0 (a status other than 0 carries no payload on this link), so the
 *                              answer always says where the sink is.
 *   0x18 2 SOURCE seq u32, n u16 (n <= LT_SOURCE_MAX)
 *                           -> seq u32, n u16, data[n] = lt_byte(seq, i), crc u32 (as SINK's)
 *   0x18 3 STATS            -> expected u32, bytes u32, crc u32, gaps u32, dups u32, sourced u32 (frames)
 * The data is lt_byte's pattern both ways, so a frame in the wrong place shows even past its CRC.
 */
#include <stdint.h>

#define LT_CMD        0x18
#define LT_RESET      0
#define LT_SINK       1
#define LT_SOURCE     2
#define LT_STATS      3
#define LT_SINK_MAX   1024   // a request of 12 + 1024 bytes: the adapter's receive buffer (link.h LINK_RX_MAX 1040)
#define LT_SOURCE_MAX 580    // an answer of 4 + 10 + 580 bytes: its send buffer (LINK_TX_MAX 600)
#define LT_SINK_HEAD  8      // cmd, op, seq, n
#define LT_SINK_FRAME(n)   (LT_SINK_HEAD + (n) + 4)
#define LT_SOURCE_ANSWER(n) (6 + (n) + 4)
enum { LT_TAKEN, LT_DUP, LT_CRC, LT_GAP };

static inline uint8_t lt_byte(uint32_t seq, uint32_t i) { return (uint8_t)(seq * 13u + i * 7u + (i >> 8) + (seq >> 8)); }
