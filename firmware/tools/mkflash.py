#!/usr/bin/env python3
"""Builds a 16 MB adapter flash image (for the WinUAE model, firmware/sim): images in the store layout
of rom_store.h, plus the settings sector (role, selection).

    mkflash.py -o flash.bin [--role 16|hi|lo] [--select N] <rom> [<rom> ...]

Each <rom> is any Kickstart dump romslot.py accepts; use "a+b" for a split pair given as two files.
The firmware itself is not included: the model runs the firmware's code inside WinUAE.
"""
import argparse, os, struct, sys, zlib
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import romslot

FLASH = 16 << 20
STORE_START, SELECT_OFF = 0x100000, 0xFF000
ROLES = {"16": 0, "hi": 1, "lo": 2}

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("-o", "--output", required=True)
    ap.add_argument("--role", choices=ROLES, default="16")
    ap.add_argument("--select", type=int, default=None, help="image to boot (default: none = the first)")
    ap.add_argument("roms", nargs="+")
    a = ap.parse_args()
    flash = bytearray(b"\xff" * FLASH)
    off, offs = STORE_START, []
    for r in a.roms:
        img, desc = romslot.normalise(romslot.read_inputs(r.split("+"), None))
        crc = zlib.crc32(img) & 0xffffffff
        flash[off:off + 16] = struct.pack("<4I", romslot.WROM_MAGIC, romslot.WROM_VERSION, len(img), crc)
        flash[off + 16:off + 16 + len(img)] = img
        ver, rev = struct.unpack_from(">HH", img, 12)
        print(f"  {len(offs)}  @0x{off:07x}  {len(img) // 1024} KB  crc32 {crc:08x}  {ver}.{rev}  ({os.path.basename(r)})")
        offs.append((off, crc))
        off = (off + 16 + len(img) + 0xfff) & ~0xfff
    words = [0xffffffff] * 4
    if a.select is not None:
        o, c = offs[a.select]
        words = [0x4c455357, o, c, ~o & 0xffffffff]
    role = ROLES[a.role]
    words += [0x454c4f52, role, ~role & 0xffffffff]
    flash[SELECT_OFF:SELECT_OFF + 28] = struct.pack("<7I", *words)
    open(a.output, "wb").write(flash)
    print(f"{a.output}: {len(offs)} image(s), role {a.role}" + (f", selected {a.select}" if a.select is not None else ""))

if __name__ == "__main__":
    main()
