#!/usr/bin/env python3
"""Talks to a ROM adapter over the main-board link (the debugprobe's CDC port bridged to SPI).

    link.py [--port /dev/cu.usbmodemNNNN] hello
    link.py list
    link.py select <n>            boot image n from the Amiga's next reset
    link.py role 16|hi|lo         from the Amiga's next reset
    link.py delete <n>
    link.py arrange <i> <j> ...   menu order (indices from list; the rest follow in store order)
    link.py arrange --default <i> [<j> ...]   the same, and image i becomes the default
                                  (with no order given, the current one is kept)
    link.py upload <rom> [<rom2>] any Kickstart dump (see romslot.py); added to the store
    link.py log [-f]              the adapter's log (-f: keep following)
    link.py read <n> <file>       copy image n's payload back out of the adapter's flash (512 bytes at a time)
    link.py restart <n>           restart the running Amiga into image n now (the default is left alone)
    link.py menu                  restart the running Amiga into the ROM banner (pick with the keys)
    link.py restart spike         SPIKE (boot menu phase 1): restart into the chip RAM backup test (32 KB at
                                  $40000 backed up into the adapter, overwritten, restored, verified), then
                                  back into the running image; prints the adapter's spike lines
    link.py restart spike fill    TEST ONLY: the same, but the region is first filled with a known pattern (every
                                  byte value; DESTROYS what was at $40000-$47FFF) and checked after the restore
      Both need no reset line: the adapter catches the CPU in the ROM and sends it through RESET + JMP, as
      ColdReboot() does (issue #14). They work whenever the Amiga uses the ROM (Workbench, a guru, the
      insert-disk screen); a program that has turned the OS off and never calls the ROM can't be caught.
    link.py reset [ms]            hold the Amiga's /RST for ms (default 500). On a 68000 that resets the
                                  chips only, and an idle CPU (in STOP) then sleeps for good: use restart.
    link.py bootsel               reboot the main board's Pico into BOOTSEL (to load new firmware)
    (select also takes --restart: select, then restart the Amiga into it)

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
          5: "out of order", 6: "flash write failed", 7: "busy compacting the store (ask again)"}
BRIDGE = {1: "no READY from the adapter (timeout)", 2: "adapter not powered (Amiga off?)", 3: "bad frame"}
ROLES = {"16": 0, "hi": 1, "lo": 2}
ROLE_NAMES = ["16-bit, whole images", "32-bit pair, high half", "32-bit pair, low half"]


class AdapterError(IOError):
    def __init__(self, status, msg):
        super().__init__(msg)
        self.status = status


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
            raise AdapterError(st, f"adapter: {STATUS.get(st, st)}")
        return body


def find_port():
    ports = sorted(glob.glob("/dev/cu.usbmodem*"))
    if not ports:
        sys.exit("link: no main board found (no /dev/cu.usbmodem*)")
    return ports[0]


def cmd_hello(l):
    b = l.call(0x01)
    proto, role, count, cur, sel, phase = struct.unpack_from("<BBBbbB", b)
    crc, reads, late, switches, free = struct.unpack_from("<5I", b, 6)
    print(f"{b[26:].decode(errors='replace')}  (link protocol {proto})")
    print(f"role {ROLE_NAMES[role]}; {count} image(s); serving {cur} (crc32 {crc:08x}); selected {sel}")
    print(f"free {free // 1024} KB (removed images' space included: an upload compacts first)")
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
    print("   (menu order; * = selected for the next reset, > = being served now)")


def list_images(l):
    b = l.call(0x02)
    count = b[0]
    return [struct.unpack_from("<3I", b, 3 + 17 * i) for i in range(count)]   # (offset, size, crc)


READ_MAX = 512


def cmd_read(l, idx, path):
    imgs = list_images(l)
    if not 0 <= idx < len(imgs):
        sys.exit(f"read: no image {idx} (list shows {len(imgs)})")
    _, size, crc = imgs[idx]
    got = bytearray()
    with open(path, "wb") as f:
        while len(got) < size:
            n = min(READ_MAX, size - len(got))
            got += l.call(0x09, struct.pack("<3IH", crc, size, len(got), n))
            if len(got) % (64 * 1024) == 0:
                print(f"\r{len(got) // 1024} / {size // 1024} KB", end="", flush=True)
        f.write(got)
    ok = zlib.crc32(bytes(got)) == crc
    print(f"\r{size // 1024} KB written to {path}; crc32 {zlib.crc32(bytes(got)):08x} {'matches' if ok else 'DOES NOT MATCH'} the image's {crc:08x}")
    if not ok:
        sys.exit(1)


def cmd_arrange(l, idx, default):
    imgs = list_images(l)
    for i in idx + ([default] if default is not None else []):
        if not 0 <= i < len(imgs):
            raise IOError(f"no image {i} (list has {len(imgs)})")
    if len(set(idx)) != len(idx):
        raise IOError("an image is named twice")
    order = idx if idx else list(range(len(imgs)))   # --default alone: keep the current order
    p = bytes([len(order)]) + b"".join(struct.pack("<II", imgs[i][2], imgs[i][1]) for i in order)
    if default is None:
        p += bytes([0]) + struct.pack("<II", 0, 0)
    else:
        p += bytes([1]) + struct.pack("<II", imgs[default][2], imgs[default][1])
    l.call(0x08, p)
    cmd_list(l)


def cmd_upload(l, roms):
    img, desc = romslot.normalise(romslot.read_inputs(roms, None))
    crc = zlib.crc32(img) & 0xFFFFFFFF
    print(f"{len(img) // 1024} KB, crc32 {crc:08x}, layout: {desc}")
    for _ in range(30):   # a compaction to make room answers "busy" every ~10 s until it is done
        try:
            off = struct.unpack("<I", l.call(0x10, struct.pack("<II", len(img), crc)))[0]
            break
        except AdapterError as e:
            if e.status != 7:
                raise
            print("  compacting the store to make room ...")
    else:
        raise IOError("adapter: still compacting")
    t0 = time.time()
    for pos in range(0, len(img), 1024):
        l.call(0x11, struct.pack("<I", pos) + img[pos:pos + 1024])
        if pos % (64 * 1024) == 0:
            print(f"\r  {pos // 1024} / {len(img) // 1024} KB", end="", flush=True)
    idx = l.call(0x12)[0]
    dt = time.time() - t0
    print(f"\r  added as image {idx} at 0x{off:07x} in {dt:.1f} s ({len(img) / 1024 / dt:.0f} KB/s)")


def restart(l, n):
    """n: image index, None = the banner, "spike" = the chip RAM backup spike (RESTART 0xfe), "spike fill" = its
    TEST-ONLY variant that fills the region with a pattern first (RESTART 0xfd)."""
    spike = n in ("spike", "spike fill")
    try:
        l.call(0x07, bytes([0xFD if n == "spike fill" else 0xFE if spike else 0xFF if n is None else n]))
    except IOError as e:
        raise IOError(f"{e} (a 32-bit pair, no such image, fewer than two images for the menu, or busy)")
    # The adapter answers at once and then follows the CPU; its log says how it went. The spike shows its
    # pattern for 2 s and its result for 1 s, so give it longer (the link is busy while the adapter follows it).
    time.sleep(5.0 if spike else 1.0)
    t = ""
    for _ in range(20 if spike else 10):
        try:
            t += l.call(0x06).decode(errors="replace")
            if not spike or "spike: PASS" in t or "spike: FAIL" in t or "restarted" in t or "timed out" in t:
                break
        except (IOError, TimeoutError):
            pass
        time.sleep(0.5)
    lines = [x for x in t.splitlines() if "switch" in x]
    print("\n".join(lines) if lines else "restart sent (no word back yet: see link.py log)")


def main():
    ap = argparse.ArgumentParser(description="Talk to a ROM adapter over the main-board link.")
    ap.add_argument("--port")
    ap.add_argument("cmd", choices=["hello", "list", "select", "role", "delete", "upload", "log", "restart", "menu",
                                    "arrange", "read",
                                    "reset", "bootsel"])
    ap.add_argument("args", nargs="*")
    ap.add_argument("--restart", action="store_true", help="with select: restart the Amiga into it")
    ap.add_argument("-f", "--follow", action="store_true", help="with log: keep following")
    ap.add_argument("--default", type=int, help="with arrange: this image (index from list) becomes the default")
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
            if a.restart:
                restart(l, int(a.args[0]))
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
        elif a.cmd == "restart":
            restart(l, " ".join(a.args) if a.args[0] == "spike" else int(a.args[0]))
        elif a.cmd == "menu":
            restart(l, None)
        elif a.cmd == "role":
            l.call(0x04, bytes([ROLES[a.args[0]]]))
            print(f"role {a.args[0]}: from the Amiga's next reset")
        elif a.cmd == "delete":
            l.call(0x05, bytes([int(a.args[0])]))
            print(f"deleted {a.args[0]}")
        elif a.cmd == "upload":
            cmd_upload(l, a.args)
        elif a.cmd == "read":
            if len(a.args) != 2:
                sys.exit("read: link.py read <n> <file>")
            cmd_read(l, int(a.args[0]), a.args[1])
        elif a.cmd == "arrange":
            if not a.args and a.default is None:
                sys.exit("arrange: give the order (indices from list) and/or --default <i>")
            cmd_arrange(l, [int(x) for x in a.args], a.default)
    except (IOError, TimeoutError) as e:
        sys.exit(f"link: {e}")


if __name__ == "__main__":
    main()
