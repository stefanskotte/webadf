# openocd helpers for the adapter's image store (see firmware/adapter/src/rom_store.h), used by swd.sh.
#
# Safe while an Amiga is running on the adapter: flash is written by openocd's algorithm with the work
# area in the adapter's scratch RAM, backed up and restored around it, so the ROM table in main SRAM is
# never touched and PIO + DMA keep serving while the CPU is halted. Nothing here resets the adapter:
# a new image or selection is picked up at the Amiga's next reset.

set WROM_START 0x100000
set WROM_END   0x1000000
set WSEL_OFF   0xFF000

proc wrom_safe_workarea {} {
    foreach t [target names] {
        catch { $t configure -work-area-phys 0x20080000 -work-area-size 0x2000 -work-area-backup 1 }
    }
}

proc wrom_word {addr} { return [lindex [read_memory $addr 32 1] 0] }

# openocd's RP2350 flash algorithm leaves the coprocessors (FPU, GPIO/RCP) disabled in CPACR; the
# firmware's next FPU instruction would then fault. And a core left halted pauses the system timer
# (TIMER DBGPAUSE), so both cores must be resumed. Halt/resume around flash work with these.
proc wrom_halt {} {
    global wrom_cpacr
    halt
    set wrom_cpacr [wrom_word 0xE000ED88]
}
proc wrom_resume {} {
    global wrom_cpacr
    write_memory 0xE000ED88 32 $wrom_cpacr
    foreach t [target names] {
        catch { $t arp_poll }
        if {[$t curstate] eq "halted"} { targets $t; resume }
    }
    targets rp2350.cm0
}

# Lists the store; leaves the flash offset just past the last image in wrom_end.
proc wrom_list {} {
    global WROM_START WROM_END WSEL_OFF wrom_end
    set sel_off -1
    set sel_crc -1
    if {[wrom_word [expr {0x10000000 + $WSEL_OFF}]] == 0x4c455357} {
        set sel_off [wrom_word [expr {0x10000000 + $WSEL_OFF + 4}]]
        set sel_crc [wrom_word [expr {0x10000000 + $WSEL_OFF + 8}]]
    }
    set off $WROM_START
    set i 0
    while {$off + 16 <= $WROM_END} {
        set h [read_memory [expr {0x10000000 + $off}] 32 4]
        if {[lindex $h 0] != 0x4d4f5257 || [lindex $h 1] != 1} break
        set size [lindex $h 2]
        set crc [lindex $h 3]
        set p [read_memory [expr {0x10000000 + $off + 16}] 8 16]
        set kick ""
        if {[lindex $p 0] == 0x11 && [lindex $p 2] == 0x4e && [lindex $p 3] == 0xf9} {
            set kick [format "Kickstart %d.%d" [expr {[lindex $p 12] * 256 + [lindex $p 13]}] [expr {[lindex $p 14] * 256 + [lindex $p 15]}]]
        }
        set mark [expr {($off == $sel_off && $crc == $sel_crc) ? "*" : " "}]
        echo [format "%s %2d  @0x%07x  %4d KB  crc32 %08x  %s" $mark $i $off [expr {$size / 1024}] $crc $kick]
        set off [expr {($off + 16 + $size + 0xfff) & ~0xfff}]
        incr i
    }
    echo [format "   %d image(s), %d KB free  (* = selected; none marked = the first boots)" $i [expr {($WROM_END - $off) / 1024}]]
    echo "   role: [wrom_role_name [wrom_role_of [wrom_settings]]]"
    set wrom_end $off
    return

}

# Writes a WROM file at flash offset $off, and erases the sector after it so the list ends there.
proc wrom_write {file off} {
    global WROM_END
    set size [file size $file]
    if {$off + $size > $WROM_END} { error "not enough flash: need [expr {$size / 1024}] KB at [format 0x%x $off]" }
    wrom_halt
    flash write_image erase $file [expr {0x10000000 + $off}] bin
    flash verify_image $file [expr {0x10000000 + $off}] bin
    set next [expr {($off + $size + 0xfff) & ~0xfff}]
    if {$next < $WROM_END} { flash erase_address [expr {0x10000000 + $next}] 0x1000 }
    wrom_resume
}

# The settings sector (rom_store.c): [0] 'WSEL' [1] offset [2] crc [3] ~offset [4] 'ROLE' [5] role [6] ~role.
proc wrom_settings {} {
    global WSEL_OFF
    return [read_memory [expr {0x10000000 + $WSEL_OFF}] 32 7]
}
proc wrom_role_of {w} {
    if {[lindex $w 4] == 0x454c4f52 && [lindex $w 6] == (~[lindex $w 5] & 0xffffffff)} { return [lindex $w 5] }
    return 0
}
proc wrom_role_name {r} {
    return [lindex {"16-bit (one adapter, whole images)" "32-bit pair, high half (D31-D16)" "32-bit pair, low half (D15-D0)"} $r]
}
# Writes the settings sector. sel = {offset crc} or {} for none.
proc wrom_write_settings {sel role tmp} {
    global WSEL_OFF
    if {[llength $sel] == 2} {
        set a [list 0x4c455357 [lindex $sel 0] [lindex $sel 1] [expr {~[lindex $sel 0] & 0xffffffff}]]
    } else {
        set a [list 0xffffffff 0xffffffff 0xffffffff 0xffffffff]
    }
    lappend a 0x454c4f52 $role [expr {~$role & 0xffffffff}]
    set fp [open $tmp wb]
    puts -nonewline $fp [binary format i7 $a]
    close $fp
    wrom_halt
    flash write_image erase $tmp [expr {0x10000000 + $WSEL_OFF}] bin
    wrom_resume
}
proc wrom_current_sel {} {
    set w [wrom_settings]
    if {[lindex $w 0] == 0x4c455357} { return [list [lindex $w 1] [lindex $w 2]] }
    return {}
}

# Selects image n as the one to boot (from the Amiga's next reset).
proc wrom_select {n tmp} {
    global WROM_START WROM_END
    set off $WROM_START
    for {set i 0} {$off + 16 <= $WROM_END} {incr i} {
        set h [read_memory [expr {0x10000000 + $off}] 32 4]
        if {[lindex $h 0] != 0x4d4f5257 || [lindex $h 1] != 1} break
        if {$i == $n} {
            wrom_write_settings [list $off [lindex $h 3]] [wrom_role_of [wrom_settings]] $tmp
            echo [format "selected %d (@0x%07x): it boots from the Amiga's next reset" $n $off]
            return
        }
        set off [expr {($off + 16 + [lindex $h 2] + 0xfff) & ~0xfff}]
    }
    error "no image $n in the store"
}

# Sets this adapter's role: 16, hi, lo, or swap (hi <-> lo). Takes effect at the Amiga's next reset.
proc wrom_set_role {what tmp} {
    set cur [wrom_role_of [wrom_settings]]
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
    wrom_write_settings [wrom_current_sel] $r $tmp
    echo "role: [wrom_role_name $cur] -> [wrom_role_name $r]"
}
