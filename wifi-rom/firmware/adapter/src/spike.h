#pragma once
#include <stdbool.h>
#include <stdint.h>

/*
 * SPIKE (boot menu phase 1, throwaway): the adapter's side of the chip RAM backup channel
 * (spike_layout.h, banner/spike.S). Pure table logic, no timers or bus: romswitch.c feeds it the ROM
 * reads and the time, and the host test (sim/test/test_spike.c) plays the 68000.
 */
/*
 * Lives in romswitch_t, in the USB RAM: device memory, where an unaligned access HARD-FAULTS (see link.c's top).
 * report[] is read byte by byte through volatile and spike.c is built with -mno-unaligned-access, because GCC
 * merges `r[1] << 24 | r[2] << 16 | ...` into one unaligned ldr (the first hardware run died exactly there).
 */
typedef struct {
    uint8_t report[8];             // first: word-aligned
    uint32_t n;                    // bytes accepted = the ACK
    uint32_t sum, cpu_sum;         // the region's checksum as received, and the 68000's
    uint32_t dups;                 // channel reads of the byte already taken (the 68000 still polling)
    uint32_t t_start, t_confirm, t_restore, t_done;   // us: first byte, backup confirmed, 'R', report
    uint32_t t_last;               // us: the last byte accepted (or the start): for the no-progress timeout
    uint16_t hold;                 // the region's word being put together (high byte first)
    uint8_t status;                // SPIKE_ST_*
    uint8_t runs;                  // program starts seen (more than 1: a reset during the spike)
    uint8_t flags;                 // SPIKE_FLAG_* (spike_layout.h)
} spike_t;

enum { SPIKE_ST_RECEIVING, SPIKE_ST_CONFIRMED, SPIKE_ST_BAD, SPIKE_ST_DONE };

// Puts the spike program (words 0-3 and the block) into the table; state cleared. flags: SPIKE_FLAG_*.
void spike_install(spike_t *k, uint8_t flags);
// A reset while it ran (the machine is quiet): if the backup was confirmed, set the table up so the program,
// started again, only restores; otherwise start over (RAM wasn't touched).
void spike_reset(spike_t *k);
// One ROM read at word index idx, at time us. Prints progress (every 4 KB, confirmed, restore, result).
void spike_read(spike_t *k, uint32_t idx, uint32_t us);
// The checksum of spike_layout.h over a run of 68000 words.
uint32_t spike_sum_step(uint32_t s, uint16_t w);
// printf's the outcome (bytes, retries, ms, PASS/FAIL).
void spike_log(const spike_t *k);
