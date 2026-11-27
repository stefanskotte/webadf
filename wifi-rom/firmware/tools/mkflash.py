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
STORE_START, SET_A = 0x100000, 0xFE000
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
    # settings sector A (rom_store.c): 'WSET' seq sel_off sel_crc role check
    so, sc = (offs[a.select] if a.select is not None else (0xffffffff, 0))
    role = ROLES[a.role]
    w = [0x54455357, 1, so, sc, role]
    w.append(~(w[0] ^ w[1] ^ w[2] ^ w[3] ^ w[4]) & 0xffffffff)
    flash[SET_A:SET_A + 24] = struct.pack("<6I", *w)
    open(a.output, "wb").write(flash)
    print(f"{a.output}: {len(offs)} image(s), role {a.role}" + (f", selected {a.select}" if a.select is not None else ""))

if __name__ == "__main__":
    main()
