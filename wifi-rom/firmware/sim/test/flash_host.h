// 16 MB RAM flash for the host tests: XIP view (wifirom_sim_flash, see sim/include/pico/platform.h),
// erase/program with NOR semantics, and a power-cut hook.
#pragma once
#include <setjmp.h>
#include <stddef.h>
#include <stdint.h>

#define FLASH_HOST_BYTES (16u * 1024u * 1024u)

void flash_host_reset(void);                 // all 0xff, no cut armed, counters zero

/*
 * Arms a power cut: the ops-th erase/program call from now (1 = the next one) is torn and then longjmp()s to
 * flash_host_cut_jmp (setjmp it first; it returns 1). The tear: a program lands only its first `bytes` bytes
 * (clamped to the call's size); an erase clears only the first `bytes` bytes of its range. ops == 0 disarms
 * (and zeroes the op counter); `bytes` is then ignored.
 */
void flash_host_cut_after(int ops, size_t bytes);
extern jmp_buf flash_host_cut_jmp;
int flash_host_ops(void);                    // erase/program calls started since the reset/arming
int flash_host_erases(void);                 // erase calls of those
