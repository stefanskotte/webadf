# The wifirom main board: a Pimoroni Pico Plus 2 W (PIM726: RP2350B, CYW43, 8 MB PSRAM) driving one ROM adapter
# per FFC port over the adapter link, and (next) a webadf client for the `rom` device kind, built from the
# floppy firmware's networking sources in place (../../../wifi-floppy/firmware/src).
cmake_minimum_required(VERSION 3.13)
set(PICO_BOARD pimoroni_pico_plus2_w_rp2350)   # before the SDK is imported: it picks the platform (rp2350)
include(pico_sdk_import.cmake)
project(wifirom_main C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

set(ADAPTER_SRC ${CMAKE_CURRENT_LIST_DIR}/../adapter/src)

add_executable(wifirom_main
  src/main.c
  src/adapter_link.c
  src/rom_console.c
  ${ADAPTER_SRC}/crc32.c
)
target_include_directories(wifirom_main PRIVATE src ${ADAPTER_SRC})
target_compile_options(wifirom_main PRIVATE -Wall -Wextra -Wno-unused-parameter)
target_link_libraries(wifirom_main pico_stdlib hardware_spi hardware_adc)
pico_enable_stdio_usb(wifirom_main 1)
pico_enable_stdio_uart(wifirom_main 0)
pico_add_extra_outputs(wifirom_main)
