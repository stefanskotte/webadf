#pragma once
/*
 * ROM_PSRAM(group): a big static buffer of the ROM side kept in PSRAM, not SRAM (the SDK's __uninitialized_psram: on
 * the board only; the host tests build it as an ordinary static). Not zeroed and never initialised: whatever reads it
 * before writing it must clear it first (each user says where). Only for buffers off every timing path, used after
 * main() has brought PSRAM up (main.c), and never from an interrupt that could run while flash is written (XIP and
 * PSRAM share the QMI: flash_safe_execute keeps both cores' interrupts out meanwhile).
 */
#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
#include "pico.h"
#define ROM_PSRAM(group) __uninitialized_psram(group)
#else
#define ROM_PSRAM(group)
#endif
