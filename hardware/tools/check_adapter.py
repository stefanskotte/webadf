#!/usr/bin/env python3
"""Independent check of the routed adapter: every socket pin and RP2350 GPIO pad carries the net the
tables in gen_adapter_sch.py say, and the board outline is the size we need. Run with KiCad's Python."""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, '/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/lib/python3.9/site-packages')
import pcbnew
from gen_adapter_sch import FFC, GPIO, GPIO_PIN, SOCKET

b = pcbnew.LoadBoard(sys.argv[1])
bad = 0
def check(ref, num, want):
    global bad
    p = b.FindFootprintByReference(ref).FindPadByNumber(str(num))
    if p.GetNetname() != want:
        print('MISMATCH', ref, num, p.GetNetname(), want)
        bad += 1
for n, s in SOCKET.items():
    check('J1', n, s)
for g, s in GPIO.items():
    check('U1', GPIO_PIN[g], s)
for n, s in FFC.items():
    if n != 'MP':
        check('J2', n, s)
box = b.GetBoardEdgesBoundingBox()
print('outline %.2f x %.2f mm' % (pcbnew.ToMM(box.GetWidth()) - 0.05, pcbnew.ToMM(box.GetHeight()) - 0.05), '| layers', b.GetCopperLayerCount())
j = b.FindFootprintByReference('J1')
print('pin 1 at', [round(pcbnew.ToMM(v), 2) for v in (j.FindPadByNumber('1').GetPosition().x, j.FindPadByNumber('1').GetPosition().y)],
      'pin 22 at', [round(pcbnew.ToMM(v), 2) for v in (j.FindPadByNumber('22').GetPosition().x, j.FindPadByNumber('22').GetPosition().y)])
print('mismatches', bad)
