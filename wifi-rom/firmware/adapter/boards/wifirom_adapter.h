/*
 * pico-sdk board header for the wifirom ROM adapter (RP2350B, hardware/rom-adapter).
 * Pin roles are from hardware/README.md, "Adapter pinout".
 *
 * NOTE: also included by the assembler, so preprocessor directives only.
 */
#ifndef _BOARDS_WIFIROM_ADAPTER_H
#define _BOARDS_WIFIROM_ADAPTER_H

pico_board_cmake_set(PICO_PLATFORM, rp2350)

#define WIFIROM_ADAPTER

// --- RP2350 VARIANT: the 80-pin B, for GP0-47 ---
#define PICO_RP2350A 0
pico_board_cmake_set_default(PICO_RP2350_A2_SUPPORTED, 1)
#ifndef PICO_RP2350_A2_SUPPORTED
#define PICO_RP2350_A2_SUPPORTED 1
#endif

// --- UART: none. Every free-looking pin is the ROM bus or the link. Use RTT over SWD. ---

// --- LED: D1 anode on 3V3, cathode through R8 to GP45, so it lights when GP45 is low ---
#define PICO_DEFAULT_LED_PIN 45
#define PICO_DEFAULT_LED_PIN_INVERTED 1

// --- CRYSTAL: Y1, 12 MHz. Longer start-up wait than the SDK default, as on many third-party boards. ---
#ifndef PICO_XOSC_STARTUP_DELAY_MULTIPLIER
#define PICO_XOSC_STARTUP_DELAY_MULTIPLIER 64
#endif

// --- FLASH: U3, GD25Q128ESIGR, 16 MB. Winbond-compatible status registers, so the W25Q080 boot stage 2 sets QE. ---
#define PICO_BOOT_STAGE2_CHOOSE_W25Q080 1
#ifndef PICO_FLASH_SPI_CLKDIV
#define PICO_FLASH_SPI_CLKDIV 2
#endif
pico_board_cmake_set_default(PICO_FLASH_SIZE_BYTES, (16 * 1024 * 1024))
#ifndef PICO_FLASH_SIZE_BYTES
#define PICO_FLASH_SIZE_BYTES (16 * 1024 * 1024)
#endif

// --- PSRAM: U4, APS6404L-3SQR, 8 MB, /CE on GP47 (XIP_CS1). hardware_psram brings it up before main(). ---
#ifndef PICO_PSRAM_CS_PIN
#define PICO_PSRAM_CS_PIN 47
#endif
pico_board_cmake_set_default(PICO_PSRAM_SIZE_BYTES, (8 * 1024 * 1024))
#ifndef PICO_PSRAM_SIZE_BYTES
#define PICO_PSRAM_SIZE_BYTES (8 * 1024 * 1024)
#endif

// --- ROM socket ---
#define WIFIROM_D_BASE_PIN      0   // D0-D15 on GP0-15
#define WIFIROM_NOE_PIN         16  // /OE (/ROMEN), through R9 (0R)
#define WIFIROM_NCE_PIN         17  // /CE, tied to ground on some machines
#define WIFIROM_A_BASE_PIN      18  // A0-A17 on GP18-35
#define WIFIROM_NBYTE_PIN       36  // /BYTE, or A17 on A500 rev 5
#define WIFIROM_A18_PIN         37
#define WIFIROM_A19_PIN         38
#define WIFIROM_SOCKET_PIN_COUNT 39 // GP0-38

// --- Link to the main board (SPI1, 3.3 V only) ---
#define WIFIROM_LINK_MOSI_PIN   40
#define WIFIROM_LINK_NCS_PIN    41
#define WIFIROM_LINK_SCK_PIN    42
#define WIFIROM_LINK_MISO_PIN   43
#define WIFIROM_LINK_READY_PIN  44

#define WIFIROM_SPARE_PIN       39  // TP6

#endif
