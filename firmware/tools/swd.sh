#!/usr/bin/env bash
# SWD to a ROM adapter through the main board's Pico running debugprobe_wifirom_port{a,b}.uf2.
#
#   swd.sh check          connect and read CHIP_ID (should end in 0004927)
#   swd.sh flash <elf>    program, verify and reset
#   swd.sh rtt [elf]      stream the adapter's RTT output (Ctrl-C to stop; RTT_SECS=n stops after n seconds)
#   swd.sh rom <rom> [<rom2>]  write any Kickstart dump (plain, swapped, split pair, zip, Amiga Forever)
#                         to the adapter's flash slot at 1 MB, then reset it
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
rom)
    # Any Kickstart dump: plain, byte/word-swapped, split hi/lo or even/odd pair, zip, Amiga Forever.
    [ -n "${2:-}" ] || { echo "usage: swd.sh rom <rom> [<rom2>]  (or a WROM .bin from romslot.py)"; exit 1; }
    shift
    if [ $# -eq 1 ] && [ "$(head -c 4 "$1")" = "WROM" ]; then
        slot="$1"
    else
        slot="$(mktemp -t wifirom-slot).bin"
        python3 "$(dirname "$0")/romslot.py" -o "$slot" "$@"
    fi
    "${OCD[@]}" -c "program $slot 0x10100000 verify reset exit"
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
    # -d: don't read stdin. Without it nc quits as soon as stdin is at EOF (a script, a pipe, </dev/null)
    # and nothing is shown.
    if [ -n "${RTT_SECS:-}" ]; then
        nc -d localhost 9090 & nc_pid=$!
        sleep "$RTT_SECS"
        kill $nc_pid 2>/dev/null || true
    else
        nc -d localhost 9090
    fi
    ;;
*)
    sed -n '2,11p' "$0"; exit 1
    ;;
esac
