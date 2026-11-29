# openocd helpers for the adapter's image store (see firmware/adapter/src/rom_store.h), used by swd.sh.
#
# Safe while an Amiga is running on the adapter: flash is written by openocd's algorithm with the work
# area in the adapter's scratch RAM, backed up and restored around it, so the ROM table in main SRAM is
# never touched and PIO + DMA keep serving while the CPU is halted. Nothing here resets the adapter:
# a new image or selection is picked up at the Amiga's next reset.
#
# Power loss at any point leaves a working adapter (issue #11):
#   - an image's WROM header is written last, so a cut-off image has none: the list ends before it and
#     the next write reuses the space;
#   - replacing images adds the new one, selects it, then deletes the old ones (magic cleared to 0, one
#     word: they are skipped from then on);
#   - settings live in two sectors (A, B) with a sequence number and a check word; a write goes to the
#     one not in use, so a cut write leaves the previous settings.

set WROM_START 0x100000
set WROM_END   0x1000000
set SET_A      0xFE000
set SET_B      0xFF000

proc wrom_safe_workarea {} {
    foreach t [target names] {
        catch { $t configure -work-area-phys 0x20080000 -work-area-size 0x2000 -work-area-backup 1 }
    }
}

proc wrom_word {addr} { return [lindex [read_memory $addr 32 1] 0] }

# Reads go through the RP2350's uncached, untranslated flash window (0x1c000000): the cached one (0x10000000) can
# return what was there before a write openocd just made, and once the adapter boots from a partition-table slot
# (swd.sh install) both 0x10000000 and 0x14000000 are translated to that slot (the store would read wrong or fault).
# Writes (flash write_image / erase_address / fillw at 0x10000000 + offset) take physical offsets either way.
#
# openocd's RP2350 flash algorithm leaves the coprocessors (FPU, GPIO/RCP) disabled in CPACR; the
# firmware's next FPU instruction would then fault. And a core left halted pauses the system timer
# (TIMER DBGPAUSE), so both cores must be resumed. Halt/resume around flash work with these.
#
# And the QMI's address translation: once the adapter boots from a partition-table slot, ATRANS0 maps that slot at
# 0x10000000 (the running firmware's code). openocd's RP2350 flash driver resets the translation before its raw flash
# commands (FUNC_FLASH_RESET_ADDRESS_TRANS) and doesn't put it back, so the firmware resumed after it would fetch its code
# from physical 0x0xxxx: the partition table and slot A's start, not its slot. ATRANS0-7 (QMI 0x400d0034-0x400d0050) are
# saved at the halt and written back before the resume. (On an unpartitioned adapter they hold the identity mapping, so
# this changes nothing there.)
set QMI_ATRANS0 0x400d0034
proc wrom_halt {} {
    global wrom_cpacr wrom_atrans QMI_ATRANS0
    halt
    set wrom_cpacr [wrom_word 0xE000ED88]
    set wrom_atrans [read_memory $QMI_ATRANS0 32 8]
}
# Runs script with the CPU halted for flash work, resuming it whatever happens.
proc wrom_guarded {script} {
    wrom_halt
    set rc [catch {uplevel 1 $script} err]
    wrom_resume
    if {$rc} { error $err }
}
proc wrom_resume {} {
    global wrom_cpacr wrom_atrans QMI_ATRANS0
    write_memory $QMI_ATRANS0 32 $wrom_atrans
    write_memory 0xE000ED88 32 $wrom_cpacr
    foreach t [target names] {
        catch { $t arp_poll }
        if {[$t curstate] eq "halted"} { targets $t; resume }
    }
    targets rp2350.cm0
}

# ---- settings (rom_store.c). v2, what is written at rest:
#   [0] 'WST2' [1] seq [2] selected offset (~0 none) [3] its crc [4] role [5] n [6..6+n) menu order (offsets)
#   [6+n] check = ~xor of the words before it
# v3, only while a compaction step is under way (or was cut short by a power loss): 'WST3', words [0]-[5] as v2,
#   [6] bridge from [7] bridge to, [8..8+n) order, [8+n] check. The store's walk, arriving at `from`, carries on
#   at `to` (to = the end of flash: the walk ends at `from`). The adapter closes it when it next starts (a reset or
#   power cycle), at the next upload, or at its next compaction step; until then this tool reads and lists the store
#   right but won't change it.
# v1 (still read): [0] 'WSET' [1] seq [2] sel offset [3] crc [4] role [5] check, no order.

proc wrom_set_read {off} {
    set w [read_memory [expr {0x1c000000 + $off}] 32 6]
    lassign $w m seq so sc role n
    if {$role > 2} { return {} }
    if {$m == 0x54455357} {
        if {$n != (~($m ^ $seq ^ $so ^ $sc ^ $role) & 0xffffffff)} { return {} }
        return [list $seq $so $sc $role {} {}]
    }
    set hdr [expr {$m == 0x33545357 ? 8 : 6}]
    if {($m != 0x32545357 && $m != 0x33545357) || $n > 32} { return {} }
    set all [read_memory [expr {0x1c000000 + $off}] 32 [expr {$hdr + 1 + $n}]]
    set x 0
    foreach v [lrange $all 0 [expr {$hdr - 1 + $n}]] { set x [expr {$x ^ $v}] }
    if {[lindex $all [expr {$hdr + $n}]] != (~$x & 0xffffffff)} { return {} }
    set order {}
    if {$n > 0} { set order [lrange $all $hdr [expr {$hdr - 1 + $n}]] }
    set bridge {}
    if {$hdr == 8} { set bridge [lrange $all 6 7] }
    return [list $seq $so $sc $role $order $bridge]
}

# The settings in force: {seq sel_off sel_crc role where order bridge} (where: A, B, or - for none / the old
# format; order: the menu order's offsets, empty = store order; bridge: {from to} or empty, see v3 above).
proc wrom_settings {} {
    global SET_A SET_B
    set a [wrom_set_read $SET_A]
    set b [wrom_set_read $SET_B]
    if {[llength $a] && [llength $b]} {
        if {(([lindex $a 0] - [lindex $b 0]) & 0xffffffff) < 0x80000000} { return [wrom_set_where $a A] }
        return [wrom_set_where $b B]
    }
    if {[llength $a]} { return [wrom_set_where $a A] }
    if {[llength $b]} { return [wrom_set_where $b B] }
    # the older single-sector format in B: 'WSEL' off crc ~off 'ROLE' role ~role
    set w [read_memory [expr {0x1c000000 + $SET_B}] 32 7]
    set so 0xffffffff; set sc 0; set role 0
    if {[lindex $w 0] == 0x4c455357 && [lindex $w 3] == (~[lindex $w 1] & 0xffffffff)} { set so [lindex $w 1]; set sc [lindex $w 2] }
    if {[lindex $w 4] == 0x454c4f52 && [lindex $w 6] == (~[lindex $w 5] & 0xffffffff) && [lindex $w 5] <= 2} { set role [lindex $w 5] }
    return [list 0 $so $sc $role - {} {}]
}
proc wrom_set_where {r where} { return [list {*}[lrange $r 0 3] $where [lindex $r 4] [lindex $r 5]] }

# Refuses to change a store with a compaction step left half done (see v3 above).
proc wrom_check_settled {} {
    if {[llength [lindex [wrom_settings] 6]]} {
        error "a compaction on the adapter was cut short: let the adapter settle it first (start it: reset or power the Amiga; or upload an image over the link)"
    }
}

proc wrom_role_name {r} {
    return [lindex {"16-bit (one adapter, whole images)" "32-bit pair, high half (D31-D16)" "32-bit pair, low half (D15-D0)"} $r]
}

# Writes new settings (v2) into the sector not in use (inside wrom_guarded), keeping the menu order.
proc wrom_settings_write {so sc role tmp} {
    global SET_A SET_B
    wrom_check_settled
    set cur [wrom_settings]
    set off [expr {[lindex $cur 4] eq "A" ? $SET_B : $SET_A}]
    set seq [expr {([lindex $cur 0] + 1) & 0xffffffff}]
    set order [lindex $cur 5]
    set w [list 0x32545357 $seq $so $sc $role [llength $order] {*}$order]
    set x 0
    foreach v $w { set x [expr {$x ^ $v}] }
    lappend w [expr {~$x & 0xffffffff}]
    set fp [open $tmp wb]
    puts -nonewline $fp [binary format i[llength $w] $w]
    close $fp
    flash write_image erase $tmp [expr {0x10000000 + $off}] bin
}

# ---- images

# Walks the store: a list of {index offset size crc} for live images; leaves the end in wrom_end.
proc wrom_entries {} {
    global WROM_START WROM_END wrom_end
    set out {}
    set bridge [lindex [wrom_settings] 6]
    set off $WROM_START
    set i 0
    while {1} {
        if {[llength $bridge] && $off == [lindex $bridge 0]} {
            if {[lindex $bridge 1] >= $WROM_END} break
            set off [lindex $bridge 1]
        }
        if {$off + 16 > $WROM_END} break
        set h [read_memory [expr {0x1c000000 + $off}] 32 4]
        lassign $h m v size crc
        # magic: 'WROM' live; any other bit-subset of it (0, or a delete torn by a power cut) removed (rom_store.c
        # walk_node). version: 1, or 0xFFFF0001 for a once image (Boot once; rom_bus.h): the low half is 1
        if {($m & ~0x4d4f5257 & 0xffffffff) != 0 || ($v & 0xffff) != 1 || $size == 0 || $size > $WROM_END - $off - 16} break
        if {$m == 0x4d4f5257} { lappend out [list $i $off $size $crc]; incr i }
        set off [expr {($off + 16 + $size + 0xfff) & ~0xfff}]
    }
    set wrom_end $off
    return $out
}

proc wrom_list {} {
    global WROM_END wrom_end
    set st [wrom_settings]
    foreach e [wrom_entries] {
        lassign $e i off size crc
        set p [read_memory [expr {0x1c000000 + $off + 16}] 8 16]
        set kick ""
        if {[lindex $p 0] == 0x11 && [lindex $p 2] == 0x4e && [lindex $p 3] == 0xf9} {
            set kick [format "Kickstart %d.%d" [expr {[lindex $p 12] * 256 + [lindex $p 13]}] [expr {[lindex $p 14] * 256 + [lindex $p 15]}]]
        }
        set mark [expr {($off == [lindex $st 1] && $crc == [lindex $st 2]) ? "*" : " "}]
        echo [format "%s %2d  @0x%07x  %4d KB  crc32 %08x  %s" $mark $i $off [expr {$size / 1024}] $crc $kick]
    }
    echo [format "   %d KB free  (* = selected; none marked = the first boots)" [expr {($WROM_END - $wrom_end) / 1024}]]
    echo "   role: [wrom_role_name [lindex $st 3]]"
    return
}

# Writes a WROM file at the end of the store, header last; returns its offset and crc.
proc wrom_append {file} {
    global WROM_END wrom_end
    wrom_check_settled
    wrom_entries
    set off $wrom_end
    set size [file size $file]
    if {$off + $size > $WROM_END} { error "not enough flash: need [expr {$size / 1024}] KB, [expr {($WROM_END - $off) / 1024}] KB free" }
    set fp [open $file rb]; set data [read $fp]; close $fp
    set hdr "$file.hdr"; set body "$file.body"
    set fp [open $hdr wb]; puts -nonewline $fp [string range $data 0 15]; close $fp
    set fp [open $body wb]; puts -nonewline $fp [string range $data 16 end]; close $fp
    binary scan [string range $data 12 15] i crc
    set crc [expr {$crc & 0xffffffff}]
    flash write_image erase $body [expr {0x10000000 + $off + 16}] bin   ; # payload (erases from $off)
    verify_image $body [expr {0x1c000000 + $off + 16}] bin   ; # (read back through the untranslated window)
    set next [expr {($off + $size + 0xfff) & ~0xfff}]
    if {$next < $WROM_END} { flash erase_address [expr {0x10000000 + $next}] 0x1000 }   ; # the list ends here
    flash write_image $hdr [expr {0x10000000 + $off}] bin              ; # header last: now it exists
    # (openocd's verify_image misreports a 16-byte image here: compare the header words directly)
    binary scan [string range $data 0 15] iiii h0 h1 h2 h3
    set want [list [expr {$h0 & 0xffffffff}] [expr {$h1 & 0xffffffff}] [expr {$h2 & 0xffffffff}] [expr {$h3 & 0xffffffff}]]
    foreach got [read_memory [expr {0x1c000000 + $off}] 32 4] w $want {
        if {$got != $w} { error [format "header at 0x%x did not program" $off] }
    }
    return [list $off $crc]
}

# Deletes the image at flash offset off: its magic word is cleared to 0 (one word, no erase).
proc wrom_delete_at {off} {
    wrom_check_settled
    flash fillw [expr {0x10000000 + $off}] 0 1
}

# rom-add: append an image.
proc wrom_add {file} {
    wrom_guarded { set r [wrom_append $file] }
    echo [format "added @0x%07x; it can be picked from the Amiga's next reset" [lindex $r 0]]
}

# rom: make this the only image. Add, select, then delete the others, so a power loss at any step
# leaves either the old images or the new one bootable.
proc wrom_replace {file tmp} {
    wrom_guarded {
        set r [wrom_append $file]
        set st [wrom_settings]
        wrom_settings_write [lindex $r 0] [lindex $r 1] [lindex $st 3] $tmp
        foreach e [wrom_entries] {
            if {[lindex $e 1] != [lindex $r 0]} { wrom_delete_at [lindex $e 1] }
        }
    }
    echo [format "now the only image (@0x%07x), selected; it boots from the Amiga's next reset" [lindex $r 0]]
}

# Selects image n as the one to boot (from the Amiga's next reset).
proc wrom_select {n tmp} {
    foreach e [wrom_entries] {
        if {[lindex $e 0] == $n} {
            wrom_guarded { wrom_settings_write [lindex $e 1] [lindex $e 3] [lindex [wrom_settings] 3] $tmp }
            echo [format "selected %d (@0x%07x): it boots from the Amiga's next reset" $n [lindex $e 1]]
            return
        }
    }
    error "no image $n in the store"
}

# Deletes image n (frees nothing until a future compaction, but it is gone from the list at once).
proc wrom_delete {n} {
    foreach e [wrom_entries] {
        if {[lindex $e 0] == $n} {
            wrom_guarded { wrom_delete_at [lindex $e 1] }
            echo [format "deleted %d (@0x%07x)" $n [lindex $e 1]]
            return
        }
    }
    error "no image $n in the store"
}

# Sets this adapter's role: 16, hi, lo, or swap (hi <-> lo). Takes effect at the Amiga's next reset.
proc wrom_set_role {what tmp} {
    set st [wrom_settings]
    set cur [lindex $st 3]
    switch -- $what {
        16 { set r 0 }
        hi { set r 1 }
        lo { set r 2 }
        swap {
            if {$cur == 0} { error "this adapter is 16-bit: give it a half first (swd.sh role hi|lo)" }
            set r [expr {$cur == 1 ? 2 : 1}]
        }
        default { error "role must be 16, hi, lo or swap" }
    }
    wrom_guarded { wrom_settings_write [lindex $st 1] [lindex $st 2] $r $tmp }
    echo "role: [wrom_role_name $cur] -> [wrom_role_name $r]"
}
