#!/usr/bin/env bash
# Builds Raspberry Pi's debugprobe for the wifirom main board's Pico 2 W, once per FFC port.
# Output: firmware/debugprobe/out/debugprobe_wifirom_port{a,b}.uf2
#
# Needs: PICO_SDK_PATH (pico-sdk 2.x), cmake, ninja, arm-none-eabi-gcc, git.
set -euo pipefail

TAG=debugprobe-v2.3.1
HERE="$(cd "$(dirname "$0")" && pwd)"
WORK="${WORK:-$HERE/.build}"
OUT="$HERE/out"
: "${PICO_SDK_PATH:?set PICO_SDK_PATH to a pico-sdk checkout}"

mkdir -p "$WORK" "$OUT"
if [ ! -d "$WORK/debugprobe" ]; then
    git clone -q --depth 1 --branch "$TAG" --recurse-submodules --shallow-submodules \
        https://github.com/raspberrypi/debugprobe.git "$WORK/debugprobe"
fi
# A pico2.h without a default UART or LED, found before the SDK's own (user board dirs are searched
# first). The stock one puts stdio on GP0/GP1, which are RUN_A and SWDIO_A here, and an LED on GP25,
# which is the CYW43's chip select on a Pico 2 W. TinyUSB's board_init() and stdio_uart_init() both
# act on these. debugprobe's CMake only accepts PICO_BOARD=pico2, so the name has to stay.
mkdir -p "$WORK/boards"
sed -E '/define PICO_DEFAULT_(UART|UART_TX_PIN|UART_RX_PIN|LED_PIN) /d' \
    "$PICO_SDK_PATH/src/boards/include/boards/pico2.h" > "$WORK/boards/pico2.h"

# wifirom: the CDC port is bridged to the adapter link (SPI) instead of a UART: cdc_link.c replaces
# cdc_uart.c, and the build links the SPI and ADC drivers it needs. Both edits are re-applied each time.
cp "$HERE/cdc_link.c" "$WORK/debugprobe/src/cdc_uart.c"
grep -q "hardware_spi" "$WORK/debugprobe/CMakeLists.txt" || \
    sed -i.bak 's/^        hardware_pio$/        hardware_pio\n        hardware_spi\n        hardware_adc/' "$WORK/debugprobe/CMakeLists.txt"

for port in a b; do
    n=$([ $port = a ] && echo 0 || echo 1)
    b="$WORK/build-$port"
    # The port is baked into the header, not passed as -D: overriding CMAKE_C_FLAGS drops the
    # SDK's own flags (CPU type included). Ports build one after the other, so this is safe.
    { echo "#define WIFIROM_PORT $n"; cat "$HERE/board_wifirom_config.h"; } \
        > "$WORK/debugprobe/include/board_pico_config.h"
    # PICO_BOARD=pico2: the Pico 2 W is the same RP2350A and flash; debugprobe never touches the radio.
    cmake -S "$WORK/debugprobe" -B "$b" -G Ninja -DDEBUG_ON_PICO=ON -DPICO_BOARD=pico2 \
        -DPICO_BOARD_HEADER_DIRS="$WORK/boards" -DPICO_SDK_PATH="$PICO_SDK_PATH" >/dev/null
    ninja -C "$b" >/dev/null
    cp "$b/debugprobe_on_pico2.uf2" "$OUT/debugprobe_wifirom_port$port.uf2"
    echo "built $OUT/debugprobe_wifirom_port$port.uf2"
done
