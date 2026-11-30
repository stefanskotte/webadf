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
    link.py restart menu          restart the running Amiga into the boot menu (RESTART 0xff; the running image
                                  highlighted; chip RAM is backed up into the adapter and put back): waits for the
                                  Amiga's choice and prints the adapter's menu lines. `link.py menu` is the same.
    link.py restart banner        restart into the quick-switch banner instead (RESTART 0xfc; bench)
    link.py netspike [kb]         romnet's transport spike (RESTART 0xfb): kb KB each way (1-512, default 64) between
                                  the running Amiga and the adapter, both directions checked and timed; prints the
                                  adapter's "netspike" lines (rates, errors, late) once its "netspike  done" comes.
                                  The Amiga restarts afterwards (RAM untouched). 16-bit only.
      These need no reset line: the adapter catches the CPU in the ROM and sends it through RESET + JMP, as
      ColdReboot() does (issue #14). They work whenever the Amiga uses the ROM (Workbench, a guru, the
      insert-disk screen); a program that has turned the OS off and never calls the ROM can't be caught.
    link.py reset [ms]            hold the Amiga's /RST for ms (default 500). On a 68000 that resets the
                                  chips only, and an idle CPU (in STOP) then sleeps for good: use restart.
    link.py bootsel               reboot the main board's Pico into BOOTSEL (to load new firmware)
    link.py menu-set <file.json>  store the boot menu's config on the adapter: {"title": "wifirom", "countdown": 10,
                                  "trigger": 1, "items": [{"crc": "9a3b1c2d", "size": 524288, "name": "3.2.3",
                                  "note": "A1200", "hidden": false}, ...]}; images by crc32 (hex string or number) and
                                  size in bytes (decimal string or number), as list shows them. title <= 32 bytes,
                                  name <= 32, note <= 24 (printable Latin-1), <= 32 items; countdown 0 = off, else
                                  3..60 s; trigger: what, held while the Amiga powers on or resets, opens the menu,
                                  a bit set 0..15: 1 the right mouse button, 2 Help, 4 the left mouse button, 8 Del
                                  (0 off; or "off", "rmb", "help", "either", "lmb", "del"). An item's "key" (0-10:
                                  none, F1-F10), held at start-up, boots that image once. Missing keys: title
                                  "wifirom", countdown 10, trigger 1, note "", hidden false, key 0.
    link.py menu-get              print the stored config as that JSON (the defaults if none is stored)
    (select also takes --restart: select, then restart the Amiga into it)

Everything is safe with the Amiga running: the adapter keeps serving from SRAM throughout, and a new
image or selection is only used from the next reset. Frames: see firmware/adapter/src/link.c and
firmware/debugprobe/cdc_link.c.
"""
import argparse
import glob
import json
import os
import struct
import sys
import termios
import time
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import romslot  # noqa: E402

STATUS = {0: "ok", 1: "unknown command", 2: "bad arguments", 3: "no space", 4: "CRC mismatch",
          5: "out of order", 6: "flash write failed", 7: "busy (compacting the store, or the banner / boot menu shows: ask again later)"}
PHASES = {0: "serving", 1: "banner armed", 2: "banner showing", 3: "handing over", 4: "restarting the Amiga",
          5: "start-up check", 6: "boot menu", 7: "romnet spike"}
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


# The boot menu's config blob (firmware/adapter/src/menu_config.h), little-endian:
#   'WMN2', u16 total length, u8 countdown, u8 trigger, u8 title_len + title, u8 n,
#   n x {u32 crc32, u32 size, u8 flags (bit 0 hidden, bit 1 library, bits 4-7 the start-up key 0-10), u8 name_len + name,
#   u8 note_len + note}, u32 CRC-32 of the rest.
# 'WMN1' (older adapters' configs, older main boards) has no trigger byte; it reads as trigger 1.
MENU_MAGIC, MENU_MAGIC_V1 = b"WMN2", b"WMN1"
MENU_TITLE_MAX, MENU_NAME_MAX, MENU_NOTE_MAX, MENU_ITEMS_MAX = 32, 32, 24, 32
MENU_PIECE = 512   # MENU_SET's / MENU_GET's data per frame
MENU_TRIGGERS = {"off": 0, "rmb": 1, "help": 2, "either": 3, "lmb": 4, "del": 8}   # bits: right button, Help, left, Del
MENU_DEFAULTS = {"title": "wifirom", "countdown": 10, "trigger": 1, "items": []}


def _menu_char_ok(c):
    """Printable Latin-1 only: 0x20-0x7E and 0xA0-0xFF (the adapter's char_ok)."""
    return 0x20 <= c <= 0x7E or 0xA0 <= c <= 0xFF


def _menu_text(s, mx, what):
    try:
        b = str(s).encode("latin-1")   # the Amiga's character set
    except UnicodeEncodeError:
        raise ValueError(f"{what} {s!r}: not Latin-1") from None
    if len(b) > mx:
        raise ValueError(f"{what} {s!r}: at most {mx} bytes")
    if not all(_menu_char_ok(c) for c in b):
        raise ValueError(f"{what} {s!r}: printable characters only (0x20-0x7E, 0xA0-0xFF)")
    return bytes([len(b)]) + b


def _menu_u32(v, what, base):
    """An integer, or a string in `base` (16: the crc, as list shows it, "0x" allowed; 10: the size in bytes). Floats,
    bools and anything else are refused."""
    if isinstance(v, bool) or not isinstance(v, (int, str)):
        raise ValueError(f"{what} {v!r}: not a whole number")
    try:
        n = v if isinstance(v, int) else int(v, base)
    except ValueError:
        raise ValueError(f"{what} {v!r}: not a number ({'hex' if base == 16 else 'decimal'})") from None
    if not 0 <= n <= 0xFFFFFFFF:
        raise ValueError(f"{what} {v!r}: out of range (0..2^32-1)")
    return n


def _menu_trigger(v):
    if isinstance(v, str) and v.lower() in MENU_TRIGGERS:
        return MENU_TRIGGERS[v.lower()]
    if isinstance(v, bool) or not isinstance(v, int) or not 0 <= v <= 15:
        raise ValueError(f"trigger {v!r}: 0..15 (bits: 1 right mouse button, 2 Help, 4 left mouse button, 8 Del), "
                         f"or one of {', '.join(MENU_TRIGGERS)}")
    return v


def menu_build(cfg):
    """The blob ('WMN2') for a config dict {title, countdown, trigger, items}; ValueError if it breaks a limit."""
    cd = int(cfg.get("countdown", 10))
    if cd != 0 and not 3 <= cd <= 60:
        raise ValueError(f"countdown {cd}: 0 (off) or 3..60 seconds")
    trig = _menu_trigger(cfg.get("trigger", 1))
    items = cfg.get("items", [])
    if len(items) > MENU_ITEMS_MAX:
        raise ValueError(f"{len(items)} items: at most {MENU_ITEMS_MAX}")
    body = bytes([cd, trig]) + _menu_text(cfg.get("title", "wifirom"), MENU_TITLE_MAX, "title") + bytes([len(items)])
    for i, it in enumerate(items):
        if "crc" not in it or "size" not in it:
            raise ValueError(f"item {i}: needs crc and size")
        crc, size = _menu_u32(it["crc"], f"item {i} crc", 16), _menu_u32(it["size"], f"item {i} size", 10)
        flags = (1 if it.get("hidden") else 0) | (2 if it.get("library") else 0)   # bit 1: a ROM: library item (ignored
                                                                                      # by proto-5 adapters)
        key = it.get("key", 0)
        if isinstance(key, bool) or not isinstance(key, int) or not 0 <= key <= 10:
            raise ValueError(f"item {i} key {key!r}: 0 (none) or 1..10 (F1-F10)")
        flags |= key << 4
        body += struct.pack("<IIB", crc, size, flags)
        body += _menu_text(it.get("name", ""), MENU_NAME_MAX, f"item {i} name")
        body += _menu_text(it.get("note", ""), MENU_NOTE_MAX, f"item {i} note")
    total = 4 + 2 + len(body) + 4
    head = MENU_MAGIC + struct.pack("<H", total) + body
    return head + struct.pack("<I", zlib.crc32(head) & 0xFFFFFFFF)


def menu_parse(b):
    """The config dict from a blob ('WMN2', or 'WMN1': trigger 1), or ValueError (the adapter's menu_config_parse
    rules)."""
    v2 = b[:4] == MENU_MAGIC
    if len(b) < 13 + v2 or not (v2 or b[:4] == MENU_MAGIC_V1) or struct.unpack_from("<H", b, 4)[0] != len(b):
        raise ValueError("not a menu blob (magic or length)")
    if struct.unpack_from("<I", b, len(b) - 4)[0] != zlib.crc32(b[:-4]) & 0xFFFFFFFF:
        raise ValueError("menu blob CRC mismatch")
    pos = 6

    def take(n):
        nonlocal pos
        if pos + n > len(b) - 4:
            raise ValueError("menu blob truncated")
        pos += n
        return b[pos - n:pos]

    def text(mx, what):
        n = take(1)[0]
        t = take(n)
        if n > mx:
            raise ValueError(f"menu blob: {what} longer than {mx} bytes")
        if not all(_menu_char_ok(c) for c in t):
            raise ValueError(f"menu blob: {what} holds a non-printable byte")
        return t.decode("latin-1")

    cd = take(1)[0]
    if cd != 0 and not 3 <= cd <= 60:
        raise ValueError(f"menu blob: countdown {cd}")
    trig = take(1)[0] if v2 else 1
    if trig > 15:
        raise ValueError(f"menu blob: trigger {trig}")
    cfg = {"title": text(MENU_TITLE_MAX, "title"), "countdown": cd, "trigger": trig, "items": []}
    n = take(1)[0]
    if n > MENU_ITEMS_MAX:
        raise ValueError(f"menu blob: {n} items")
    for i in range(n):
        crc, size, flags = struct.unpack("<IIB", take(9))
        cfg["items"].append({"crc": f"{crc:08x}", "size": size, "name": text(MENU_NAME_MAX, f"item {i} name"),
                             "note": text(MENU_NOTE_MAX, f"item {i} note"), "hidden": bool(flags & 1)})
        if 1 <= flags >> 4 <= 10:
            cfg["items"][-1]["key"] = flags >> 4   # F1-F10 held at start-up: boots it once
        if flags & 2:
            cfg["items"][-1]["library"] = True   # fetched over Wi-Fi from ROM: when chosen in the menu
    if pos != len(b) - 4:
        raise ValueError("menu blob: bytes left over")
    return cfg


def cmd_menu_set(l, path):
    with open(path) as f:
        blob = menu_build(json.load(f))
    for off in range(0, len(blob), MENU_PIECE):
        l.call(0x0A, struct.pack("<HH", off, len(blob)) + blob[off:off + MENU_PIECE])
    print(f"menu config stored ({len(blob)} bytes)")


def cmd_menu_get(l):
    total, blob = None, b""
    while total is None or len(blob) < total:
        r = l.call(0x0B, struct.pack("<H", len(blob)))
        total = struct.unpack_from("<H", r)[0]
        if total and len(r) == 2:
            raise IOError("adapter: MENU_GET answered no bytes")
        blob += r[2:]
    if not total:
        print("# no menu config stored: the defaults")
        print(json.dumps(MENU_DEFAULTS, indent=2))
        return
    print(json.dumps(menu_parse(blob), indent=2, ensure_ascii=False))


def find_port():
    ports = sorted(glob.glob("/dev/cu.usbmodem*"))
    if not ports:
        sys.exit("link: no main board found (no /dev/cu.usbmodem*)")
    return ports[0]


def cmd_hello(l):
    b = l.call(0x01)
    proto, role, count, cur, sel, phase = struct.unpack_from("<BBBbbB", b)
    crc, reads, late, switches, free = struct.unpack_from("<5I", b, 6)
    fw, want, page = b[26:], None, None
    nul = fw.find(b"\0")
    tail = fw[nul + 1:] if nul >= 0 else b""
    fwb = None
    if proto >= 6 and tail:   # proto 6: the want, then one byte: the slot running (3 none), bit 2 trial, bit 3 waiting (7: bit 4 staged, 5 reverted)
        fwb, tail = tail[-1], tail[:-1]
    if proto >= 5 and tail:   # proto 5: fw NUL, want_kind, then 1: crc, size; 2: offset, limit
        if tail[0] == 1 and len(tail) == 9:
            want = struct.unpack_from("<2I", tail, 1)
        elif tail[0] == 2 and len(tail) == 6:
            page = struct.unpack_from("<IB", tail, 1)
    elif proto == 4 and len(tail) == 8:   # proto 4: fw NUL, then want_crc, want_size
        want = struct.unpack_from("<2I", tail)
    name = fw.split(b"\0")[0].decode(errors="replace")
    print(f"{name}  (link protocol {proto})")
    print(f"role {ROLE_NAMES[role]}; {count} image(s); serving {cur} (crc32 {crc:08x}); selected {sel}")
    print(f"free {free // 1024} KB (removed images' space included: an upload compacts first)")
    print(f"bus {reads} reads, {late} late; {switches} switches; phase {phase} ({PHASES.get(phase, '?')})")
    if fwb is not None:
        slot = "unpartitioned (needs swd.sh install for updates)" if fwb & 3 == 3 else "slot " + "AB"[fwb & 3]
        print(f"firmware {slot}{', ON TRIAL' if fwb & 4 else ''}{'; a new image waits in the other slot (FW_BOOT)' if fwb & 8 else ''}"
              f"{'; staged: the next power-on starts it' if fwb & 16 else ''}"
              f"{'; the image staged in the other slot reverted' if fwb & 32 else ''}")
    if want and want[1]:
        print(f"the boot menu is fetching crc32 {want[0]:08x}, {want[1]} bytes (upload it once while the menu runs)")
    if page:
        print(f"the boot menu's ROM: folder wants a page: {page[1]} entries from offset {page[0]} (LIB_PAGE)")


def cmd_list(l):
    b = l.call(0x02)
    count, sel, cur = struct.unpack_from("<Bbb", b)
    for i in range(count):
        off, size, crc, ver, rev, flags = struct.unpack_from("<3I2HB", b, 3 + 17 * i)
        what = f"Kickstart {ver}.{rev}" if flags & 1 else "ROM image"
        mark = ("*" if i == sel else " ") + (">" if i == cur else " ")
        note = "" if flags & 2 else "  [wrong size for this role]"
        if flags & 4:
            note += "  (once: gone at the next reset)"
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


RESTART_CODES = {"menu": 0xFF, "banner": 0xFC}


def restart(l, n):
    """n: image index, or "menu" (the boot menu, RESTART 0xff), "banner" (the quick-switch banner, 0xfc)."""
    menu = n == "menu"
    # Only the log written after the request says how it went: what is in it now (an earlier restart's "restarted ...")
    # is read away first.
    for _ in range(64):
        try:
            if not l.call(0x06):
                break
        except (IOError, TimeoutError):
            break
    try:
        l.call(0x07, bytes([RESTART_CODES[n] if isinstance(n, str) else n]))
    except IOError as e:
        raise IOError(f"{e} (a 32-bit pair, no such image, fewer than two images for the banner, or busy)")
    # The adapter answers at once and then follows the CPU; its log says how it went. The menu stays up until the
    # Amiga chooses (or its countdown runs out); the link answers meanwhile (LOG among others): keep asking.
    time.sleep(1.0)
    t = ""
    done = ("restarted", "now serving", "timed out", "no progress", "lost the CPU", "isn't reading")
    for _ in range(600 if menu else 10):
        try:
            t += l.call(0x06).decode(errors="replace")
            if not menu or any(d in t for d in done):
                break
        except (IOError, TimeoutError):
            pass
        time.sleep(0.5)
    lines = [x for x in t.splitlines() if "switch" in x]
    print("\n".join(lines) if lines else "restart sent (no word back yet: see link.py log)")


NETSPIKE_KB = 64


def netspike(l, kb=NETSPIKE_KB):
    """romnet's transport spike, kb KB each way: RESTART 0xfb, then the adapter's log until its "netspike  done"."""
    if not 1 <= kb <= 512:
        raise ValueError("netspike: kb is 1..512")
    for _ in range(64):   # an earlier run's lines first, so its "done" can't end this wait
        try:
            if not l.call(0x06):
                break
        except (IOError, TimeoutError):
            break
    try:
        l.call(0x07, bytes([0xFB]) + struct.pack("<H", kb))
    except IOError as e:
        raise IOError(f"{e} (a 32-bit pair, no image running, busy, or adapter firmware without the spike)")
    # The adapter answers the LOG between its measured phases (not during them: under 2 s): keep asking. Lines may come
    # split between two answers: whole lines only.
    t, lines = "", []
    for _ in range(60):
        time.sleep(0.25)
        try:
            t += l.call(0x06).decode(errors="replace")
        except (IOError, TimeoutError):
            continue
        *whole, t = t.split("\n")
        lines += [x for x in whole if x.startswith("netspike") or "trap:" in x]
        if any(x.startswith("netspike  done") for x in whole):
            break
    print("\n".join(lines) if lines else "netspike sent (no word back yet: see link.py log)")


def main():
    ap = argparse.ArgumentParser(description="Talk to a ROM adapter over the main-board link.")
    ap.add_argument("--port")
    ap.add_argument("cmd", choices=["hello", "list", "select", "role", "delete", "upload", "log", "restart", "menu", "netspike",
                                    "arrange", "read", "menu-set", "menu-get",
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
            restart(l, a.args[0] if a.args[0] in RESTART_CODES else int(a.args[0]))
        elif a.cmd == "menu":
            restart(l, "menu")
        elif a.cmd == "netspike":
            netspike(l, int(a.args[0]) if a.args else NETSPIKE_KB)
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
        elif a.cmd == "menu-set":
            if len(a.args) != 1:
                sys.exit("menu-set: link.py menu-set <file.json>")
            cmd_menu_set(l, a.args[0])
        elif a.cmd == "menu-get":
            cmd_menu_get(l)
    except ValueError as e:
        sys.exit(f"link: menu config: {e}")
    except (IOError, TimeoutError) as e:
        sys.exit(f"link: {e}")


if __name__ == "__main__":
    main()
