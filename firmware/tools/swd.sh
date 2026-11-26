#!/usr/bin/env bash
# SWD to a ROM adapter through the main board's Pico running debugprobe_wifirom_port{a,b}.uf2.
#
#   swd.sh check          connect and read CHIP_ID (should end in 0004927)
#   swd.sh flash <elf>    program, verify and reset
#   swd.sh rtt [elf]      stream the adapter's RTT output (Ctrl-C to stop; RTT_SECS=n stops after n seconds)
#   swd.sh roms           list the images in the adapter's store (* = selected)
#   swd.sh rom <rom> [<rom2>]      make this the only image in the store
#   swd.sh rom-add <rom> [<rom2>]  add an image after the others
#   swd.sh select <n>     boot image n
#   swd.sh delete <n>     remove image n from the store
#   swd.sh role 16|hi|lo  one adapter (A500) or one half of a 32-bit pair (A1200/A3000/A4000)
#   swd.sh swap           swap halves (hi <-> lo): a pair fitted the other way round needs no reseating
#                         Any Kickstart dump works (plain, swapped, split pair, zip, Amiga Forever).
#                         Safe with the Amiga running: nothing is reset, the change applies at the
#                         Amiga's next reset (or Ctrl+Amiga+Amiga held 2-10 s steps through them).
#
# SPEED (kHz, default 1000) sets the SWD clock. Start slow; raise it once the link is proven.
set -euo pipefail

SPEED="${SPEED:-1000}"
TOOLS="$(cd "$(dirname "$0")" && pwd)"
OCD=(openocd -f interface/cmsis-dap.cfg -f target/rp2350.cfg -c "adapter speed $SPEED")

case "${1:-}" in
check)
    "${OCD[@]}" -c init -c "echo [format {CHIP_ID = 0x%08x} [read_memory 0x40000000 32 1]]" -c shutdown
    ;;
flash)
    elf="${2:?usage: swd.sh flash <elf>}"
    "${OCD[@]}" -c "program $elf verify reset exit"
    ;;
roms)
    "${OCD[@]}" -f "$TOOLS/romstore.tcl" -c init -c wrom_list -c shutdown 2>&1 | grep -v "^Info \|^Warn \|^Open On\|^Licensed\|^For bug\|^\s*http\|_rv_reset_init\|^adapter speed\|^wrom_\|^[0-9]*$\|shutdown command"
    ;;
rom|rom-add)
    # Any Kickstart dump: plain, byte/word-swapped, split hi/lo or even/odd pair, zip, Amiga Forever.
    cmd="$1"; shift
    [ $# -ge 1 ] || { echo "usage: swd.sh $cmd <rom> [<rom2>]  (or a WROM .bin from romslot.py)"; exit 1; }
    if [ $# -eq 1 ] && [ "$(head -c 4 "$1")" = "WROM" ]; then
        img="$1"
    else
        img="$(mktemp -t wifirom-img).bin"
        python3 "$TOOLS/romslot.py" -o "$img" "$@"
    fi
    if [ "$cmd" = rom ]; then act="wrom_replace $img $(mktemp -t wifirom-set).bin"; else act="wrom_add $img"; fi
    "${OCD[@]}" -f "$TOOLS/romstore.tcl" -c init -c wrom_safe_workarea -c "$act" -c wrom_list -c shutdown 2>&1 \
        | grep -v "^Info \|^Warn \|^Open On\|^Licensed\|^For bug\|^\s*http\|_rv_reset_init\|^adapter speed\|^wrom_\|^[0-9]*$\|shutdown command\|^wrote \|^verified \|^auto erase\|^Padding\|^No working\|^\*\*"
    ;;
delete)
    [ -n "${2:-}" ] || { echo "usage: swd.sh delete <n>  (see swd.sh roms)"; exit 1; }
    "${OCD[@]}" -f "$TOOLS/romstore.tcl" -c init -c wrom_safe_workarea -c "wrom_delete $2" -c wrom_list -c shutdown 2>&1 \
        | grep -v "^Info \|^Warn \|^Open On\|^Licensed\|^For bug\|^\s*http\|_rv_reset_init\|^adapter speed\|^wrom_\|^[0-9]*$\|shutdown command"
    ;;
select)
    [ -n "${2:-}" ] || { echo "usage: swd.sh select <n>  (see swd.sh roms)"; exit 1; }
    "${OCD[@]}" -f "$TOOLS/romstore.tcl" -c init -c wrom_safe_workarea -c "wrom_select $2 $(mktemp -t wifirom-sel).bin" \
        -c wrom_list -c shutdown 2>&1 | grep -v "^Info \|^Warn \|^Open On\|^Licensed\|^For bug\|^\s*http\|_rv_reset_init\|^adapter speed\|^wrom_\|^[0-9]*$\|shutdown command"
    ;;
role|swap)
    if [ "$1" = swap ]; then what=swap; else what="${2:?usage: swd.sh role 16|hi|lo}"; fi
    # Like images, a new role is put in place at the Amiga's next reset.
    "${OCD[@]}" -f "$TOOLS/romstore.tcl" -c init -c wrom_safe_workarea -c "wrom_set_role $what $(mktemp -t wifirom-role).bin" \
        -c "echo {it applies from the Amiga's next reset}" -c shutdown 2>&1 \
        | grep -v "^Info \|^Warn \|^Open On\|^Licensed\|^For bug\|^\s*http\|_rv_reset_init\|^adapter speed\|^wrom_\|^[0-9]*$\|shutdown command"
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
    sed -n '2,20p' "$0"; exit 1
    ;;
esac
