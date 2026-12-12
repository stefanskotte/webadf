# e1b_clean.py: the RM2's old GND fan-out stubs and vias under the LWB+, and the stubs/vias of R33, R34, D4 (moved in e2)
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from lib import *
b = Board(); n = 0
x0, y0, x1, y1 = 140.9, 137.5, 162.4, 153.9
for t in list(b.items):
    if t.GetNetname() not in ('GND', 'VBUS'): continue
    pts = [xy(t.GetPosition())] if t.GetClass() == 'PCB_VIA' else [xy(t.GetStart()), xy(t.GetEnd())]
    L = 'via' if t.GetClass() == 'PCB_VIA' else b.B.GetLayerName(t.GetLayer())
    if L in ('via', 'F.Cu') and all(x0 < p[0] < x1 and y0 < p[1] < y1 for p in pts): b.remove(t); n += 1
b.save(); print('cleaned', n)
