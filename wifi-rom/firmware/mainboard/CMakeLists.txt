# The wifirom main board: a Pimoroni Pico Plus 2 W (PIM726: RP2350B, CYW43, 8 MB PSRAM) driving one ROM adapter
# per FFC port over the adapter link, and a webadf client for the `rom` device kind. The networking (setup page,
# Wi-Fi join, TLS, HTTP, settings in flash) is the floppy firmware's, compiled in place from
# ../../../wifi-floppy/firmware/src, never copied: a fix there is a fix here.
cmake_minimum_required(VERSION 3.13)
set(PICO_BOARD pimoroni_pico_plus2_w_rp2350)   # before the SDK is imported: it picks the platform (rp2350)
include(pico_sdk_import.cmake)
project(wifirom_main C CXX ASM)
set(CMAKE_C_STANDARD 11)
if (PICO_SDK_VERSION_STRING VERSION_LESS "2.3.0")
  message(FATAL_ERROR "the main board needs pico-sdk >= 2.3.0 (as the floppy firmware does)")
endif ()
pico_sdk_init()

set(ADAPTER_SRC ${CMAKE_CURRENT_LIST_DIR}/../adapter/src)
set(FLOPPY_FW ${CMAKE_CURRENT_LIST_DIR}/../../../wifi-floppy/firmware)
set(FLOPPY_SRC ${FLOPPY_FW}/src)

if (NOT DEFINED WIFIROM_FW_VERSION)
  set(WIFIROM_FW_VERSION "0.1.0")
endif ()

# The floppy's networking modules this board uses (see the map in net_main.c's header comment).
set(SHARED_NET
  ${FLOPPY_SRC}/net_radio_cyw43.c ${FLOPPY_SRC}/net_join.c
  ${FLOPPY_SRC}/dns_server.c ${FLOPPY_SRC}/dhcp_server.c ${FLOPPY_SRC}/portal_http.c ${FLOPPY_SRC}/portal_net.c
  ${FLOPPY_SRC}/provisioning.c ${FLOPPY_SRC}/config_store.c ${FLOPPY_SRC}/token_store.c ${FLOPPY_SRC}/override_store.c
  ${FLOPPY_SRC}/serial_cmd.c
  ${FLOPPY_SRC}/http.c ${FLOPPY_SRC}/json_scan.c
  ${FLOPPY_SRC}/transport_tls.c ${FLOPPY_SRC}/sntp_time.c ${FLOPPY_SRC}/tls_mem.c
  ${FLOPPY_SRC}/wf_log.c
  ${PICO_MBEDTLS_PATH}/library/psa_crypto_random.c   # pico-sdk 2.3.0 leaves it out (floppy CMakeLists.txt)
)

add_executable(wifirom_main
  src/main.c src/net_main.c src/rom_client.c src/floppy_shims.c
  src/adapter_link.c src/link_frames.c src/rom_console.c src/rom_report.c src/rom_jobs.c src/join_patience.c src/link_retry.c
  ${ADAPTER_SRC}/crc32.c ${ADAPTER_SRC}/menu_config.c ${FLOPPY_SRC}/sha256.c
  ${SHARED_NET}
)
# src first: the floppy's directory is searched after this board's own headers.
target_include_directories(wifirom_main PRIVATE src ${ADAPTER_SRC} ${FLOPPY_SRC} ${FLOPPY_FW})
target_compile_definitions(wifirom_main PRIVATE
  MENU_CONFIG_NO_FLASH   # the adapter's menu_config.c without its flash: the one encoder of the boot menu's blob
  WIFIROM_FW_VERSION=\"${WIFIROM_FW_VERSION}\"
  WEBADF_HOST=\"webadf.vercel.app\"
  PORTAL_TITLE=\"wifirom\ Setup\"
  PORTAL_AP_PREFIX=\"wifirom-\"
  PORTAL_AP_PASSWORD=\"wifirom-setup\"
  ALTCP_MBEDTLS_AUTHMODE=MBEDTLS_SSL_VERIFY_REQUIRED   # tls_guard.h refuses a build without it
  WF_PNET_L2=0 WF_PNET_LOOP=0
  WF_JOIN_TRACE=1   # every change of the station's state during a join, in the log (net_radio_cyw43.c; issue #20)
  PICO_ENABLE_USB_RESET_VIA_BAUD_RATE=0   # main.c handles the 1200-baud touch: the Wi-Fi is left before BOOTSEL
  PICO_USE_STACK_GUARDS=1
  PICO_CORE1_STACK_SIZE=0x100   # core1 runs on its own stack (main.c console_stack)
  PICO_STACK_SIZE=0x4000   # core0 runs the network (TLS worst case ~5.5 KB, floppy main.c): 16 KB, see below
  PICO_STDIO_USB_STDOUT_TIMEOUT_US=1000
)
pico_configure_ip4_address(wifirom_main PRIVATE CYW43_DEFAULT_IP_AP_ADDRESS 192.168.4.1)   # the portal (dns_server.h)
target_compile_options(wifirom_main PRIVATE -Wall -Wno-unused-parameter)
target_link_libraries(wifirom_main
  pico_stdlib pico_multicore pico_flash hardware_flash hardware_spi hardware_adc hardware_watchdog hardware_sync
  hardware_psram   # PSRAM up at boot (runtime_init_setup_psram): the image buffer of an add or a fetch (net_main.c)
  pico_cyw43_arch_lwip_threadsafe_background pico_lwip_mbedtls pico_mbedtls pico_lwip_sntp pico_rand)

# The SDK's altcp_tls_mbedtls.c needs these (floppy CMakeLists.txt explains); source properties are per directory.
if (MBEDTLS_VERSION_MAJOR AND MBEDTLS_VERSION_MAJOR GREATER_EQUAL 3)
  set(ALTCP_TLS_SRC ${PICO_SDK_PATH}/src/rp2_common/pico_lwip/altcp_tls_mbedtls.c)
else ()
  set(ALTCP_TLS_SRC ${PICO_LWIP_PATH}/src/apps/altcp_tls/altcp_tls_mbedtls.c)
endif ()
set_source_files_properties(${ALTCP_TLS_SRC} PROPERTIES
  COMPILE_OPTIONS "-Wno-unused-result" COMPILE_DEFINITIONS "MBEDTLS_ALLOW_PRIVATE_ACCESS")

# Core0's stack is the network's (net_main.c: the radio only comes up from core0 on this board). The SDK puts it
# in SCRATCH_Y, 4 KB; this moves both scratch regions down into main SRAM so SCRATCH_Y can hold 16 KB (+ room).
pico_set_linker_script_var(wifirom_main RAM_LENGTH 0x7A000)
pico_set_linker_script_var(wifirom_main SCRATCH_X_ORIGIN 0x2007A000)
pico_set_linker_script_var(wifirom_main SCRATCH_X_LENGTH 0x2000)
pico_set_linker_script_var(wifirom_main SCRATCH_Y_ORIGIN 0x2007C000)
pico_set_linker_script_var(wifirom_main SCRATCH_Y_LENGTH 0x6000)
pico_enable_stdio_usb(wifirom_main 1)
pico_enable_stdio_uart(wifirom_main 0)
pico_add_extra_outputs(wifirom_main)

# Bench: the radio alone (no link, no networking stack of ours).
add_executable(radiotest src/radiotest.c)
target_link_libraries(radiotest pico_multicore pico_flash pico_stdlib pico_cyw43_arch_lwip_threadsafe_background pico_lwip_mbedtls pico_mbedtls)
target_sources(radiotest PRIVATE ${FLOPPY_SRC}/tls_mem.c ${PICO_MBEDTLS_PATH}/library/psa_crypto_random.c)
target_include_directories(radiotest PRIVATE ${FLOPPY_FW})
pico_enable_stdio_usb(radiotest 1)
pico_enable_stdio_uart(radiotest 0)
pico_add_extra_outputs(radiotest)

target_compile_definitions(radiotest PRIVATE PICO_RUNTIME_SKIP_INIT_PSRAM=1)
