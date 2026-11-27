// 16 MB RAM flash for the host tests: XIP view (wifirom_sim_flash, see sim/include/pico/platform.h),
// erase/program with NOR semantics, and a power-cut hook.
#pragma once
#include <setjmp.h>
#include <stdint.h>

#define FLASH_HOST_BYTES (16u * 1024u * 1024u)

void flash_host_reset(void);                 // all 0xff, no cut armed, counters zero
void flash_host_cut_after(int ops);          // the ops-th erase/program from now (1 = the next) is cut half-way
extern jmp_buf flash_host_cut_jmp;           // longjmp target; setjmp it before the operation under test
int flash_host_ops(void);                    // erase/program calls completed since the reset/arming
