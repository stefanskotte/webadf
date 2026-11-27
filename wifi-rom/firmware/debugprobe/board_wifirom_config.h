/*
 * debugprobe pin config for the wifirom main board (Pico 2 W carrier).
 * build.sh copies this over debugprobe's include/board_pico_config.h.
 *
 * The main board wires each FFC port to the Pico like this (hardware/README.md):
 *
 *   Port A: GP0 RUN_A, GP1 SWDIO_A, GP2 SWCLK_A
 *   Port B: GP8 RUN_B, GP9 SWDIO_B, GP10 SWCLK_B
 *
 * debugprobe's PIO needs SWDIO and SWCLK on consecutive pins (probe_sm_init sets
 * PROBE_PIN_OFFSET and the next pin as outputs together), so the offset is the SWDIO pin.
 *
 * RUN is driven the way debugprobe always drives reset: input with a pull-up, or output low.
 * That is open-drain, which RUN_A/RUN_B need. The main board's 10k pull-ups (R21/R22) hold it up.
 *
 * No LED: the Pico 2 W has no GPIO LED, and GP25 is the CYW43's SPI chip select.
 * The CDC UART is moved to GP16/GP17, which are unconnected on the main board. Its default
 * pins (GP4/GP5) are port A's MISO and nCS.
 */
#ifndef BOARD_PICO_H_
#define BOARD_PICO_H_

#ifndef WIFIROM_PORT
#define WIFIROM_PORT 0          /* 0 = port A, 1 = port B */
#endif

#define PROBE_IO_RAW
#define PROBE_CDC_UART

#define PROBE_SM 0
#if WIFIROM_PORT == 0
#define PROBE_PIN_OFFSET 1
#define PROBE_PIN_RESET 0
#define PROBE_PRODUCT_STRING "wifirom main board, port A (CMSIS-DAP)"
#else
#define PROBE_PIN_OFFSET 9
#define PROBE_PIN_RESET 8
#define PROBE_PRODUCT_STRING "wifirom main board, port B (CMSIS-DAP)"
#endif
#define PROBE_PIN_SWDIO (PROBE_PIN_OFFSET + 0)
#define PROBE_PIN_SWCLK (PROBE_PIN_OFFSET + 1)

#define PROBE_UART_TX 16
#define PROBE_UART_RX 17
#define PROBE_UART_INTERFACE uart0
#define PROBE_UART_BAUDRATE 115200

#endif
