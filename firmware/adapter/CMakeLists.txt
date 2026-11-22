cmake_minimum_required(VERSION 3.13)

# The board header lives here, not in the SDK.
set(PICO_BOARD_HEADER_DIRS ${CMAKE_CURRENT_LIST_DIR}/boards)
set(PICO_BOARD wifirom_adapter)

include(pico_sdk_import.cmake)
if (PICO_SDK_VERSION_STRING VERSION_LESS "2.3.0")
    message(FATAL_ERROR "wifirom adapter needs pico-sdk >= 2.3.0 for hardware_psram (found ${PICO_SDK_VERSION_STRING})")
endif ()

project(wifirom_adapter C CXX ASM)
set(CMAKE_C_STANDARD 11)
pico_sdk_init()

# --- bringup: board checks over RTT. Drives nothing on the ROM socket. ---
add_executable(bringup src/bringup.c)
target_compile_options(bringup PRIVATE -Wall -Wextra)
target_link_libraries(bringup pico_stdlib pico_unique_id hardware_flash hardware_psram hardware_clocks)
pico_enable_stdio_rtt(bringup 1)
pico_enable_stdio_uart(bringup 0)
pico_enable_stdio_usb(bringup 0)
pico_add_extra_outputs(bringup)
