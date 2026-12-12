# e6_silk.py: the header labels follow the swap (EXT DRV now over the inner header J5, FROM MB over the outer J1)
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from lib import *
b = Board(); n = 0
for d in b.B.GetDrawings():
    if d.GetClass() in ('PTEXT', 'PCB_TEXT') and d.GetText() in ('EXT DRV', 'FROM MB'):
        d.SetText({'EXT DRV': 'FROM MB', 'FROM MB': 'EXT DRV'}[d.GetText()]); n += 1
        print('  %s at %s' % (d.GetText(), xy(d.GetPosition())))
assert n == 2, n
# M1's reference on the keep-out end (no copper there), its MPN off the silkscreen; D1's reference clear of D5
m1 = b.fps['M1']
m1.Reference().SetPosition(P(159.0, 147.7)); m1.Reference().SetTextAngleDegrees(0)
for f in m1.GetFields():
    if f.GetName() == 'MPN': f.SetVisible(False); f.SetLayer(pcbnew.F_Fab)
b.fps['D1'].Reference().SetPosition(P(137.4, 150.4)); b.fps['D1'].Reference().SetTextAngleDegrees(0)
b.save(); print('e6 silk swapped')
