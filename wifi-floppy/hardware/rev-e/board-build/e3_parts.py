# e3_parts.py: rev E step 3, the parts round the LWB+ and the power runs that crossed the radio's lines.
#  - M1 pad 20 (VDD_VIO) on +3.3V (sch_vio.py).
#  - VSYS's back run from D1 to the ROM ports: no longer diagonal across the radio corner; up beside U5 (x 135.59) and
#    east along y 133 north of the module, then its old diagonal to (150.11, 130.12).
#  - VSYS top run D1 -> C29 -> U5 pin 3 and C29 moved 1.4 mm west and 0.1 mm down (C29 at (138.4, 138.92), clear of U5's courtyard), so the module's west
#    channel is clear; C29's GND via beside it.
#  - D5 (TVS on +5V) out of the channel to the bottom edge (136.6, 152.7), off D1's +5V by a straight run.
#  - FID3 out from under the module to (159.5, 136.4).
#  - North of the module, each part by its own pad: R32 + D4 (the Wi-Fi LED) above pad 11, R34 / R33 (VBUS sense
#    divider) above pad 9, C31 + L2 (VDDBAT, ferrite from +3.3V) above pad 5; VBUS's branch re-run to R33 on the back.
#  - R30 (470R) and R31 (10k) beside pads 22 / 23 on the module's west side (D -> D0 / D1 as on the Pico W).
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from hr import *

b = Board()
B = b.B
VD = dict(d=0.5, h=0.3)
b.pad('M1', 20).SetNet(b.net('+3.3V'))

def mv(ref, x, y, rot):
    f = b.fps[ref]; f.SetPosition(P(x, y)); f.SetOrientationDegrees(rot)

# --- rip what moves ---
for net, a, c, L in [('VSYS', (135.5872, 143.1411), (143.4729, 135.2554), 'B.Cu'), ('VSYS', (143.4729, 135.2554), (144.9791, 135.2554), 'B.Cu'),
                     ('VSYS', (144.9791, 135.2554), (150.1146, 130.1199), 'B.Cu'),
                     ('VSYS', (135.5872, 140.3628), (139.8, 136.15), 'F.Cu'), ('VSYS', (139.8, 136.6), (139.8, 138.225), 'F.Cu'),
                     ('GND', (139.8, 139.775), (139.8, 140.6), 'F.Cu'), ('GND', (140.0, 145.4), (140.0, 146.4), 'F.Cu'),
                     ('+5V', (135.6, 147.0), (137.2, 145.4), 'F.Cu'), ('+5V', (135.6, 148.75), (135.6, 147.0), 'F.Cu'), ('+5V', (135.0, 149.35), (135.6, 148.75), 'F.Cu'),
                     ('VBUS', (143.05, 138.51), (148.251, 133.309), 'B.Cu'), ('VBUS', (148.251, 133.309), (149.061, 133.309), 'B.Cu'),
                     ('GND', (150.375, 135.5), (150.375, 135.995), 'F.Cu'), ('VBUS', (141.18, 138.51), (143.05, 138.51), 'B.Cu'), ('GND', (150.375, 135.995), (150.556, 136.176), 'F.Cu'),
                     ('+3.3V', (144.8125, 135.5), (144.8125, 135.9945), 'F.Cu'), ('+3.3V', (144.8125, 135.9945), (144.631, 136.176), 'F.Cu')]:
    b.rm(net, a, c, L, tol=0.01)
for net, p in [('GND', (139.8, 140.6)), ('GND', (140.0, 146.4)), ('GND', (150.556, 136.176)), ('+3.3V', (144.631, 136.176))]:
    b.rmvia(net, p, 0.01)
for z in list(b.zones):
    if z.GetZoneName() == 'VBUS branch: VBUS sense divider R33/R34': B.Remove(z); b.zones.remove(z)

# --- moves ---
mv('C29', 138.4, 138.92, -90)
mv('D5', 136.6, 152.7, 0)
mv('FID3', 159.5, 136.4, 0)
mv('R32', 146.18, 136.6, 90); mv('D4', 146.9675, 134.9, 180)
mv('R34', 148.18, 136.6, 90); mv('R33', 149.7, 137.11, 180)
mv('C31', 152.8, 136.4, 180); mv('L2', 155.85, 136.4, 180)
mv('R30', 140.4, 146.75, 0); mv('R31', 140.4, 147.75, 0)
for r in ('C29', 'D5', 'R32', 'D4', 'R34', 'R33', 'C31', 'L2', 'R30', 'R31'):
    print('  %s' % r, [(p.GetNumber(), p.GetNetname(), xy(p.GetPosition())) for p in b.fps[r].Pads()])

# --- VSYS ---
T(b, 'VSYS', 'B.Cu', [(135.5872, 143.1411), (135.5872, 133.7), (136.2872, 133.0), (147.2345, 133.0), (150.1146, 130.1199)], w=0.5)
T(b, 'VSYS', 'F.Cu', [(135.5872, 140.3628), (138.4, 137.55), (139.8, 136.15)], w=0.5)
T(b, 'VSYS', 'F.Cu', [(138.4, 137.55), (138.4, 138.145)], w=0.5)
T(b, 'GND', 'F.Cu', [(138.4, 139.695), (138.4, 140.5)], w=0.2); V(b, 'GND', (138.4, 140.5), **VD)
# --- D5 ---
T(b, '+5V', 'F.Cu', [(135.0, 149.35), (135.6, 149.95), (135.6, 152.3), (135.2, 152.7)], w=0.5)
# --- north strip ---
T(b, 'LED_WL', 'F.Cu', [(146.18, 138.75), (146.18, 137.11)])
T(b, '/Support/LED_A', 'F.Cu', [(146.18, 136.09), (146.18, 134.9)])
T(b, 'VBUS_SENSE', 'F.Cu', [(148.18, 138.75), (148.18, 137.11), (149.19, 137.11)])
T(b, 'GND', 'F.Cu', [(148.18, 136.09), (148.18, 134.5)], w=0.2)
b.rm('VBUS', (159.652, 122.718), (149.061, 133.309), 'B.Cu', tol=0.01)
T(b, 'VBUS', 'B.Cu', [(159.652, 122.718), (149.9, 132.47), (149.9, 135.42), (150.9, 136.42)], w=0.25); V(b, 'VBUS', (150.9, 136.42), **VD)
T(b, 'VBUS', 'F.Cu', [(150.9, 136.42), (150.21, 137.11)], w=0.25)
T(b, 'GND', 'F.Cu', [(152.025, 136.4), (152.025, 135.825), (151.7, 135.5)], w=0.2); V(b, 'GND', (151.7, 135.5), **VD)
T(b, '/MCU/VDDBAT', 'F.Cu', [(155.0625, 136.4), (153.575, 136.4)], w=0.2)
T(b, '/MCU/VDDBAT', 'F.Cu', [(153.575, 136.4), (153.575, 136.755), (152.18, 138.15), (152.18, 138.75)], w=0.2)
T(b, '+3.3V', 'F.Cu', [(156.6375, 136.4), (157.55, 136.4)], w=0.2); V(b, '+3.3V', (157.55, 136.4), **VD)

# --- the VBUS branch's rule area, redrawn round its new copper (rev D's rule_areas, this branch only) ---
ps = pcbnew.SHAPE_POLY_SET()
for t in b.tracks('VBUS'):
    if un(t.GetWidth()) > 0.26: continue
    a, c = xy(t.GetStart()), xy(t.GetEnd())
    if not (140.5 <= min(a[0], c[0]) and max(a[0], c[0]) <= 160.2 and 114.85 <= min(a[1], c[1]) and max(a[1], c[1]) <= 139.0): continue
    for L in ('F.Cu', 'B.Cu'):
        if t.GetLayer() == LAY[L]: t.TransformShapeToPolygon(ps, LAY[L], mm(0.2), mm(0.005), pcbnew.ERROR_OUTSIDE)
ps.Simplify()
z = pcbnew.ZONE(B); z.SetIsRuleArea(True)
for f in (z.SetDoNotAllowTracks, z.SetDoNotAllowVias, z.SetDoNotAllowPads, z.SetDoNotAllowZoneFills, z.SetDoNotAllowFootprints): f(False)
ls = pcbnew.LSET(); ls.AddLayer(pcbnew.F_Cu); ls.AddLayer(pcbnew.B_Cu); z.SetLayerSet(ls)
z.SetZoneName('VBUS branch: VBUS sense divider R33/R34'); o = z.Outline(); o.RemoveAllContours()
for k in range(ps.OutlineCount()): o.AddOutline(ps.COutline(k))
B.Add(z); b.keep.append(z); b.keep.append(ps)
print('  rule area VBUS branch', ps.OutlineCount(), 'outlines')
b.save(); print('e3 parts placed')
