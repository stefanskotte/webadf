#!/usr/bin/env bash
# SWD to a ROM adapter through the main board's Pico running debugprobe_wifirom_port{a,b}.uf2.
#
#   swd.sh check          connect and read CHIP_ID (should end in 0004927)
#   swd.sh install [<bin>]  the first install of the A/B firmware (once per adapter; updates then come over the link):
#                         backs up flash 0-1 MB to a file first, writes the partition table, the non-TBYB
#                         romserve_install.bin into slot A and blanks slot B's first sector, then resets. Never writes
#                         0xFC000 and above (menu config, settings, the image store). DRY_RUN=1 prints the openocd
#                         commands and changes nothing. Again later: the same (slot A, B blanked).
#   swd.sh restore <backup>  writes a backup's 0-0xFBFFF back (the firmware as it was before install), then resets
#   swd.sh flash <elf>    program, verify and reset (an unpartitioned image at flash 0: it overwrites the partition
#                         table, so on an installed adapter use install; bench images (bringup, benchtest) only)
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

# The A/B layout (adapter/partitions.json, adapter/src/fw_slot.h): where install writes. Nothing at or above PROTECT.
SLOT_A=0x8000; SLOT_B=0x80000; IMAGE_MAX=$((0x77000)); PROTECT=$((0xFC000))
BUILD="${BUILD:-$TOOLS/../adapter/build}"

# Checks a .bin's (first $2 bytes) or an .elf's IMAGE_DEF: fails, saying why, if it is a TBYB image (the update build,
# which the boot ROM starts only through a flash-update reboot into its slot) or has none.
image_type() {
    python3 - "$1" "${2:-0}" <<'PY'
import struct, sys
b = open(sys.argv[1], 'rb').read(int(sys.argv[2]) or -1)
for p in range(0, len(b) - 8, 4):
    if struct.unpack_from('<I', b, p)[0] == 0xffffded3:
        w = struct.unpack_from('<I', b, p + 4)[0]
        if w & 0xff == 0x42:
            if (w >> 16) & 0x8000:
                sys.exit("this is a TBYB image (romserve, the update build the main board sends): "
                         "use romserve_install (swd.sh install)")
            sys.exit(0)
sys.exit("no IMAGE_DEF found: not an RP2350 image")
PY
}

# Runs openocd with these commands (-c each), or with DRY_RUN=1 prints them, one per line.
ocd_run() {
    if [ "${DRY_RUN:-0}" = 1 ]; then
        printf '%s\n' "${OCD[*]}"
        for c in "$@"; do printf '  -c %s\n' "$c"; done
        return 0
    fi
    local args=()
    for c in "$@"; do args+=(-c "$c"); done
    "${OCD[@]}" "${args[@]}"
}

case "${1:-}" in
install)
    img="${2:-$BUILD/romserve_install.bin}"; pt="$BUILD/romserve_pt.bin"
    [ -f "$img" ] && [ -f "$pt" ] || { echo "build the adapter first (cmake --build adapter/build): need $img and $pt"; exit 1; }
    size=$(wc -c <"$img" | tr -d ' ')
    [ "$size" -le "$IMAGE_MAX" ] || { echo "$img is $size bytes: a slot takes $IMAGE_MAX"; exit 1; }
    [ "$((SLOT_A + size))" -le "$PROTECT" ] || exit 1
    # The TBYB flag in the image's IMAGE_TYPE item: a TBYB image in slot A would never boot (only a flash-update
    # reboot starts one). The update build (romserve.bin) is for the link; this wants romserve_install.bin.
    image_type "$img" 4096 || exit 1
    backup="${BACKUP:-$PWD/adapter-backup-$(date +%Y%m%d-%H%M%S).bin}"
    echo "backing up flash 0-1 MB to $backup, then: partition table @0, blank @0x1000, $(basename "$img") ($size bytes) @$SLOT_A, blank @$SLOT_B"
    # Every write below is under PROTECT: the table's two sectors, slot A's sectors for the image, slot B's first.
    # (Writes take physical offsets at 0x10000000 + off; the backup and the read-back go through the untranslated window
    # 0x1c000000, as romstore.tcl's do: on an installed adapter the boot ROM maps only the running slot at 0x10000000,
    # so a read_bank past it fails (bench 2026-11-29: "Failed to read memory at 0x10078000").) The reset stops the bus: the Amiga, if on, needs a reset after.
    ocd_run init "reset init" \
        "dump_image $backup 0x1c000000 0x100000" \
        "flash write_image erase $pt 0x10000000 bin" \
        "flash erase_address 0x10001000 0x1000" \
        "flash write_image erase $img $(printf 0x%08x $((0x10000000 + SLOT_A))) bin" \
        "verify_image $img $(printf 0x%08x $((0x1c000000 + SLOT_A))) bin" \
        "flash erase_address $(printf 0x%08x $((0x10000000 + SLOT_B))) 0x1000" \
        "reset run" shutdown
    [ "${DRY_RUN:-0}" = 1 ] || echo "installed: the adapter boots slot A; keep $backup (swd.sh restore $backup undoes it)"
    ;;
restore)
    backup="${2:?usage: swd.sh restore <backup.bin from swd.sh install>}"
    [ "$(wc -c <"$backup" | tr -d ' ')" -eq $((0x100000)) ] || { echo "$backup is not a 1 MB backup"; exit 1; }
    part="$(mktemp -t wifirom-restore).bin"
    head -c "$PROTECT" "$backup" >"$part"   # the firmware's part only: config and settings stay as they are now
    ocd_run init "reset init" "flash write_image erase $part 0x10000000 bin" "verify_image $part 0x1c000000 bin" \
        "reset run" shutdown
    ;;
check)
    "${OCD[@]}" -c init -c "echo [format {CHIP_ID = 0x%08x} [read_memory 0x40000000 32 1]]" -c shutdown
    ;;
flash)
    elf="${2:?usage: swd.sh flash <elf>}"
    image_type "$elf" || exit 1
    ocd_run "program $elf verify reset exit"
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
    sed -n '2,28p' "$0"; exit 1
    ;;
esac
