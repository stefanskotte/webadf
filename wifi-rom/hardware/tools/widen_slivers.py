#!/usr/bin/env python3
"""Widens the autorouter's sliver segments to the fab minimum and refills. Usage (KiCad Python): widen_slivers.py <board>"""
import sys

sys.path.insert(0, '/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/lib/python3.9/site-packages')
import pcbnew

b = pcbnew.LoadBoard(sys.argv[1])
n = 0
for t in b.GetTracks():
    if t.GetClass() != 'PCB_VIA' and pcbnew.ToMM(t.GetWidth()) < 0.09:
        t.SetWidth(pcbnew.FromMM(0.09))
        n += 1
pcbnew.ZONE_FILLER(b).Fill(b.Zones())
b.Save(sys.argv[1])
print('widened', n)
