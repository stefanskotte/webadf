#!/usr/bin/env python3
"""Turn any Kickstart ROM dump into a 'WROM' flash-slot image for a wifirom adapter.

    romslot.py [-o out.bin] [--key rom.key] <rom> [<rom2>]

You should never have to know how a ROM was dumped. Accepted, and detected automatically:
  * plain images as the 68k sees them (emulator .rom files, most downloads)
  * byte-swapped dumps (16-bit EPROM burner images), word-swapped and fully reversed 32-bit dumps
  * split pairs given as two files, in either order: 32-bit hi/lo halves (A1200/A3000/A4000 ROM pairs)
    and 8-bit even/odd byte pairs
  * .zip archives holding one image or one pair (TOSEC-style downloads)
  * Amiga Forever encrypted images ('AMIROMTYPE1'), decrypted with rom.key: --key, or a rom.key next to
    the ROM file
Every candidate layout is tried and scored by the Kickstart checksum (sum of all 32-bit words, with
end-around carry, is 0xFFFFFFFF), then by the 68k reset signature at the start (11 1x 4E F9). The
winner is written in the one canonical form (big-endian, whole image), which is also what webadf sends.

The output is the container from INTEGRATION.md: u32 magic 'WROM' (0x4D4F5257), u32 version 1,
u32 size, u32 crc32 of the payload (all little-endian), then the payload.
Without -o it writes <first rom's name>.wrom.bin next to the current directory's working files.
"""
import argparse
import io
import os
import struct
import sys
import zipfile
import zlib

WROM_MAGIC = 0x4D4F5257
WROM_VERSION = 1
SIZES = (256 * 1024, 512 * 1024)
CLOANTO_MAGIC = b"AMIROMTYPE1"


class RomError(Exception):
    pass


# ---------------------------------------------------------------------------------------------------
# Byte-level layouts


def swap16(b: bytes) -> bytes:
    out = bytearray(len(b))
    out[0::2], out[1::2] = b[1::2], b[0::2]
    return bytes(out)


def swap_words32(b: bytes) -> bytes:  # ABCD -> CDAB
    out = bytearray(len(b))
    out[0::4], out[1::4], out[2::4], out[3::4] = b[2::4], b[3::4], b[0::4], b[1::4]
    return bytes(out)


def reverse32(b: bytes) -> bytes:  # ABCD -> DCBA
    out = bytearray(len(b))
    out[0::4], out[1::4], out[2::4], out[3::4] = b[3::4], b[2::4], b[1::4], b[0::4]
    return bytes(out)


SINGLE_LAYOUTS = {
    "as is": lambda b: b,
    "byte-swapped": swap16,
    "word-swapped (32-bit)": swap_words32,
    "byte-reversed (32-bit)": reverse32,
}


def interleave(a: bytes, b: bytes, unit: int) -> bytes:
    """a's units first, then b's: unit 2 joins 32-bit hi/lo halves, unit 1 joins even/odd bytes."""
    out = bytearray(len(a) + len(b))
    step = 2 * unit
    for i in range(unit):
        out[i::step] = a[i::unit]
        out[unit + i::step] = b[i::unit]
    return bytes(out)


# ---------------------------------------------------------------------------------------------------
# Scoring


def kick_checksum_ok(rom: bytes) -> bool:
    s = 0
    for (w,) in struct.iter_unpack(">I", rom):
        s += w
        if s > 0xFFFFFFFF:
            s = (s & 0xFFFFFFFF) + 1
    return s == 0xFFFFFFFF


def has_reset_signature(rom: bytes) -> bool:
    return rom[0] == 0x11 and (rom[1] & 0xF0) == 0x10 and rom[2:4] == b"\x4e\xf9"


def score(rom: bytes) -> int:
    return (2 if kick_checksum_ok(rom) else 0) + (1 if has_reset_signature(rom) else 0)


# ---------------------------------------------------------------------------------------------------
# Input


def find_key(path: str, key_arg: str | None) -> bytes:
    candidates = [key_arg] if key_arg else []
    candidates += [os.path.join(os.path.dirname(os.path.abspath(path)), "rom.key")]
    for c in candidates:
        if c and os.path.isfile(c):
            return open(c, "rb").read()
    raise RomError(f"{path}: Amiga Forever encrypted ROM; put rom.key next to it or pass --key")


def decrypt_cloanto(data: bytes, key: bytes) -> bytes:
    body = data[len(CLOANTO_MAGIC):]
    return bytes(b ^ key[i % len(key)] for i, b in enumerate(body))


def read_inputs(paths: list[str], key_arg: str | None) -> list[tuple[str, bytes]]:
    """Returns (name, data) for each ROM file, unpacking zips and decrypting Amiga Forever images."""
    out = []
    for p in paths:
        raw = open(p, "rb").read()
        if zipfile.is_zipfile(io.BytesIO(raw)):
            with zipfile.ZipFile(io.BytesIO(raw)) as z:
                members = [m for m in z.infolist() if not m.is_dir()
                           and (m.file_size in SIZES or m.file_size * 2 in SIZES
                                or m.file_size - len(CLOANTO_MAGIC) in SIZES)]
                if not members:
                    raise RomError(f"{p}: no 256/512 KB ROM image inside the zip")
                for m in sorted(members, key=lambda m: m.filename):
                    out.append((f"{p}:{m.filename}", z.read(m)))
        else:
            out.append((p, raw))
    decoded = []
    for name, data in out:
        if data.startswith(CLOANTO_MAGIC):
            data = decrypt_cloanto(data, find_key(name.split(":")[0], key_arg))
            name += " (decrypted)"
        decoded.append((name, data))
    return decoded


def normalise(inputs: list[tuple[str, bytes]]) -> tuple[bytes, str]:
    """Finds the layout that makes a valid Kickstart. Returns (canonical image, description)."""
    candidates = []  # (score, description, image)
    if len(inputs) == 1:
        (name, data), = inputs
        if len(data) not in SIZES:
            raise RomError(f"{name}: {len(data)} bytes; only 256 KB and 512 KB images are supported"
                           + (" (1 MB images are for 32-bit machines with extended ROMs)" if len(data) == 1 << 20 else ""))
        for desc, f in SINGLE_LAYOUTS.items():
            img = f(data)
            candidates.append((score(img), desc, img))
    elif len(inputs) == 2:
        (na, a), (nb, b) = inputs
        if len(a) != len(b) or len(a) * 2 not in SIZES:
            raise RomError(f"a split pair must be two files of the same size, 128 or 256 KB each "
                           f"(got {len(a)} and {len(b)} bytes)")
        for first, second, order in ((a, b, f"{os.path.basename(na)} first"), (b, a, f"{os.path.basename(nb)} first")):
            for unit, kind in ((2, "32-bit hi/lo pair"), (1, "even/odd byte pair")):
                for desc, f in SINGLE_LAYOUTS.items():
                    if unit == 1 and desc != "as is":
                        continue  # byte pairs have no swaps inside a file
                    if unit == 2 and desc not in ("as is", "byte-swapped"):
                        continue
                    img = interleave(f(first), f(second), unit) if unit == 2 else interleave(first, second, unit)
                    candidates.append((score(img), f"{kind}, {order}" + ("" if desc == "as is" else f", halves {desc}"), img))
    else:
        raise RomError("give one ROM file, or two files of a split pair")

    candidates.sort(key=lambda c: -c[0])
    best_score, desc, img = candidates[0]
    if best_score == 0:
        if len(inputs) == 1:
            return inputs[0][1], "as is (WARNING: no Kickstart checksum or reset signature found in any layout)"
        raise RomError("no ordering of the pair gives a valid Kickstart")
    if best_score >= 2:
        ver = struct.unpack_from(">H", img, 12)[0]
        if ver < 34:
            desc += " (WARNING: Kickstart older than 1.3 is not supported: it may not boot, and can leave the machine in a state its next Kickstart trips over)"
    if best_score < 3:
        desc += " (WARNING: " + ("Kickstart checksum does not add up" if best_score == 1 else "no reset signature") + ")"
    ties = [c for c in candidates if c[0] == best_score and c[2] != img]
    if ties:
        desc += f" (WARNING: also matches {ties[0][1]}; check the result)"
    return img, desc


def main() -> int:
    ap = argparse.ArgumentParser(description="Make a wifirom flash-slot image from any Kickstart dump.")
    ap.add_argument("roms", nargs="+", help="ROM file, zip, or the two files of a split pair")
    ap.add_argument("-o", "--output", help="output file (default: <first rom>.wrom.bin)")
    ap.add_argument("--key", help="rom.key for Amiga Forever encrypted ROMs")
    args = ap.parse_args()
    try:
        img, desc = normalise(read_inputs(args.roms, args.key))
    except (RomError, OSError) as e:
        print(f"romslot: {e}", file=sys.stderr)
        return 1

    out = args.output or os.path.splitext(os.path.basename(args.roms[0]))[0] + ".wrom.bin"
    ver, rev = struct.unpack_from(">HH", img, 12)
    crc = zlib.crc32(img) & 0xFFFFFFFF
    with open(out, "wb") as f:
        f.write(struct.pack("<4I", WROM_MAGIC, WROM_VERSION, len(img), crc))
        f.write(img)
    what = f"Kickstart {ver}.{rev}" if kick_checksum_ok(img) else "not a checksummed Kickstart"
    print(f"{out}: {len(img) // 1024} KB, {what}, crc32 {crc:08x}\n  layout: {desc}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
