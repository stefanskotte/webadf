#!/usr/bin/env python3
"""Checks that romslot.py turns every dump layout of a Kickstart back into the same image.

    test_romslot.py <kickstart.rom> [...]

No ROMs live in this repo: pass your own (plain images). For each one, this builds every layout
romslot accepts (swapped, reversed, split pairs in both orders, zip, Amiga Forever with a made-up key)
and checks the slot's payload CRC matches the original.
"""
import os
import subprocess
import sys
import tempfile
import zipfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import romslot as rs  # noqa: E402


def main() -> int:
    if len(sys.argv) < 2:
        print(__doc__.strip().splitlines()[2].strip())
        return 2
    passed = failed = 0
    with tempfile.TemporaryDirectory() as t:
        def put(name, data):
            p = os.path.join(t, name)
            open(p, "wb").write(data)
            return p

        for rom in sys.argv[1:]:
            c = open(rom, "rb").read()
            want = zlib.crc32(c) & 0xFFFFFFFF
            hi = b"".join(c[i:i + 2] for i in range(0, len(c), 4))
            lo = b"".join(c[i + 2:i + 4] for i in range(0, len(c), 4))
            key = bytes(range(7, 104))
            zp = os.path.join(t, "k.zip")
            with zipfile.ZipFile(zp, "w") as z:
                z.writestr("Kickstart.rom", rs.swap16(c))
            cases = {
                "plain": [put("a.rom", c)],
                "byte-swapped": [put("b.rom", rs.swap16(c))],
                "word-swapped": [put("c.rom", rs.swap_words32(c))],
                "byte-reversed": [put("d.rom", rs.reverse32(c))],
                "hi/lo pair": [put("hi.bin", hi), put("lo.bin", lo)],
                "lo/hi pair": [put("lo2.bin", lo), put("hi2.bin", hi)],
                "hi/lo pair, swapped halves": [put("his.bin", rs.swap16(hi)), put("los.bin", rs.swap16(lo))],
                "odd/even pair": [put("odd.bin", c[1::2]), put("even.bin", c[0::2])],
                "zip": [zp],
                "Amiga Forever": [put("af.rom", rs.CLOANTO_MAGIC + bytes(b ^ key[i % len(key)] for i, b in enumerate(c)))],
            }
            put("rom.key", key)
            for name, files in cases.items():
                out = os.path.join(t, "out.bin")
                r = subprocess.run([sys.executable, os.path.join(HERE, "romslot.py"), "-o", out, *files],
                                   capture_output=True, text=True)
                got = zlib.crc32(open(out, "rb").read()[16:]) & 0xFFFFFFFF if r.returncode == 0 else None
                if got == want:
                    passed += 1
                else:
                    failed += 1
                    print(f"FAIL {os.path.basename(rom)}: {name}: {r.stdout}{r.stderr}")
    print(f"{passed} passed, {failed} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
