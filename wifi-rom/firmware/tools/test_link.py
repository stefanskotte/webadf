#!/usr/bin/env python3
"""Checks link.py's parts that need no hardware: the menu blob's numbers and restart's wait for its own log.

    test_link.py
"""
import contextlib
import io
import os
import sys
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import link  # noqa: E402


class MenuKeysAndTriggers(unittest.TestCase):
    def test_trigger_bits_and_keys(self):
        for t in range(16):
            self.assertEqual(link.menu_parse(link.menu_build({"trigger": t}))["trigger"], t)
        self.assertEqual(link.menu_parse(link.menu_build({"trigger": "del"}))["trigger"], 8)
        for bad in (16, -1, True, "x"):
            self.assertRaises(ValueError, link.menu_build, {"trigger": bad})
        items = [{"crc": "1", "size": 2, "key": 3, "hidden": True}, {"crc": "2", "size": 2}]
        cfg = link.menu_parse(link.menu_build({"items": items}))
        self.assertEqual(cfg["items"][0]["key"], 3)
        self.assertTrue(cfg["items"][0]["hidden"])
        self.assertNotIn("key", cfg["items"][1])
        for bad in (11, -1, True, "3"):
            self.assertRaises(ValueError, link.menu_build, {"items": [{"crc": "1", "size": 2, "key": bad}]})


class MenuNumbers(unittest.TestCase):
    def build(self, crc, size):
        return link.menu_parse(link.menu_build({"items": [{"crc": crc, "size": size}]}))["items"][0]

    def test_crc_hex_size_decimal(self):
        it = self.build("9a3b1c2d", "524288")   # size as a decimal string: 524288, not 0x524288
        self.assertEqual((it["crc"], it["size"]), ("9a3b1c2d", 524288))
        it = self.build(0x9A3B1C2D, 262144)
        self.assertEqual((it["crc"], it["size"]), ("9a3b1c2d", 262144))
        self.assertEqual(self.build("0x9A3B1C2D", 262144)["crc"], "9a3b1c2d")

    def test_rejects_floats_bools_and_junk(self):
        for crc, size in [(1.5, 262144), (True, 262144), ("9a3b1c2d", 262144.0), ("9a3b1c2d", False),
                          ("9a3b1c2d", "0x40000"), ("9a3b1c2d", "4e5"), ("xyz", 262144), ("9a3b1c2d", -1),
                          ("1" * 9, 262144), ("9a3b1c2d", None)]:
            with self.assertRaises(ValueError, msg=f"{crc!r}, {size!r}"):
                link.menu_build({"items": [{"crc": crc, "size": size}]})


class FakeLink:
    """LOG answers from a script: what the adapter logged before the RESTART, then after it."""
    def __init__(self, before, after):
        self.before, self.after, self.calls, self.restarted = list(before), list(after), [], False

    def call(self, cmd, payload=b""):
        self.calls.append(cmd)
        if cmd == 0x07:
            self.restarted = True
            return b""
        if cmd == 0x06:
            q = self.after if self.restarted else self.before
            return q.pop(0).encode() if q else b""
        raise AssertionError(f"unexpected command {cmd:#x}")


class RestartWaits(unittest.TestCase):
    def run_restart(self, fake, n):
        out = io.StringIO()
        with mock.patch.object(link.time, "sleep"), contextlib.redirect_stdout(out):
            link.restart(fake, n)
        return out.getvalue()

    def test_old_log_text_does_not_end_the_wait(self):
        # The log still holds a "restarted" line from an earlier restart: the menu's wait must go on until its own.
        fake = FakeLink(["switch    restarted entry 0\n", "switch    now serving entry 2\n"],
                        ["switch    trap: restarting into the boot menu\n", "", "",
                         "switch    menu: cancel, restore PASS\nswitch    restarted entry 1\n"])
        out = self.run_restart(fake, "menu")
        self.assertIn("restarted entry 1", out)
        self.assertNotIn("restarted entry 0", out)
        self.assertNotIn("now serving entry 2", out)
        self.assertEqual(fake.after, [])   # it read on until its own line came

    def test_drains_before_the_request(self):
        fake = FakeLink(["old\n", "older\n"], ["switch    restarted entry 3\n"])
        self.run_restart(fake, 3)
        i = fake.calls.index(0x07)
        self.assertEqual(fake.calls[:i], [0x06, 0x06, 0x06])   # the log read until empty, then the RESTART
        self.assertEqual(fake.before, [])


if __name__ == "__main__":
    unittest.main()
