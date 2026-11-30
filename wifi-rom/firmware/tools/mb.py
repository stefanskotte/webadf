#!/usr/bin/env python3
"""Sends console lines to the wifirom main board's firmware (USB serial) and prints what comes back.

    mb.py "rom status" ["rom list" ...]     each line, then its output (until the board goes quiet)
    mb.py -f                                follow the console output
    mb.py --bootsel                         reboot the main board into BOOTSEL (1200-baud touch)

The firmware leaves the Wi-Fi before any reboot it is asked for -- the 1200-baud touch, "bootsel", "wf reboot" --
and logs "wifi: left the network before ..." (net_main.h); the reboot follows within about 1.5 s, 3 s at most.
"""
import glob
import os
import sys
import termios
import time


def open_port(baud=termios.B115200):
    ports = sorted(glob.glob("/dev/cu.usbmodem*"))
    if not ports:
        sys.exit("mb: no main board found (no /dev/cu.usbmodem*)")
    fd = os.open(ports[0], os.O_RDWR | os.O_NOCTTY)
    a = termios.tcgetattr(fd)
    a[0] = a[1] = a[3] = 0
    a[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
    a[4] = a[5] = baud
    a[6][termios.VMIN] = 0
    a[6][termios.VTIME] = 1
    termios.tcsetattr(fd, termios.TCSANOW, a)
    return fd


def drain(fd, quiet=0.6, limit=30.0):
    out, last, t0 = b"", time.time(), time.time()
    while time.time() - last < quiet and time.time() - t0 < limit:
        c = os.read(fd, 4096)
        if c:
            out += c
            last = time.time()
    return out.decode(errors="replace")


def main():
    args = sys.argv[1:]
    if args == ["--bootsel"]:
        fd = open_port(termios.B1200)   # the firmware leaves the Wi-Fi, then reboots into BOOTSEL
        time.sleep(3.5)                 # its bound (NET_REBOOT_GRACE_MS), so the message below is true when printed
        try:
            os.close(fd)
        except OSError:
            pass                        # the port went with the reboot
        print("main board rebooting into BOOTSEL")
        return
    # Line by line even into a pipe or a file (bench 2026-11-30: `mb.py -f > log` held its lines back).
    sys.stdout.reconfigure(line_buffering=True)
    fd = open_port()
    drain(fd, 0.2)
    if args == ["-f"]:
        while True:
            sys.stdout.write(drain(fd, 0.5, 1.0))
            sys.stdout.flush()
    for line in args:
        os.write(fd, line.encode() + b"\r")
        # (netspike and linkspeed: a long run is quiet for seconds between its lines; netspike ends with "done" or "no
        # result", linkspeed with its "from the adapter" line)
        quiet = 20.0 if "netspike" in line or "linkspeed" in line else 1.5 if "restart" in line or "menu" in line else 0.6
        sys.stdout.write(drain(fd, quiet=quiet, limit=90.0 if "netspike" in line or "linkspeed" in line else 30.0))
        sys.stdout.flush()


if __name__ == "__main__":
    main()
