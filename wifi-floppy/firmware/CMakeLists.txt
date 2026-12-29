cmake_minimum_required(VERSION 3.13)
include(pico_sdk_import.cmake)

# hardware_psram (psram_get_size/psram_is_available/psram_check_address, and
# the __uninitialized_psram section macro used by src/psram_image.c) does not
# exist before pico-sdk PR #2919, which landed after the 2.2.0 release. This
# board's header also only gained the PICO_PSRAM_CS_PIN / PICO_PSRAM_SIZE_BYTES
# mapping at that point. First SDK tag with all of this: 2.3.0. Older SDKs fail
# at link time with "cannot find -lhardware_psram" or similar, far from here -
# catch it up front instead.
if (PICO_SDK_VERSION_STRING VERSION_LESS "2.3.0")
    message(FATAL_ERROR
        "wifi_floppy requires pico-sdk >= 2.3.0 (found ${PICO_SDK_VERSION_STRING}). "
        "hardware_psram, and this board's PICO_PSRAM_CS_PIN/PICO_PSRAM_SIZE_BYTES "
        "board-header support, were not added until pico-sdk 2.3.0. "
        "Point PICO_SDK_PATH at a pico-sdk checkout of tag 2.3.0 or later.")
endif ()

project(wifi_floppy C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(PICO_BOARD pimoroni_pico_plus2_w_rp2350)   # RP2350B + RM2(CYW43) + 8MB PSRAM
# Board header supplies PICO_PSRAM_CS_PIN=47 and PICO_PSRAM_SIZE_BYTES=8MB,
# so the SDK runtime brings PSRAM up before main().
pico_sdk_init()

# WFMF_OMIT_AUTHMODE exists for exactly one purpose: proving src/tls_guard.h's
# #error actually fires when ALTCP_MBEDTLS_AUTHMODE isn't forced to
# MBEDTLS_SSL_VERIFY_REQUIRED. It must never be turned on for a real build --
# see task-9-brief.md Step 3 for the guard-test invocation, which builds a
# throwaway build-guardtest directory and expects the build to FAIL.
option(WFMF_OMIT_AUTHMODE
  "Test-only: omit ALTCP_MBEDTLS_AUTHMODE to prove src/tls_guard.h's #error fires. Never enable for a real build." OFF)

# Review round 1 finding (Critical, C1): mbedtls_config.h enables
# MBEDTLS_PSA_CRYPTO_C (required by MBEDTLS_SSL_PROTO_TLS1_3 -- see
# mbedtls_config.h's own comment on that), but pico-sdk 2.3.0's
# pico_mbedtls/CMakeLists.txt's src_crypto_list() omits
# library/psa_crypto_random.c from the mbedtls-3.x file list even though
# psa_crypto.c calls four functions defined only there
# (psa_random_internal_{init,seed,generate,free}). The first build of this
# task passed only because nothing in the executable referenced
# tls_transport()/sntp_sync_blocking() yet, so --gc-sections discarded
# transport_tls.c/sntp_time.c (and, transitively, everything in mbedtls
# they alone would have pulled in) before the missing symbols ever came up
# at link time -- "cross-build green" proved nothing about this task.
# Smallest fix that keeps TLS 1.2+1.3/secp256r1 exactly as verified against
# the live host in task-9-report.md: add the one missing SDK source file
# directly, rather than dropping MBEDTLS_PSA_CRYPTO_C (which would also
# force dropping MBEDTLS_SSL_PROTO_TLS1_3, per check_config.h).
# PICO_MBEDTLS_PATH is set the same way PICO_LWIP_PATH already is used
# below: promoted to this scope by pico_mbedtls's own CMakeLists.txt during
# pico_sdk_init() above.
set(WFMF_PSA_CRYPTO_RANDOM_SRC ${PICO_MBEDTLS_PATH}/library/psa_crypto_random.c)

# Two executables are built from these sources (2026-10-09, research
# docs/superpowers/research/2026-10-09-uf2-drag-drop-first-install.md):
#   wifi_floppy          the OTA / release image: TBYB, published and signed.
#   wifi_floppy_install  the SAME firmware with only the TBYB flag off, packed
#                        by tools/make_install_uf2.py into the single
#                        drag-and-drop first-install UF2. Never published OTA.
# Everything both share is applied by wf_firmware_target() below, so the two
# cannot drift apart; the ONLY per-target difference is
# PICO_CRT0_IMAGE_TYPE_TBYB (and the install target's outputs: no .uf2 of its
# own, because an arm-s non-TBYB UF2 would land in a slot as a non-trial).
set(WFMF_COMMON_DEFS)
set(WFMF_COMMON_LINK_OPTIONS)
set(WFMF_FIRMWARE_SOURCES
  src/main.c src/dskchg.c src/track_cache.c src/psram_image.c
  src/image_loader.c src/device_client.c src/http.c src/json_scan.c
  src/token_store.c src/config_store.c src/override_store.c src/serial_cmd.c src/fw_state.c src/fw_trial.c src/fw_apply.c src/fw_update.c src/fw_rom.c src/provisioning.c
  src/mfm.c src/adf_mfm.c src/write_back.c src/reinsert.c src/swap_gate.c src/swap_phase.c src/bus_power.c src/dns_server.c src/dhcp_server.c src/portal_http.c
  src/portal_net.c src/net_radio_cyw43.c src/net_join.c src/net_pmk.c src/chan_store.c src/join_log.c src/wifi_ctl.c src/wifi_fallback.c
  src/transport_tls.c src/sntp_time.c src/tls_mem.c
  ${WFMF_PSA_CRYPTO_RANDOM_SRC}
  src/wf_log.c
  src/activity_led.c src/led_activity.c src/i2c_probe.c src/i2c_scan.c src/boot_trail.c src/boot_trail_hw.c src/core1_wd.c src/ssd1306.c src/oled_cmds.c src/display.c src/display_layout.c src/display_store.c src/drive_store.c src/qb_store.c src/df1_live.c src/nfc_tag.c
  src/nfc_reader.c src/nfc_si512.c src/nfc_pn532.c src/nfc_bus_i2c.c src/nfc_handoff.c src/nfc_ui.c
  src/flux_capture.c src/flux_bits.c src/cap_queue.c
  src/board.c src/bus_gate.c src/bus_out.c src/orig_drive.c
  src/sha256.c
  src/fw_stage.c
  src/uploader.c
  src/fw_offer.c src/fw_verify.c
  src/vendor/monocypher/monocypher.c src/vendor/monocypher/monocypher-ed25519.c
)
# PaulaNET (plans 2026-10-09 .. 2026-10-12): DF1's cylinders 76/77 carry Rob Smith's PaulaNET protocol. Since
# Phase 3 (1.11.0) release builds include it, and the firmware runs it only while the DF1 setting is Network
# (pnet_mode_on, main.c's g_pnet_on): in Off and Next disk modes every hook returns at once and DF1 is a plain
# disk drive. WF_PNET_L2=OFF with this ON is the loopback echo TEST build (NetLoop's bench mode): only that
# build carries the marker main.c defines, which the publish script refuses without "TEST build" notes. Needs
# DF1, i.e. WF_DRIVE_ID (checked below, beside WF_DF1_DEFAULT): a -DWF_DRIVE_ID=OFF build passes
# -DWF_PNET_LOOP=OFF -DWF_PNET_L2=OFF as well.
option(WF_PNET_LOOP "PaulaNET transport on DF1 cylinders 76/77 (release builds; runs in Network mode only)" ON)
list(APPEND WFMF_COMMON_DEFS WF_PNET_LOOP=$<IF:$<BOOL:${WF_PNET_LOOP}>,1,0>)
if (WF_PNET_LOOP)
  list(APPEND WFMF_FIRMWARE_SOURCES src/pnet_mfm.c src/pnet_frame.c src/pnet_rx.c src/pnet_loop.c)
  # The side-1 stream's lead-in (bytes of AA, 16 us each) and when a side return starts it (us after
  # the SIDE edge; 0 = at once). Phases 0-1: 200 B at once -- about a quarter of the Amiga's reads
  # then found the sync 128+ bytes in, past where PaulaNET's own driver looks (HANDOFF 3bg). Phase 2
  # (plan 2026-10-11-paulanet-phase2-rob-driver, Task 1) measures a fixed delay with PaulaNET's 120.
  # Plain variables, never cache entries: a value is a commit, so an image's version names its timing.
  # Phase 2's timing (Task 1 spikes B-E, A500 bench 2026-10-11/12): the Amiga's read DMA starts a time
  # after SIDE (not at our INDEX edge, spike C), peaking ~2.6 ms but with tails from 1.0 to ~5.4 ms
  # (spike D) -- wider than PaulaNET's driver's 124-byte (1.98 ms) sync window, so some reads miss and
  # the driver retries them. Measured misses with SCAN=124: 2,360 us 4.5%/3.1% (hdr/pay), 1,650 us
  # 5.4%/5.0%; 0 mismatches throughout. 2,360 us kept (operator ruling 2026-10-12).
  set(WF_PNET_TX_LEAD_BYTES 120)
  set(WF_PNET_SIDE_DELAY_US 2360)
  list(APPEND WFMF_COMMON_DEFS PNET_TX_LEAD_BYTES=${WF_PNET_TX_LEAD_BYTES}
                               PNET_SIDE_DELAY_US=${WF_PNET_SIDE_DELAY_US})
  message(STATUS "WF_PNET_LOOP is ON: the PaulaNET transport is built in (runs in DF1 Network mode only).")
endif ()
# PaulaNET Phase 1-2: on that transport, DF1 cylinder 77 carries real Ethernet frames and cylinder 76 the
# driver's status track; the Amiga shares the board's Wi-Fi at layer 2. ON in release builds since 1.11.0
# (Phase 3), gated at runtime like the transport. OFF (with WF_PNET_LOOP ON) builds the loopback echo instead.
option(WF_PNET_L2 "PaulaNET Network mode: Ethernet frames on the transport (OFF: the loopback echo TEST build)" ON)
list(APPEND WFMF_COMMON_DEFS WF_PNET_L2=$<IF:$<BOOL:${WF_PNET_L2}>,1,0>)
if (WF_PNET_L2)
  if (NOT WF_PNET_LOOP)
    message(FATAL_ERROR "WF_PNET_L2 needs WF_PNET_LOOP: Network mode runs on the PaulaNET transport")
  endif ()
  list(APPEND WFMF_FIRMWARE_SOURCES src/pnet_sort.c src/pnet_ring.c src/pnet_link.c src/pnet_bridge.c src/pnet_status.c
              src/pnet_lz4.c src/pnet_pack.c src/pnet_shared.c src/pnet_probe.c)
  # PaulaNET Phase 4 (fw 1.14.0): files sent to Receive on the Amiga; uploads (fw 1.19.0) and the board key.
  list(APPEND WFMF_FIRMWARE_SOURCES src/amiga_send.c src/amiga_req.c src/amiga_rxring.c src/amiga_tcp.c src/key_store.c)
  message(STATUS "WF_PNET_L2 is ON: DF1 Network mode (layer-2 sharing) is built in.")
endif ()
# Increment 0 of plan 2026-10-19 (spec 2026-10-18 §10 step 0): a TCP discard service on 6801 and full-size frames from
# the Amiga, to measure the A2B rate and the lwIP heap before uploads exist. TEST builds only (image marker).
option(WF_A2B_DISCARD "Bench-only: a TCP discard service on 6801 and full-size Amiga frames (plan 2026-10-19 Task 1)" OFF)
list(APPEND WFMF_COMMON_DEFS WF_A2B_DISCARD=$<IF:$<BOOL:${WF_A2B_DISCARD}>,1,0>)
if (WF_A2B_DISCARD)
  if (NOT WF_PNET_L2)
    message(FATAL_ERROR "WF_A2B_DISCARD needs WF_PNET_L2: the Amiga reaches the board over the local path")
  endif ()
  list(APPEND WFMF_FIRMWARE_SOURCES src/a2b_discard.c)
  message(WARNING "WF_A2B_DISCARD is ON: a TEST build. Publish it only with --notes starting \"TEST build\".")
endif ()
# The combined board (spec docs/superpowers/specs/2026-12-02-combined-board-design.md): this firmware with the wifirom
# main board's ROM host in it -- the ROM adapters on the link, their jobs, the boot menu's fetches and pages, their own
# firmware, romnet with its router and Transfer -- on core1 beside the floppy's network side (core0, the floppy, gets
# none of it). OFF builds exactly the floppy firmware. ON is published as its own product, `combo`
# (scripts/firmware-release.ts --product combo reads this option back from CMakeCache.txt), built into its own
# directory: `pnpm combo:build` (build-combo). The ROM sources are compiled in place from wifi-rom/firmware, never copied
# (the rom console, and the main board's main.c, net_main.c and floppy_shims.c, are not: this firmware has its own).
option(WF_ROM_HOST "The combined board: the wifirom main board's ROM host built in (its own product, combo)" OFF)
list(APPEND WFMF_COMMON_DEFS WF_ROM_HOST=$<IF:$<BOOL:${WF_ROM_HOST}>,1,0>)
if (WF_ROM_HOST)
  if (NOT WF_PNET_L2)
    message(FATAL_ERROR "WF_ROM_HOST needs WF_PNET_L2: Transfer's engine and the board key are PaulaNET's (amiga_send.c)")
  endif ()
  set(WFROM_FW ${CMAKE_CURRENT_LIST_DIR}/../../wifi-rom/firmware)
  set(WFROM_MB ${WFROM_FW}/mainboard/src)
  set(WFROM_ADAPTER_SRC ${WFROM_FW}/adapter/src)
  set(WFROM_ROMNET ${WFROM_FW}/romnet)
  # The version the adapter image must carry (cmake/gen_adapter_fw.cmake refuses another): wifirom's, ../VERSION and
  # git, as the main board's. The combined image itself reports the floppy's version (WF_FIRMWARE_VERSION).
  include(${WFROM_FW}/cmake/wifirom_version.cmake)
  set(WFROM_VERSION_HEADER ${CMAKE_CURRENT_BINARY_DIR}/generated/wifirom_version.h)
  wifirom_version_header(wifirom_version WIFIROM_FW_VERSION ${WFROM_VERSION_HEADER})
  # The adapter's firmware, built first and carried as data (adapter_fw.h): the main board's ExternalProject and
  # generator, reused as they are (wifi-rom/firmware/mainboard/CMakeLists.txt explains both).
  # The board (spec section 2): pim726 (the rev B trial, the default) or revd (both FFC ports, VSENSE, the Amiga reset
  # line, SWD to each adapter, 16 MB PSRAM). One build per board: src/rom_combo.c holds both link tables, and refuses at
  # boot to drive one on the other board (combo_board_check).
  set(WF_BOARD "pim726" CACHE STRING "The combined board's hardware: pim726 (rev B trial) or revd")
  set_property(CACHE WF_BOARD PROPERTY STRINGS pim726 revd)
  if (NOT WF_BOARD MATCHES "^(pim726|revd)$")
    message(FATAL_ERROR "WF_BOARD must be pim726 or revd (got '${WF_BOARD}')")
  endif ()
  set(WFROM_ADAPTER_TARGETS romserve)
  set(WFROM_ADAPTER_RESCUE_BYPRODUCTS)
  if (WF_BOARD STREQUAL "revd")
    # The rescue over SWD writes what tools/swd.sh install writes: the partition table, and the non-TBYB image (made
    # from adapter_fw by clearing its TBYB flag, checked against the adapter build's own romserve_install.bin).
    list(APPEND WFROM_ADAPTER_TARGETS romserve_install romserve_pt)
    set(WFROM_ADAPTER_RESCUE_BYPRODUCTS ${CMAKE_CURRENT_BINARY_DIR}/adapter/romserve_install.bin
        ${CMAKE_CURRENT_BINARY_DIR}/adapter/romserve_pt.bin)
  endif ()
  include(ExternalProject)
  set(WFROM_ADAPTER_BUILD ${CMAKE_CURRENT_BINARY_DIR}/adapter)
  set(WFROM_ADAPTER_BIN ${WFROM_ADAPTER_BUILD}/romserve.bin)
  set(WFROM_ADAPTER_VERSION_HEADER ${WFROM_ADAPTER_BUILD}/generated/romserve_version.h)
  set(WFROM_ADAPTER_CMAKE_ARGS -DPICO_SDK_PATH=${PICO_SDK_PATH})
  if (picotool_DIR)
    list(APPEND WFROM_ADAPTER_CMAKE_ARGS -Dpicotool_DIR=${picotool_DIR})
  endif ()
  if (PICO_TOOLCHAIN_PATH)
    list(APPEND WFROM_ADAPTER_CMAKE_ARGS -DPICO_TOOLCHAIN_PATH=${PICO_TOOLCHAIN_PATH})
  endif ()
  ExternalProject_Add(adapter_build
    SOURCE_DIR ${WFROM_FW}/adapter
    BINARY_DIR ${WFROM_ADAPTER_BUILD}
    CMAKE_GENERATOR ${CMAKE_GENERATOR}
    CMAKE_ARGS ${WFROM_ADAPTER_CMAKE_ARGS}
    BUILD_COMMAND ${CMAKE_COMMAND} --build ${WFROM_ADAPTER_BUILD} --target ${WFROM_ADAPTER_TARGETS}
    BUILD_ALWAYS ON
    INSTALL_COMMAND ""
    BUILD_BYPRODUCTS ${WFROM_ADAPTER_BIN} ${WFROM_ADAPTER_VERSION_HEADER} ${WFROM_ADAPTER_RESCUE_BYPRODUCTS})
  set(WFROM_ADAPTER_FW_C ${CMAKE_CURRENT_BINARY_DIR}/generated/adapter_fw.c)
  add_custom_command(
    OUTPUT ${WFROM_ADAPTER_FW_C}
    COMMAND ${CMAKE_COMMAND} -DBIN=${WFROM_ADAPTER_BIN} -DVERSION_HEADER=${WFROM_ADAPTER_VERSION_HEADER}
            -DMAIN_VERSION_HEADER=${WFROM_VERSION_HEADER} -DOUT=${WFROM_ADAPTER_FW_C}
            -P ${WFROM_FW}/cmake/gen_adapter_fw.cmake
    DEPENDS ${WFROM_ADAPTER_BIN} ${WFROM_ADAPTER_VERSION_HEADER} ${WFROM_VERSION_HEADER}
            ${WFROM_FW}/cmake/gen_adapter_fw.cmake
    COMMENT "adapter image (romserve.bin) -> adapter_fw.c"
    VERBATIM)
  add_custom_target(adapter_fw DEPENDS ${WFROM_ADAPTER_FW_C})
  add_dependencies(adapter_fw adapter_build wifirom_version)
  # The ROM host (rom_host.h) and what it drives; the ROM requests' client (rom_client.c: its poll and status are not
  # used -- the floppy's device_client makes the one poll and the one report); romnet's router, NAT and file channel;
  # Transfer over romnet (rom_xfer.c, on the floppy's amiga_send.c engine already in this build); the adapter's CRC and
  # boot menu encoder (menu_config.c without its flash). src/rom_combo.c is the floppy's side of the seam.
  list(APPEND WFMF_FIRMWARE_SOURCES src/rom_combo.c
    ${WFROM_MB}/rom_host.c ${WFROM_MB}/rom_client.c ${WFROM_MB}/rom_jobs.c ${WFROM_MB}/rom_report.c ${WFROM_MB}/fw_version.c
    ${WFROM_MB}/adapter_link.c ${WFROM_MB}/adapter_update.c ${WFROM_MB}/link_frames.c ${WFROM_MB}/link_stream.c
    ${WFROM_MB}/link_clock.c ${WFROM_MB}/link_retry.c
    ${WFROM_MB}/net_echo.c ${WFROM_MB}/net_nat.c ${WFROM_MB}/tcp_watch.c ${WFROM_MB}/net_setting.c
    ${WFROM_MB}/romnet_router.c ${WFROM_MB}/rom_stream.c ${WFROM_ROMNET}/rn_stream.c
    ${WFROM_MB}/rom_xfer.c ${WFROM_MB}/rom_xfer_ops.c
    ${WFROM_ADAPTER_SRC}/crc32.c ${WFROM_ADAPTER_SRC}/menu_config.c
    ${WFROM_ADAPTER_SRC}/flash_qe.c   # the flash's QE bit before PSRAM, on both boards (main.c; review 2026-12-02 item 15)
    ${WFROM_ADAPTER_FW_C})
  list(APPEND WFMF_COMMON_DEFS
    WF_ROMNET_NAT=1                 # romnet's router: its lwIP input hook (lwipopts.h: combo_lwip_hooks.h with PaulaNET's)
    MENU_CONFIG_NO_FLASH            # the adapter's menu_config.c without its flash: the boot menu blob's one encoder
    NET_SETTING_SECTOR_FROM_TOP=9   # romnet's on/off record: the ninth sector from the top (src/rom_combo.c's flash map)
    NET_SETTING_DEFAULT_ON=1)       # ...on, on port A, while none is stored (no rom console here to turn it on)
  if (WF_BOARD STREQUAL "revd")
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(WFROM_RESCUE_C ${CMAKE_CURRENT_BINARY_DIR}/generated/adapter_rescue_fw.c)
    add_custom_command(
      OUTPUT ${WFROM_RESCUE_C}
      COMMAND ${Python3_EXECUTABLE} ${WFROM_FW}/tools/gen_adapter_rescue.py
              --fw ${WFROM_ADAPTER_BIN} --install ${WFROM_ADAPTER_BUILD}/romserve_install.bin
              --pt ${WFROM_ADAPTER_BUILD}/romserve_pt.bin --out ${WFROM_RESCUE_C}
      DEPENDS ${WFROM_ADAPTER_BIN} ${WFROM_ADAPTER_BUILD}/romserve_install.bin ${WFROM_ADAPTER_BUILD}/romserve_pt.bin
              ${WFROM_FW}/tools/gen_adapter_rescue.py
      COMMENT "adapter rescue data (partition table, TBYB flag offset) -> adapter_rescue_fw.c"
      VERBATIM)
    add_custom_target(adapter_rescue_fw DEPENDS ${WFROM_RESCUE_C})
    add_dependencies(adapter_rescue_fw adapter_build)
    # Rev D: the SWD rescue (the adapter's flash written by this board when it is blank, or on the web's "Rescue"), the
    # 16 MB PSRAM (wf_firmware_target).
    # (floppy_power.c too: rev D's floppy +5V sense. Only here: an unused object in the link still moves the linker's
    # veneers, and every other image must stay as it was.)
    list(APPEND WFMF_FIRMWARE_SOURCES src/floppy_power.c
      ${WFROM_MB}/swd_wire.c ${WFROM_MB}/swd_rp2350.c ${WFROM_MB}/adapter_rescue.c ${WFROM_MB}/swd_pico.c
      ${WFROM_RESCUE_C})
    list(APPEND WFMF_COMMON_DEFS WF_BOARD_REVD=1
      PICO_AUTO_DETECT_PSRAM_SIZE=1)   # the part's own ID says its size: an 8 MB part fails combo_board_check clearly
  else ()
    list(APPEND WFMF_COMMON_DEFS WF_BOARD_REVD=0)
  endif ()
  message(STATUS "WF_ROM_HOST: board ${WF_BOARD}")
  # adapter_fw is read by nothing at boot but its version: kept whole for the adapters' update (adapter_fw.h).
  list(APPEND WFMF_COMMON_LINK_OPTIONS -Wl,-u,adapter_fw)
  message(STATUS "WF_ROM_HOST is ON: the combined board (WiFiFloppy + ROM host); publish it as --product combo.")
endif ()
# Stack frames (HANDOFF 3ax): 1.7.0 died because one 1232-byte frame took core0's
# boot path past its stack (2 KB then, 4 KB since 1.7.1) -- a hard fault before
# USB came up, invisible to every host test. Any frame of ours over 768 bytes now
# fails the build instead; the largest today is main() at 616. SDK and vendored
# code are not ours and are not held to it. portal_net.c's DNS/DHCP callbacks
# keep ~1 KB datagram buffers on core1's 16 KB stack (portal mode only); making
# them static would cost 2 KB of heap for nothing, so that file gets 1280.
foreach(src IN LISTS WFMF_FIRMWARE_SOURCES)
  if (src MATCHES "^src/" AND NOT src MATCHES "^src/vendor/")
    if (src STREQUAL "src/portal_net.c")
      set(WFMF_FRAME_LIMIT 1280)
    else ()
      set(WFMF_FRAME_LIMIT 768)
    endif ()
    set_property(SOURCE ${src} APPEND PROPERTY COMPILE_OPTIONS
                 "-Werror=frame-larger-than=${WFMF_FRAME_LIMIT}")
  endif ()
endforeach()
# Task 6 (spec D4/D5): Monocypher 4.0.2, vendored unmodified under
# src/vendor/monocypher (see VENDORED.md). It is not our code and is not
# held to this project's -Wall -Wextra -Werror.
# (Its include directory is added per target, in wf_firmware_target.)
set_source_files_properties(
  src/vendor/monocypher/monocypher.c src/vendor/monocypher/monocypher-ed25519.c
  PROPERTIES COMPILE_OPTIONS "-w")
# Task 6: the provisioning AP's own address. cyw43_arch_enable_ap_mode()
# (portal_net.c) brings the interface up; this is what makes it come up as
# 192.168.4.1 specifically, matching dns_server.h/dhcp_server.c's PORTAL_IP_*
# identity, rather than in code -- pico_cyw43_driver's own CMakeLists.txt
# documents this exact macro/target-type/define-name/address-string shape.
# (pico_configure_ip4_address and the link libraries: wf_firmware_target.)
# Review (final), Critical 1: RP2350's Arm stack guard is the msplim
# register (pico_runtime_init/runtime_init_stack_guard.c) -- one instruction
# per core at init, no MPU region consumed -- but PICO_USE_STACK_GUARDS
# defaults to 0, so nothing was watching either core's stack. Core 1's stack
# sits directly below the newlib heap that holds mbedTLS's ~16 KB record
# buffers; an overrun there corrupted them silently, with no fault and no
# symptom except wrong flux on the wire. With this on, an overrun is a hard
# fault at the instruction that caused it. Kept as a permanent regression
# trap, not a one-off: src/main.c's core1_stack is sized from a static
# analysis of the built ELF, and a static analysis can only bound the
# direct-call graph -- the indirect calls through mbedTLS's and lwIP's
# function pointers are exactly what it cannot see.
list(APPEND WFMF_COMMON_DEFS PICO_USE_STACK_GUARDS=1)
# Core 0's stack: the WHOLE 4 KB SCRATCH_Y bank, not the SDK's 2 KB default.
# The guard above is MSPLIM = __StackBottom = __StackTop - PICO_STACK_SIZE, so
# with the default core 0 had exactly 2048 bytes, and fw 1.7.0 overran them at
# boot: main() (624 bytes of frame) -> ssd1306_selftest (1232: its fb grew to
# 8 pages x 128 for the 128x64 panel) -> send_init_sequence (104) ->
# i2c_write_blocking_until (64) -> i2c_write_blocking_internal (56) is 2080,
# and the ssd1306_clear (320) -> ssd1306_blit (184) path is ~2480. The stack
# guard turned that into a HardFault at the first I2C command, before USB
# enumerated, and the TBYB watchdog reverted the trial (2026-10-05, measured
# from the ELF and confirmed on the board). 1.6.5's deepest boot path was
# ~1840 bytes -- it was already within ~200 bytes of the same fault.
# SCRATCH_Y holds nothing else (.scratch_y is empty), so the 4 KB is free; the
# heap (which ends at SCRATCH_X) is untouched.
list(APPEND WFMF_COMMON_DEFS PICO_STACK_SIZE=0x1000)

# Diagnostic: re-read and decode every track from PSRAM after a mount. See
# main.c. Off by default -- it costs one track's decode per service-loop
# iteration for 160 iterations after each mount.
option(WF_VERIFY_TRACKS "Verify every track out of PSRAM after a mount" OFF)
if (WF_VERIFY_TRACKS)
  list(APPEND WFMF_COMMON_DEFS WF_VERIFY_TRACKS=1)
  message(STATUS "WF_VERIFY_TRACKS is ON: every mount sweeps all 160 tracks.")
endif ()
# Diagnostic: a PIO logic analyser on the eight bus inputs, one log record per
# change. See bus_sniff in floppy.pio. Off by default. It runs on pio2 (IRQ1),
# beside flux_in, step_dir and the radio; pio1 is the SEL0 gating's.
# Diagnostic (bench 2026-11-15): log every station state change during a WiFi
# join -- the driver's join state, both link statuses, netif flags, address,
# DHCP state -- and each drop step (net_radio_cyw43.c). TEST builds only: it
# is not in the image marker list (src/lib/firmware-manifest.ts), so the
# publish script cannot refuse it; build it only for the bench.
option(WF_JOIN_TRACE "Bench-only: trace every WiFi join step on the serial log" OFF)
if (WF_JOIN_TRACE)
  list(APPEND WFMF_COMMON_DEFS WF_JOIN_TRACE=1)
  message(WARNING "WF_JOIN_TRACE is ON: a TEST build. Publish it only with --notes starting \"TEST build\".")
endif ()
# Bench-only (2026-12-23): the first N joins of saved networks after a start (never in an update trial) look for a name
# that does not exist, so the board reaches the setup page by itself and the page's own joining can be watched.
set(WF_SETUP_TEST 0 CACHE STRING "Bench-only: spoil the first N joins after a start")
if (WF_SETUP_TEST GREATER 0)
  list(APPEND WFMF_COMMON_DEFS WF_SETUP_TEST=${WF_SETUP_TEST})
  message(WARNING "WF_SETUP_TEST is ON: a TEST build. Publish it only with --notes starting \"TEST build\".")
endif ()
option(WF_BUS_SNIFF "Log every change on the bus inputs, in exact order" OFF)
# Bench-only (2026-12-20, the A1200 write drop): a rejected DF0 write logs its odd intervals with their neighbours
# and its whole captured bit stream in hex, so it can be decoded off the board. Stalls the loop ~0.1 s per rejection.
option(WF_WRITE_DIAG "Bench-only: dump every rejected DF0 write to the USB log" OFF)
if (WF_WRITE_DIAG)
  list(APPEND WFMF_COMMON_DEFS WF_WRITE_DIAG=1)
  message(STATUS "WF_WRITE_DIAG is ON: rejected writes are dumped to the USB log.")
endif()
if (WF_BUS_SNIFF)
  list(APPEND WFMF_COMMON_DEFS WF_BUS_SNIFF=1 WF_LOG_SLOTS=512)
  message(STATUS "WF_BUS_SNIFF is ON: every bus input change is logged.")
endif ()
# The Amiga drive-ID answer on RDY (floppy.pio drive_id, drive_id.h): what
# lets the Amiga read an HD disk as HD (spec 2026-09-26-hd-floppies §5.4).
# ON for every release. OFF is the kill switch: no responder -- RDY released
# through the ID read, as before 1.4.0 -- and the board stops reporting
# playsHd, so the server refuses HD mounts cleanly. src/drive_id.c is NOT in
# this build: it is the host-tested model of the PIO program, and the
# helpers the device uses (drive_id_for, drive_id_load) are inline in
# drive_id.h.
option(WF_DRIVE_ID "Answer the Amiga drive-ID read on RDY (needed for HD disks)" ON)
if (WF_DRIVE_ID)
  list(APPEND WFMF_COMMON_DEFS WF_DRIVE_ID=1)
else ()
  list(APPEND WFMF_COMMON_DEFS WF_DRIVE_ID=0)
  message(STATUS "WF_DRIVE_ID is OFF: no drive-ID answer; the server will refuse HD disks.")
endif ()
option(WF_DF1_DEFAULT "DF1 second drive ON when the board has no stored setting (bench TEST builds only)" OFF)
list(APPEND WFMF_COMMON_DEFS WF_DF1_DEFAULT=$<IF:$<BOOL:${WF_DF1_DEFAULT}>,1,0>)
if (WF_DF1_DEFAULT AND NOT WF_DRIVE_ID)
  message(FATAL_ERROR "WF_DF1_DEFAULT needs WF_DRIVE_ID: DF1 answers its ID through the responder")
endif ()
if (WF_PNET_LOOP AND NOT WF_DRIVE_ID)
  message(FATAL_ERROR "WF_PNET_LOOP needs WF_DRIVE_ID (DF1 needs the responder): pass -DWF_PNET_LOOP=OFF -DWF_PNET_L2=OFF with -DWF_DRIVE_ID=OFF")
endif ()
# D2 (plan 2026-10-08 Task 5): DF1's DMA word buffer. OFF = DD-sized (+14,336 B);
# an HD next disk then leaves DF1 empty. DF1 is served only in a WF_DRIVE_ID
# build (its ID, NONE while off, comes from the responder), so the buffer is
# only there too.
option(WF_DF1_HD "DF1 can hold an HD disk (+25,344 B SRAM instead of +14,336)" OFF)
list(APPEND WFMF_COMMON_DEFS WF_DF1_HD=$<IF:$<BOOL:${WF_DF1_HD}>,1,0>)
# Step 8 (D4): the bus sniffer fits on pio2 beside flux_in, step_dir and the
# radio, so a WF_BUS_SNIFF build keeps DF1 -- no guard needed.
# Bench-only (fix round 3): a bare-bones "fwdbg-wdtest" USB-serial command
# that deliberately reproduces the nested-flash_safe_execute wedge shape, to
# prove the watchdog now resets the board instead of hanging forever. NEVER
# in a release -- the publish script refuses an image built with this on;
# see fw_rom_debug_wedge's own comment for what it does.
option(WF_FW_DEBUG "Bench-only: accept a crafted firmware offer over USB serial. NEVER in a release (the publish script refuses it)." OFF)
if (WF_FW_DEBUG)
  list(APPEND WFMF_COMMON_DEFS WF_FW_DEBUG=1)
endif ()

# The hand-maintained half of the version. Bump this for a release; the git
# identity is appended automatically by cmake/gen_version_header.cmake, so two
# different images can never claim the same string.
#
# It used to be the WHOLE version, a hand-set cache string, and it read
# "4b.0"/"4b.0-dev" through every firmware change this project has made --
# the display work, the capture work, the decoder, SEL0 gating and all three
# write-back pieces. A version that does not move when the image does cannot
# support rollout, rollback or anti-rollback, which is why the generator
# exists and why it runs at BUILD time rather than configure time. Read the
# note at the top of that file before changing how this works.
# NOT a CACHE variable. `set(... CACHE ...)` is a no-op once the entry exists,
# so bumping this line and rebuilding in the existing build/ would keep the OLD
# semver -- the same stale-cache bug that FIRMWARE_VERSION was deleted for, one
# level up. A plain set() is re-read on every configure, and Ninja re-runs
# configure whenever this file changes. `-DFIRMWARE_SEMVER=` still overrides,
# for a one-off build, because -D defines it before this point.
if (NOT DEFINED FIRMWARE_SEMVER)
  set(FIRMWARE_SEMVER "1.31.0")
endif ()

set(WF_VERSION_HEADER "${CMAKE_CURRENT_BINARY_DIR}/generated/wifi_floppy_version.h")
add_custom_target(wf_version_header ALL
  BYPRODUCTS "${WF_VERSION_HEADER}"
  COMMAND ${CMAKE_COMMAND}
          -DSEMVER=${FIRMWARE_SEMVER}
          -DSRC_DIR=${CMAKE_CURRENT_SOURCE_DIR}
          -DOUT=${WF_VERSION_HEADER}
          -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/gen_version_header.cmake
  COMMENT "Resolving firmware version")
# (Each executable depends on wf_version_header and includes generated/: wf_firmware_target.)

list(APPEND WFMF_COMMON_DEFS
  WEBADF_HOST=\"webadf.vercel.app\"
  # Task 7: WIFI_SSID, WIFI_PASS and WEBADF_PAIRING_CODE (plan 4a's
  # compile-time credentials) are gone -- core1_main now reads all three
  # from config_store.h (provisioning.c/portal_net.c), populated either by
  # a prior boot's flash write or by the captive portal at runtime. Neither
  # has a compile-time value any more, so there is nothing left for these
  # defines to do.
  #
  # FIRMWARE_VERSION used to be defined here too. It now arrives as
  # WF_FIRMWARE_VERSION from the generated header above, because a define set
  # at configure time keeps its old value until someone re-runs CMake -- and
  # a version that survives a commit change is exactly the bug being removed.
  )
if (NOT WFMF_OMIT_AUTHMODE)
  list(APPEND WFMF_COMMON_DEFS
    ALTCP_MBEDTLS_AUTHMODE=MBEDTLS_SSL_VERIFY_REQUIRED)
endif ()

# Spec D-4b-2: the provisioning AP is WPA2 with a single fixed,
# compile-time password rather than an open AP (which would hand the board
# to anyone in range who also knows/guesses a valid pairing code) or a
# per-board password derived from the MAC (considered and rejected there as
# more ceremony than the operator's own boards warrant). portal_net.c's
# portal_run() is the only consumer (cyw43_arch_enable_ap_mode()'s
# `password` argument).
#
# Review round 1 (recommendation, accepted): this used to be a hardcoded
# literal PSK here, which is a real WPA2 credential committed to git history
# the moment this file is -- the comment above already said that was wrong
# for a shipped build, so fix it now rather than after a history rewrite is
# the only remedy.
#
# It was NOT fixed in time: the literal reached git and stayed there, and
# the history was rewritten on 2026-09-13 before the repository was made
# public -- which is exactly the remedy this comment warned would be the
# only one left. The value itself is gone from every commit; this note
# stays because the lesson is the point. A credential in a source file is
# already leaked, and moving it to the environment afterwards does not
# unleak it.
#
# Sourced from the environment the
# same way WIFI_PASS/WEBADF_PAIRING_CODE are above, with a fatal-error
# guard: unlike those two (which degrade to an unusable-but-harmless
# empty compile-time string if unset), an empty WPA2 PSK is invalid
# outright, and cyw43_arch_enable_ap_mode() has no way to report that
# back at runtime on a board with no console -- refuse to build instead.
# DEFAULT "wififloppy", overridable from the environment (operator, 2026-09-13).
#
# This used to refuse to build without the variable set, on the reasoning that
# a compile-time PSK in a source file is a leaked credential. That reasoning is
# sound and it is also why a default is now the honest choice rather than a
# retreat: the password is compiled into every image, the repository is public,
# and firmware is meant to be distributed -- so it was never going to be a
# secret, and pretending otherwise only made the project harder to build.
#
# What actually gates provisioning is the PAIRING CODE. The AP password stops a
# passer-by idly joining the setup network during the seconds it is up; it was
# never the thing standing between a stranger and your WiFi credentials.
#
# A board that wants a private one sets PORTAL_AP_PASSWORD at build time. An
# explicitly EMPTY value is still refused: an empty WPA2 PSK is invalid
# outright, and cyw43_arch_enable_ap_mode() has no way to report that back at
# runtime on a board with no console.
set(PORTAL_AP_PASSWORD_DEFAULT "wififloppy")
if (DEFINED ENV{PORTAL_AP_PASSWORD})
  if ("$ENV{PORTAL_AP_PASSWORD}" STREQUAL "")
    message(FATAL_ERROR
      "PORTAL_AP_PASSWORD is set but empty. Leave it unset to take the default "
      "(\"${PORTAL_AP_PASSWORD_DEFAULT}\"), or set a WPA2 PSK of 8-63 characters.")
  endif ()
  set(PORTAL_AP_PASSWORD "$ENV{PORTAL_AP_PASSWORD}")
else ()
  set(PORTAL_AP_PASSWORD "${PORTAL_AP_PASSWORD_DEFAULT}")
  message(STATUS "PORTAL_AP_PASSWORD not set; using the default provisioning "
                 "AP password \"${PORTAL_AP_PASSWORD_DEFAULT}\".")
endif ()

list(APPEND WFMF_COMMON_DEFS
  PORTAL_AP_PASSWORD=\"${PORTAL_AP_PASSWORD}\")

# Why these fifteen -Wl,-u entries stay, now that every one of them has a
# real caller.
#
# The defect they were built against is plan 4a's Critical C1: the entire
# TLS stack was silently discarded by --gc-sections while the cross-build
# stayed green, because nothing referenced it -- the ELF contained zero
# mbedTLS/roots.h content and the "clean build" proved nothing about the
# artifact. Every 4b module hit the same class as it landed (config_store
# on day one: the object compiled clean and
# `arm-none-eabi-nm wifi_floppy.elf | grep config_store` found nothing at
# all, defined or undefined), because each was written a task or more
# before its caller existed. `-Wl,-u,<symbol>` forces the linker to resolve
# a symbol as if something referenced it, which keeps its section -- and
# the whole graph it references -- alive under --gc-sections. Sections here
# are per-function (-ffunction-sections, implied by the SDK's default build
# flags), so each public entry point needs its own entry; forcing
# config_store_load alone would not keep config_store_save/_erase.
#
# As of plan 4b task 10 that scaffolding is no longer load-bearing: main.c
# calls prov_*, config_store_*, portal_run() and portal_stop() directly,
# and portal_net.c calls dns_handle/dhcp_handle/portal_request, so every
# symbol below is reachable from main() and would survive --gc-sections on
# its own. They are kept anyway, deliberately, for two reasons: they cost
# nothing on a build that already links these symbols, and they are a
# tripwire for the reverse regression -- if a future refactor drops the
# last real caller of one of these entry points, the link keeps it in the
# ELF and the failure shows up as dead code to notice rather than as a
# green build over a silently gutted binary, which is exactly the shape
# 4a's Critical took. Deleting an entry here is only correct together with
# deleting the function it names.
#
# (tls_transport and sntp_sync_blocking predate 4b -- same story, same
# reasoning; see task-9-report.md for that pair's nm/strings evidence and
# task-1-report.md for config_store's.)
list(APPEND WFMF_COMMON_LINK_OPTIONS
  -Wl,-u,tls_transport -Wl,-u,sntp_sync_blocking
  -Wl,-u,config_store_load -Wl,-u,config_store_save -Wl,-u,config_store_erase
  -Wl,-u,prov_init -Wl,-u,prov_on_assoc_result
  -Wl,-u,prov_on_verified_submit -Wl,-u,prov_on_pairing_code_rejected
  -Wl,-u,prov_on_portal_idle_timeout
  -Wl,-u,dns_handle -Wl,-u,dhcp_handle -Wl,-u,portal_request
  -Wl,-u,portal_run -Wl,-u,portal_stop)

# HD spec §7 bench step 10's heap low-water log (main.c heap_free_bytes()):
# every heap growth passes through main.c's __wrap__sbrk, which records the
# break, so core0 can read it without ever calling _sbrk itself -- the SDK's
# _sbrk stores its heap_end back even for sbrk(0), and doing that outside
# malloc's lock while core1 allocates would corrupt the heap.
list(APPEND WFMF_COMMON_LINK_OPTIONS -Wl,--wrap=_sbrk)

# altcp_tls_mbedtls.c is the SDK's own file (patched for mbedtls 3.x
# compatibility -- see pico_lwip's CMakeLists.txt) when the bundled mbedtls
# is 3.x, or lwIP's upstream apps/altcp_tls/altcp_tls_mbedtls.c for 2.x.
# Either way it has calls whose return value this project's -Wall -Wextra
# would flag; it's the SDK's file, not this project's, to hold to that bar.
#
# It also reaches into mbedtls_ssl_context/mbedtls_ssl_session fields
# (out_left, session.start) that mbedtls 3.x wraps in MBEDTLS_PRIVATE(),
# renaming them to private_* unless MBEDTLS_ALLOW_PRIVATE_ACCESS is defined
# for that translation unit (mbedtls/private_access.h) -- without it, this
# exact pico-sdk 2.3.0 + bundled mbedtls 3.6.6 combination fails to compile
# at all ("has no member named 'out_left'"/"'start'"). This is the escape
# hatch mbedtls itself provides for legacy code like this SDK file that
# still needs direct struct access; scoped to just this one file so the
# rest of the tree keeps the private-access discipline.
if (MBEDTLS_VERSION_MAJOR AND MBEDTLS_VERSION_MAJOR GREATER_EQUAL 3)
  set(WFMF_ALTCP_TLS_MBEDTLS_SRC ${PICO_SDK_PATH}/src/rp2_common/pico_lwip/altcp_tls_mbedtls.c)
else ()
  set(WFMF_ALTCP_TLS_MBEDTLS_SRC ${PICO_LWIP_PATH}/src/apps/altcp_tls/altcp_tls_mbedtls.c)
endif ()
set_source_files_properties(
  ${WFMF_ALTCP_TLS_MBEDTLS_SRC}
  PROPERTIES
  COMPILE_OPTIONS "-Wno-unused-result"
  COMPILE_DEFINITIONS "MBEDTLS_ALLOW_PRIVATE_ACCESS")

# GP0/GP1 are this board's default UART pins and are used here for INDEX and
# CHNG - keep stdio off the UART or it will drive the floppy bus.
# Bounds what an unattended USB port costs core0's 1 ms service loop.
# The SDK default is 500 ms per write, which would be catastrophic there:
# wf_log_drain() is called from the same loop that services track changes.
list(APPEND WFMF_COMMON_DEFS PICO_STDIO_USB_STDOUT_TIMEOUT_US=1000)

# UART stays OFF. GP0 and GP1 are INDEX and CHNG on this board -- enabling
# UART stdio would drive the floppy bus. The log goes out over USB CDC only.
# (pico_enable_stdio_uart 0 / pico_enable_stdio_usb 1: wf_firmware_target.)

# (PICO_CRT0_IMAGE_TYPE_TBYB=1 is set on wifi_floppy ONLY, below -- the one
# difference between it and wifi_floppy_install.)
# Fix round 5 (Task 4), MEASURED on the board: rom_explicit_buy hangs --
# after erasing the image's trailing metadata sector, before rewriting it --
# whenever PSRAM (QMI CS1) is configured, and an armed watchdog does not
# reset it. The same buy with PSRAM unconfigured returns 0. So PSRAM is NOT
# brought up before main(): main() calls fw_rom_boot_early() (which buys a
# proven trial) first, then runtime_init_setup_psram() itself, on every boot,
# before anything touches PSRAM. Nothing initialised may live in PSRAM
# (crt0 cannot copy into it before main now) -- only __uninitialized_psram.
list(APPEND WFMF_COMMON_DEFS PICO_RUNTIME_SKIP_INIT_PSRAM=1)
# (pico_hash_binary: wf_firmware_target, so both images carry a hash.)

# Every per-target setting both executables share. The accumulated
# WFMF_COMMON_DEFS / WFMF_COMMON_LINK_OPTIONS above carry the definitions and
# link options; the comments at each list(APPEND) say why each one exists.
function(wf_firmware_target TGT)
  add_executable(${TGT} ${WFMF_FIRMWARE_SOURCES})
  if (TGT STREQUAL "wifi_floppy")
    # build/floppy.pio.h is also what test/test_floppy_pio_golden.c compares.
    pico_generate_pio_header(${TGT} ${CMAKE_CURRENT_LIST_DIR}/src/floppy.pio)
  else ()
    # Same pioasm, same .pio, its own output (two rules may not write one file).
    pico_generate_pio_header(${TGT} ${CMAKE_CURRENT_LIST_DIR}/src/floppy.pio
                             OUTPUT_DIR ${CMAKE_CURRENT_BINARY_DIR}/pio_${TGT})
  endif ()
  target_include_directories(${TGT} PRIVATE src ${CMAKE_CURRENT_LIST_DIR})
  target_include_directories(${TGT} PRIVATE src/vendor/monocypher)
  pico_configure_ip4_address(${TGT} PRIVATE CYW43_DEFAULT_IP_AP_ADDRESS 192.168.4.1)
  target_link_libraries(${TGT}
    pico_stdlib pico_multicore hardware_pio hardware_dma hardware_irq
    hardware_psram hardware_sync hardware_flash pico_flash hardware_i2c hardware_watchdog
    pico_cyw43_arch_lwip_threadsafe_background
    pico_lwip_mbedtls pico_mbedtls pico_lwip_sntp pico_rand)
  add_dependencies(${TGT} wf_version_header)
  target_include_directories(${TGT} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
  target_compile_definitions(${TGT} PRIVATE ${WFMF_COMMON_DEFS})
  target_link_options(${TGT} PRIVATE ${WFMF_COMMON_LINK_OPTIONS})
  pico_enable_stdio_uart(${TGT} 0)
  pico_enable_stdio_usb(${TGT} 1)
  pico_hash_binary(${TGT})
  if (WF_ROM_HOST)
    # After the floppy's own src: its headers are found first (no name is in both, checked 2026-12-02).
    target_include_directories(${TGT} PRIVATE ${WFROM_MB} ${WFROM_ROMNET} ${WFROM_ADAPTER_SRC})
    target_link_libraries(${TGT} hardware_spi hardware_adc)   # the adapter link (SPI1), and its 5 V sense where fitted
    add_dependencies(${TGT} wifirom_version adapter_fw)
    if (WF_BOARD STREQUAL "revd")
      add_dependencies(${TGT} adapter_rescue_fw)
      # Rev D's PSRAM is 16 MB (ISSI IS66WVS16M8; the board header says the PIM726's 8): the linker's PSRAM region
      # and PICO_PSRAM_SIZE_BYTES for this target.
      pico_override_psram_size(${TGT} 16777216)
    endif ()
  endif ()
endfunction()

wf_firmware_target(wifi_floppy)
# 2b (spec D1/D10): every OTA image is a try-before-you-buy image with a hash
# the boot ROM checks. A TBYB image boots only through a flash-update reboot
# and is reverted unless it confirms itself (rom_explicit_buy) -- measured,
# spec M5-M8. The publish script refuses an image that lacks either.
target_compile_definitions(wifi_floppy PRIVATE PICO_CRT0_IMAGE_TYPE_TBYB=1)

# The first-install image: identical, minus TBYB. An absolute-family UF2's
# post-download reboot is a flash-update boot of 0x10000000 (slot 0 of the
# partition table), never of partition A, and the ROM refuses to launch a TBYB
# image outside a flash update of its own partition (research §1) -- so a TBYB
# image dragged in with the table would leave the board in BOOTSEL. A non-TBYB
# image boots on every power-up, exactly like a bought one, and the first OTA
# afterwards is the ordinary TBYB path. PICO_TARGET_NAME (binary info's
# program name) is pinned to "wifi_floppy" so the two .bin files differ only
# in the TBYB bit and the hash that covers it.
wf_firmware_target(wifi_floppy_install)
target_compile_definitions(wifi_floppy_install PRIVATE PICO_TARGET_NAME="wifi_floppy")

# The partition table, as a UF2 for first installs over USB (spec D11).
#
# Fix round 1 (Important 1): CI installs no picotool, but the SDK finds or
# fetches/builds its own (tools/CMakeLists.txt's pico_init_picotool(),
# creating a `picotool` target either way) -- a plain
# `find_program(... REQUIRED)` ignores that and aborts configure wherever
# picotool isn't already on PATH. pico_hash_binary() above only sets a
# target property; it does NOT itself call pico_init_picotool() (that
# happens later, inside pico_add_uf2_output(), called from
# pico_add_extra_outputs() below) -- so `TARGET picotool` would read as
# "not found" here even in the case this exists to handle. Call it directly
# first to force that resolution now, then prefer the resulting target over
# find_program.
pico_init_picotool()
if (TARGET picotool)
  set(WF_PICOTOOL_CMD $<TARGET_FILE:picotool>)
  set(WF_PICOTOOL_DEPENDS picotool)
  message(STATUS "wifi_floppy_pt: using the SDK-built picotool target")
else ()
  find_program(WF_PICOTOOL picotool REQUIRED)
  set(WF_PICOTOOL_CMD ${WF_PICOTOOL})
  set(WF_PICOTOOL_DEPENDS)
  message(STATUS "wifi_floppy_pt: no picotool target; using find_program: ${WF_PICOTOOL}")
endif ()
add_custom_command(
  OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/wifi_floppy_pt.uf2
  COMMAND ${WF_PICOTOOL_CMD} partition create ${CMAKE_CURRENT_LIST_DIR}/partitions.json
          ${CMAKE_CURRENT_BINARY_DIR}/wifi_floppy_pt.uf2
  DEPENDS ${CMAKE_CURRENT_LIST_DIR}/partitions.json
  COMMENT "partition table -> wifi_floppy_pt.uf2")
add_custom_target(wifi_floppy_pt ALL DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/wifi_floppy_pt.uf2)
# Final review C1: the SDK-built picotool is an IMPORTED/external-project
# target, and a file-level DEPENDS on it has no rule to make it in a fresh
# build tree (CI: "no known rule to make picotool"). Order the targets
# instead: the SDK's picotool build runs before this command.
if (WF_PICOTOOL_DEPENDS)
  add_dependencies(wifi_floppy_pt ${WF_PICOTOOL_DEPENDS})
endif ()

pico_add_extra_outputs(wifi_floppy)

# wifi_floppy_install's outputs: pico_add_extra_outputs minus the .uf2 (and
# the .dis/.hex nobody reads). It is not called through pico_add_extra_outputs
# because that would also define PICO_TARGET_NAME="wifi_floppy_install".
picotool_postprocess_binary(wifi_floppy_install)
pico_add_bin_output(wifi_floppy_install)
pico_add_map_output(wifi_floppy_install)

# The single drag-and-drop first-install UF2 (research §6): the partition
# table at flash 0, a blank page over the table's second slot, the non-TBYB
# image at partition A and a blank page at partition B -- every block in the
# absolute family, nothing in the top-of-flash settings sectors. The release
# step copies it out as wifi-floppy-install-<semver>.uf2.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(WF_INSTALL_UF2 ${CMAKE_CURRENT_BINARY_DIR}/wifi-floppy-install.uf2)
add_custom_command(
  OUTPUT ${WF_INSTALL_UF2}
  COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_LIST_DIR}/tools/make_install_uf2.py
          --partitions ${CMAKE_CURRENT_LIST_DIR}/partitions.json
          --pt-uf2 ${CMAKE_CURRENT_BINARY_DIR}/wifi_floppy_pt.uf2
          --image ${CMAKE_CURRENT_BINARY_DIR}/wifi_floppy_install.bin
          --out ${WF_INSTALL_UF2}
  DEPENDS wifi_floppy_install wifi_floppy_pt
          ${CMAKE_CURRENT_BINARY_DIR}/wifi_floppy_pt.uf2
          ${CMAKE_CURRENT_LIST_DIR}/tools/make_install_uf2.py
          ${CMAKE_CURRENT_LIST_DIR}/partitions.json
  COMMENT "first-install UF2 -> wifi-floppy-install.uf2"
  VERBATIM)
add_custom_target(wifi_floppy_install_uf2 ALL DEPENDS ${WF_INSTALL_UF2})
