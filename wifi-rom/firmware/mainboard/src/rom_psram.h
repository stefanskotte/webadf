#pragma once
/*
 * ROM_PSRAM_COMBO(group): a big static buffer of the ROM side kept in PSRAM on the combined board only (the WiFiFloppy
 * firmware built with WF_ROM_HOST, spec 2026-12-02-combined-board-design.md section 3: its static SRAM may grow by 4 KB
 * at most), with the SDK's __uninitialized_psram. On the wifirom main board, and in the host tests, it is an ordinary
 * static (SRAM, zeroed): the main board's memory layout for these buffers stays as it was (review 2026-12-02 LOW 8).
 *
 * On the combined board it is not zeroed and never initialised: whatever reads it before writing it must clear it first
 * (each user says where), so it works either way. Only for buffers off every timing path, used after main() has
 * brought PSRAM up, and never from an interrupt that could run while flash is written (XIP and PSRAM share the QMI:
 * flash_safe_execute keeps both cores' interrupts out meanwhile).
 */
#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE && defined(WF_ROM_HOST) && WF_ROM_HOST
#include "pico.h"
#define ROM_PSRAM_COMBO(group) __uninitialized_psram(group)
#else
#define ROM_PSRAM_COMBO(group)
#endif
