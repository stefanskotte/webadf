#!/usr/bin/env bash
# SWD to a ROM adapter through the main board's Pico running debugprobe_wifirom_port{a,b}.uf2.
#
#   swd.sh check          connect and read CHIP_ID (should end in 0004927)
#   swd.sh flash <elf>    program, verify and reset
#   swd.sh rtt [elf]      stream the adapter's RTT output (Ctrl-C to stop)
#
# SPEED (kHz, default 1000) sets the SWD clock. Start slow; raise it once the link is proven.
set -euo pipefail

SPEED="${SPEED:-1000}"
OCD=(openocd -f interface/cmsis-dap.cfg -f target/rp2350.cfg -c "adapter speed $SPEED")

case "${1:-}" in
check)
    "${OCD[@]}" -c init -c "echo [format {CHIP_ID = 0x%08x} [read_memory 0x40000000 32 1]]" -c shutdown
    ;;
flash)
    elf="${2:?usage: swd.sh flash <elf>}"
    "${OCD[@]}" -c "program $elf verify reset exit"
    ;;
rtt)
    # Find the RTT control block from the ELF if given; otherwise search all of SRAM.
    if [ -n "${2:-}" ]; then
        addr=$(arm-none-eabi-nm "$2" | awk '$3 == "_SEGGER_RTT" {print "0x"$1}')
        setup="rtt setup $addr 64 \"SEGGER RTT\""
    else
        setup="rtt setup 0x20000000 0x82000 \"SEGGER RTT\""
    fi
    "${OCD[@]}" -c init -c "$setup" -c "rtt start" -c "rtt server start 9090 0" >/tmp/wifirom-openocd.log 2>&1 &
    ocd=$!
    trap 'kill $ocd 2>/dev/null' EXIT
    for _ in $(seq 50); do nc -z localhost 9090 2>/dev/null && break; sleep 0.1; done
    nc localhost 9090
    ;;
*)
    sed -n '2,9p' "$0"; exit 1
    ;;
esac
