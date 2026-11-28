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
add_executable(bringup src/bringup.c src/flash_qe.c)
target_compile_options(bringup PRIVATE -Wall -Wextra)
target_link_libraries(bringup pico_stdlib pico_unique_id hardware_flash hardware_psram hardware_clocks hardware_timer hardware_xip_cache)
pico_enable_stdio_rtt(bringup 1)
pico_enable_stdio_uart(bringup 0)
pico_enable_stdio_usb(bringup 0)
pico_add_extra_outputs(bringup)

# --- ROM serving: shared by romserve (the real firmware) and benchtest (bench loopback) ---
# The 512 KB image table fills main SRAM (0x20000000-0x2007ffff), so the program's RAM moves into
# the two 4 KB scratch banks above it: 5.25 KB for data/bss/heap, then the core 0 stack (2.25 KB).
# romserve keeps its ROM switch state in the 4 KB USB RAM (no USB in this firmware).
set(ROMSERVE_SYS_KHZ 200000 CACHE STRING "clk_sys for romserve/benchtest, kHz")
set(ROM_BUS_SYNC_BYPASS 1 CACHE STRING "1 = bypass PIO input synchronisers on /OE and A0-A17 (150 ns vs 190 ns at 200 MHz)")
function(wifirom_rom_target name main_src)
    add_executable(${name} ${main_src} src/rom_bus.c src/rom_image.c src/rom_store.c src/romswitch.c src/topaz.c src/crc32.c src/flash_qe.c)
    pico_generate_pio_header(${name} ${CMAKE_CURRENT_LIST_DIR}/src/rom_bus.pio)
    target_compile_options(${name} PRIVATE -Wall -Wextra)
    target_link_libraries(${name} pico_stdlib hardware_pio hardware_dma hardware_flash hardware_clocks hardware_vreg hardware_xip_cache)
    pico_set_linker_script_var(${name} RAM_ORIGIN 0x20080000)
    pico_set_linker_script_var(${name} RAM_LENGTH 0x1500)
    pico_set_linker_script_var(${name} SCRATCH_X_ORIGIN 0x20081500)
    pico_set_linker_script_var(${name} SCRATCH_X_LENGTH 0x200)
    pico_set_linker_script_var(${name} SCRATCH_Y_ORIGIN 0x20081700)
    pico_set_linker_script_var(${name} SCRATCH_Y_LENGTH 0x900)
    target_compile_definitions(${name} PRIVATE PICO_CORE1_STACK_SIZE=0x100 PICO_HEAP_SIZE=0x100
        ROMSERVE_SYS_KHZ=${ROMSERVE_SYS_KHZ} ROM_BUS_SYNC_BYPASS=${ROM_BUS_SYNC_BYPASS})
    pico_enable_stdio_rtt(${name} 1)
    pico_enable_stdio_uart(${name} 0)
    pico_enable_stdio_usb(${name} 0)
    pico_add_extra_outputs(${name})
endfunction()

wifirom_rom_target(romserve src/romserve.c)
target_sources(romserve PRIVATE src/led.c src/link.c src/menu_config.c src/menu_model.c src/menu_render.c src/menu_run.c)
# link.c works on frames in the USB RAM (device memory): an unaligned access there faults (see link.c's top).
set_source_files_properties(src/link.c PROPERTIES COMPILE_OPTIONS -mno-unaligned-access)
# menu_config.c parses MENU_SET's blob and copies blobs a byte at a time; built the same way so a merged access to a
# blob in device memory can never be unaligned.
set_source_files_properties(src/menu_config.c PROPERTIES COMPILE_OPTIONS -mno-unaligned-access)
# The same for the switch state (romswitch_t lives in the USB RAM too): the boot menu's first backup test on the
# hardware hard-faulted on a merged, unaligned ldr reading its state there.
set_source_files_properties(src/romswitch.c src/topaz.c PROPERTIES COMPILE_OPTIONS -mno-unaligned-access)
# The boot menu: menu_run.c copies romswitch's entries out of the USB RAM, and the model and renderer get pointers
# that started there; all three built the same way, so no merged access can be unaligned whatever they are given.
set_source_files_properties(src/menu_run.c src/menu_model.c src/menu_render.c PROPERTIES COMPILE_OPTIONS -mno-unaligned-access)
# romserve.c too: it reads the switch state and the link's counters in the USB RAM (romserve's status report).
set_source_files_properties(src/romserve.c PROPERTIES COMPILE_OPTIONS -mno-unaligned-access)
target_link_libraries(romserve hardware_pwm hardware_spi)
# The firmware must end below ROM_MENU_A (rom_store.h): an implicit linker script with an ASSERT on __flash_binary_end.
target_link_options(romserve PRIVATE ${CMAKE_CURRENT_LIST_DIR}/flash_limit.ld)
set_property(TARGET romserve APPEND PROPERTY LINK_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/flash_limit.ld)
# BENCH ONLY: drives the socket's /OE and address pins. Never in an Amiga.
wifirom_rom_target(benchtest src/benchtest.c)
# The bench test's RAM-resident measuring loop needs the room: a 512-byte RTT buffer is plenty for it.
target_compile_definitions(benchtest PRIVATE BUFFER_SIZE_UP=512)
