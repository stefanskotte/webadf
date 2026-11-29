#!/usr/bin/env python3
"""Checks `swd.sh install` without hardware (DRY_RUN=1 prints the openocd commands): the backup comes first, every
write lands below 0xFC000 (the menu config, the settings and the image store are never touched), the image goes into
slot A, slot B's first sector is blanked, and a TBYB or oversized image is refused.

    test_swd_install.py
"""
import os
import re
import struct
import subprocess
import tempfile
import unittest

TOOLS = os.path.dirname(os.path.abspath(__file__))
PROTECT = 0xFC000


def image(size, tbyb):
    b = bytearray(os.urandom(size))
    struct.pack_into("<5I", b, 0x138, 0xFFFFDED3, 0x42 | 1 << 8 | (0x1021 | (0x8000 if tbyb else 0)) << 16, 0x1FF, 0,
                     0xAB123579)
    return bytes(b)


class Install(unittest.TestCase):
    def run_install(self, img):
        with tempfile.TemporaryDirectory() as d:
            with open(os.path.join(d, "romserve_install.bin"), "wb") as f:
                f.write(img)
            with open(os.path.join(d, "romserve_pt.bin"), "wb") as f:
                f.write(b"\xd3\xde\xff\xff" + bytes(112))
            env = dict(os.environ, DRY_RUN="1", BUILD=d, BACKUP=os.path.join(d, "backup.bin"))
            return subprocess.run([os.path.join(TOOLS, "swd.sh"), "install"], env=env, capture_output=True, text=True)

    def test_commands(self):
        size = 112068
        r = self.run_install(image(size, False))
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        cmds = [l.strip()[3:] for l in r.stdout.splitlines() if l.strip().startswith("-c ")]
        self.assertTrue(cmds[0] == "init" and cmds[1] == "reset init")
        self.assertRegex(cmds[2], r"^dump_image \S+backup\.bin 0x1c000000 0x100000$")   # the backup, before any write
        writes = []
        for c in cmds:
            m = re.match(r"flash write_image erase (\S+) (0x[0-9a-f]+) bin", c)
            if m:
                n = os.path.getsize(m.group(1)) if os.path.exists(m.group(1)) else (116 if "pt" in m.group(1) else size)
                writes.append((int(m.group(2), 16) - 0x10000000, n))
            m = re.match(r"flash erase_address (0x[0-9a-f]+) (0x[0-9a-f]+)", c)
            if m:
                writes.append((int(m.group(1), 16) - 0x10000000, int(m.group(2), 16)))
            self.assertFalse(re.search(r"fill|write_bank|erase_sector|mass_erase", c), c)
        self.assertIn((0x0, 116), writes)          # the partition table at flash 0
        self.assertIn((0x1000, 0x1000), writes)    # its second slot blank
        self.assertIn((0x8000, size), writes)      # slot A
        self.assertIn((0x80000, 0x1000), writes)   # slot B's first sector blank
        for off, n in writes:
            end = (off + n + 0xFFF) & ~0xFFF       # openocd erases whole 4 KB sectors
            self.assertLessEqual(end, PROTECT, (hex(off), n))
        self.assertTrue(any(c.startswith("verify_image") and "0x1c008000" in c for c in cmds))
        self.assertEqual(cmds[-2:], ["reset run", "shutdown"])

    def test_refusals(self):
        r = self.run_install(image(4096, True))
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("TBYB", r.stdout + r.stderr)
        r = self.run_install(image(0x77000 + 4, False))
        self.assertNotEqual(r.returncode, 0)
        r = self.run_install(bytes(8192))
        self.assertNotEqual(r.returncode, 0)
        self.assertIn("no IMAGE_DEF", r.stdout + r.stderr)


# romstore.tcl's flash work on a RUNNING adapter (swd.sh rom, rom-add, select, delete, role, swap) under a fake openocd:
# the flash driver clobbers the QMI address translation, as the RP2350 driver's FUNC_FLASH_RESET_ADDRESS_TRANS does;
# by the resume ATRANS0-7 must hold the slot's translation again.
TCL_FAKE_OPENOCD = r"""
set qmi {0x04000108 0x04000400 0x04000800 0x04000c00 0 0 0 0}   ;# booted from slot A: ATRANS0 base 8 sectors
set log {}
proc halt {} { global log; lappend log halt }
proc resume {} { global log qmi; lappend log [list resume $qmi] }
proc targets {args} {}
proc target {what} { return {rp2350.cm0} }
proc rp2350.cm0 {args} { if {[lindex $args 0] eq "curstate"} { return halted }; return {} }
proc echo {args} {}
proc read_memory {addr width n} {
    global qmi
    if {$addr == 0x400d0034} { return [lrange $qmi 0 [expr {$n - 1}]] }
    set out {}; for {set i 0} {$i < $n} {incr i} { lappend out 0 }; return $out
}
proc write_memory {addr width data} {
    global qmi log
    if {$addr == 0x400d0034} { set qmi $data }
    lappend log [list write $addr $data]
}
proc flash {args} { global qmi log; set qmi {0 0 0 0 0 0 0 0}; lappend log [list flash {*}$args] }
proc verify_image {args} {}
source $romstore
wrom_guarded { flash write_image erase /x.bin 0x10100000 bin }
puts [lindex $log end]
"""


@unittest.skipUnless(subprocess.run(["which", "tclsh"], capture_output=True).returncode == 0, "no tclsh")
class RomstoreKeepsTranslation(unittest.TestCase):
    def test_atrans_restored_before_resume(self):
        script = "set romstore {%s}\n%s" % (os.path.join(TOOLS, "romstore.tcl"), TCL_FAKE_OPENOCD)
        r = subprocess.run(["tclsh"], input=script, capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)
        last = r.stdout.strip()
        self.assertTrue(last.startswith("resume"), last)
        self.assertIn("0x04000108 0x04000400 0x04000800 0x04000c00 0 0 0 0", last)   # the slot's mapping is back


if __name__ == "__main__":
    unittest.main()
