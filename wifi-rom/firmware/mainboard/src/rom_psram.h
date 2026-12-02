#pragma once
/*
 * ROM_PSRAM(group): a big static buffer of the ROM side kept in PSRAM, not SRAM (the SDK's __uninitialized_psram: on
 * the board only; the host tests build it as an ordinary static). Not zeroed and never initialised: whatever reads it
 * before writing it must clear it first (each user says where). Only for buffers off every timing path, used after
 * main() has brought PSRAM up (main.c), and never from an interrupt that could run while flash is written (XIP and
 * PSRAM share the QMI: flash_safe_execute keeps both cores' interrupts out meanwhile).
 *
 * ROM_PSRAM_COMBO(group): the same, but only on the combined board (the WiFiFloppy firmware built with WF_ROM_HOST,
 * spec 2026-12-02-combined-board-design.md section 3: its static SRAM may grow by 4 KB at most); an ordinary static
 * (SRAM, zeroed) on the main board, whose binary stays as it was. The same rule: every user writes it before it reads
 * it, or clears it first, so it works either way.
 */
#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
#include "pico.h"
#define ROM_PSRAM(group) __uninitialized_psram(group)
#if defined(WF_ROM_HOST) && WF_ROM_HOST
#define ROM_PSRAM_COMBO(group) __uninitialized_psram(group)
#else
#define ROM_PSRAM_COMBO(group)
#endif
#else
#define ROM_PSRAM(group)
#define ROM_PSRAM_COMBO(group)
#endif
