#!/usr/bin/env python3
"""Talks to a ROM adapter over the main-board link (the debugprobe's CDC port bridged to SPI).

    link.py [--port /dev/cu.usbmodemNNNN] hello
    link.py list
    link.py select <n>            boot image n from the Amiga's next reset
    link.py role 16|hi|lo         from the Amiga's next reset
    link.py delete <n>
    link.py upload <rom> [<rom2>] any Kickstart dump (see romslot.py); added to the store
    link.py log [-f]              the adapter's log (-f: keep following)
    link.py reset [ms]            hold the Amiga's /RESET for ms (default 500)
    link.py reset2                two resets 1.5 s apart (meant to open the ROM banner)
      NOTE (issue #14): the main board pulls /RESET only, which resets the chips but not the 68000, so the
      adapter doesn't see a reset: the new image/selection and the banner need a keyboard reset for now.
    link.py bootsel               reboot the main board's Pico into BOOTSEL (to load new firmware)
    (select also takes --reset: select, then reset the Amiga into it)

Everything is safe with the Amiga running: the adapter keeps serving from SRAM throughout, and a new
image or selection is only used from the next reset. Frames: see firmware/adapter/src/link.c and
firmware/debugprobe/cdc_link.c.
"""
import argparse
import glob
import os
import struct
import sys
import termios
import time
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import romslot  # noqa: E402

STATUS = {0: "ok", 1: "unknown command", 2: "bad arguments", 3: "no space", 4: "CRC mismatch",
          5: "out of order", 6: "flash write failed"}
BRIDGE = {1: "no READY from the adapter (timeout)", 2: "adapter not powered (Amiga off?)", 3: "bad frame"}
ROLES = {"16": 0, "hi": 1, "lo": 2}
ROLE_NAMES = ["16-bit, whole images", "32-bit pair, high half", "32-bit pair, low half"]


class Link:
    def __init__(self, port, baud=termios.B115200):
        self.fd = os.open(port, os.O_RDWR | os.O_NOCTTY)
        a = termios.tcgetattr(self.fd)
        a[0] = a[1] = 0                                   # iflag, oflag: raw
        a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
        a[3] = 0                                          # lflag: raw
        a[4] = a[5] = baud
        a[6][termios.VMIN] = 0
        a[6][termios.VTIME] = 10
        termios.tcsetattr(self.fd, termios.TCSANOW, a)
        termios.tcflush(self.fd, termios.TCIOFLUSH)

    def _read(self, n, timeout=25.0):
        out = b""
        t0 = time.time()
        while len(out) < n:
            chunk = os.read(self.fd, n - len(out))
            if chunk:
                out += chunk
            elif time.time() - t0 > timeout:
                raise TimeoutError(f"no answer from the bridge ({len(out)}/{n} bytes)")
        return out

    def reset(self, ms=500):
        os.write(self.fd, b"\xa6" + struct.pack("<H", ms))
        h = self._read(4, timeout=ms / 1000 + 5)
        if h[0] != 0x5A:
            raise IOError(f"bad bridge reply {h.hex()}")

    def call(self, cmd, payload=b""):
        frame = bytes([cmd]) + payload
        os.write(self.fd, b"\xa5" + struct.pack("<H", len(frame)) + frame)
        h = self._read(4)
        if h[0] != 0x5A:
            raise IOError(f"bad bridge reply {h.hex()}")
        if h[1]:
            raise IOError(BRIDGE.get(h[1], f"bridge status {h[1]}"))
        r = self._read(struct.unpack("<H", h[2:4])[0])
        n = struct.unpack("<H", r[:2])[0]
        echo, st, body = r[2], r[3], r[4:2 + n]
        if echo != cmd:
            raise IOError(f"answer to command {echo:#x}, expected {cmd:#x}")
        if st:
            raise IOError(f"adapter: {STATUS.get(st, st)}")
        return body


def find_port():
    ports = sorted(glob.glob("/dev/cu.usbmodem*"))
    if not ports:
        sys.exit("link: no main board found (no /dev/cu.usbmodem*)")
    return ports[0]


def cmd_hello(l):
    b = l.call(0x01)
    proto, role, count, cur, sel, phase = struct.unpack_from("<BBBbbB", b)
    crc, reads, late, switches = struct.unpack_from("<4I", b, 6)
    print(f"{b[22:].decode(errors='replace')}  (link protocol {proto})")
    print(f"role {ROLE_NAMES[role]}; {count} image(s); serving {cur} (crc32 {crc:08x}); selected {sel}")
    print(f"bus {reads} reads, {late} late; {switches} switches; banner phase {phase}")


def cmd_list(l):
    b = l.call(0x02)
    count, sel, cur = struct.unpack_from("<Bbb", b)
    for i in range(count):
        off, size, crc, ver, rev, flags = struct.unpack_from("<3I2HB", b, 3 + 17 * i)
        what = f"Kickstart {ver}.{rev}" if flags & 1 else "ROM image"
        mark = ("*" if i == sel else " ") + (">" if i == cur else " ")
        note = "" if flags & 2 else "  [wrong size for this role]"
        print(f"{mark} {i:2d}  @0x{off:07x}  {size // 1024:4d} KB  crc32 {crc:08x}  {what}{note}")
    print("   (* = selected for the next reset, > = being served now)")


def cmd_upload(l, roms):
    img, desc = romslot.normalise(romslot.read_inputs(roms, None))
    crc = zlib.crc32(img) & 0xFFFFFFFF
    print(f"{len(img) // 1024} KB, crc32 {crc:08x}, layout: {desc}")
    off = struct.unpack("<I", l.call(0x10, struct.pack("<II", len(img), crc)))[0]
    t0 = time.time()
    for pos in range(0, len(img), 1024):
        l.call(0x11, struct.pack("<I", pos) + img[pos:pos + 1024])
        if pos % (64 * 1024) == 0:
            print(f"\r  {pos // 1024} / {len(img) // 1024} KB", end="", flush=True)
    idx = l.call(0x12)[0]
    dt = time.time() - t0
    print(f"\r  added as image {idx} at 0x{off:07x} in {dt:.1f} s ({len(img) / 1024 / dt:.0f} KB/s)")


def main():
    ap = argparse.ArgumentParser(description="Talk to a ROM adapter over the main-board link.")
    ap.add_argument("--port")
    ap.add_argument("cmd", choices=["hello", "list", "select", "role", "delete", "upload", "log", "reset", "reset2",
                                    "bootsel"])
    ap.add_argument("args", nargs="*")
    ap.add_argument("--reset", action="store_true", help="with select: reset the Amiga into it")
    ap.add_argument("-f", "--follow", action="store_true", help="with log: keep following")
    a = ap.parse_args()
    port = a.port or find_port()
    if a.cmd == "bootsel":
        Link(port, termios.B1200)   # the bridge reboots into BOOTSEL when the port is set to 1200 baud
        print("main board rebooting into BOOTSEL; load firmware with: picotool load -x <uf2>")
        return
    l = Link(port)
    try:
        if a.cmd == "hello":
            cmd_hello(l)
        elif a.cmd == "list":
            cmd_list(l)
        elif a.cmd == "select":
            l.call(0x03, bytes([int(a.args[0])]))
            if a.reset:
                l.reset()
                print(f"selected {a.args[0]} and reset the Amiga into it")
            else:
                print(f"selected {a.args[0]}: it boots from the Amiga's next reset")
        elif a.cmd == "log":
            while True:
                t = l.call(0x06)
                if t:
                    sys.stdout.write(t.decode(errors="replace"))
                    sys.stdout.flush()
                if not a.follow:
                    break
                time.sleep(0.3)
        elif a.cmd == "reset":
            ms = int(a.args[0]) if a.args else 500
            l.reset(ms)
            print(f"Amiga reset ({ms} ms)")
        elif a.cmd == "reset2":
            l.reset()
            time.sleep(1.5)
            l.reset()
            print("Amiga reset twice: the ROM banner should be up")
        elif a.cmd == "role":
            l.call(0x04, bytes([ROLES[a.args[0]]]))
            print(f"role {a.args[0]}: from the Amiga's next reset")
        elif a.cmd == "delete":
            l.call(0x05, bytes([int(a.args[0])]))
            print(f"deleted {a.args[0]}")
        elif a.cmd == "upload":
            cmd_upload(l, a.args)
    except (IOError, TimeoutError) as e:
        sys.exit(f"link: {e}")


if __name__ == "__main__":
    main()
