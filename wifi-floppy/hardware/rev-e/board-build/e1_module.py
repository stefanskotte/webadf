# e1_module.py: rev E step 1 on rev D's routed board.
#  - M1: the RM2 out, the Sterling-LWB+ (rev-e-lib:Ezurio_LWB+_453-00084) in, keep-out end on the east edge (x 162.4),
#    x 141.4-162.4, y 138.0-153.5, rotation -90 (pads 1-14 north row, 15-27 west column, 28-41 south row).
#  - nets per the schematic: new net /MCU/WL_32K on U1 pad 21 (GP21, GPOUT0) and M1 pad 19; BUZZER to U1 pad 20 (GP20).
#  - every track and via of the radio's nets ripped (they are re-routed by hand in e2); the RM2's RF keep-out removed.
#  - J1 (FROM MB) and J5 (EXT DRV) swap places (kavanoz 2026-12-04: the motherboard cable must not cover the other
#    header): the motherboard header goes outside, at the west edge. Their pins carry the same nets but 1, 10, 12, 33,
#    whose tracks are ripped here and re-routed in e3.
import sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from lib import *

b = Board()
B = b.B
HERE = os.path.dirname(PCB)
RADIO = ['/MCU/WL_D', '/MCU/WL_DO', '/MCU/WL_IRQ', '/MCU/WL_CS', '/MCU/WL_CLK', '/MCU/WL_ON', '/MCU/VDDBAT', 'LED_WL',
         'VBUS_SENSE', '/Support/LED_A']

# --- nets ---
n32 = pcbnew.NETINFO_ITEM(B, '/MCU/WL_32K'); B.Add(n32); b.keep.append(n32)
u1 = b.fps['U1']
for p in u1.Pads():
    if p.GetNumber() == '20': p.SetNet(b.net('BUZZER'))
    if p.GetNumber() == '21': p.SetNet(n32)

# --- rip the radio's copper (whole nets) and BUZZER's stub into pad 21 ---
n = 0
for t in list(b.items):
    if t.GetNetname() in RADIO: b.remove(t); n += 1
print('ripped', n, 'radio items')

# --- M1 ---
old = b.fps['M1']
fields = {f.GetName(): f.GetText() for f in old.GetFields()}
B.Remove(old)
fp = pcbnew.FootprintLoad(os.path.join(HERE, 'rev-e-lib.pretty'), 'Ezurio_LWB+_453-00084')
fp.SetReference('M1'); fp.SetValue('Sterling-LWB+')
for k, v in fields.items():
    if k in ('Reference', 'Value', 'Footprint'): continue
    if k == 'MPN': v = '453-00084R'
    if k == 'LCSC': continue
    fp.SetField(k, v)
fp.SetFPIDAsString('rev-e-lib:Ezurio_LWB+_453-00084')
fp.SetPosition(P(151.9, 145.75)); fp.SetOrientationDegrees(-90)
B.Add(fp); b.keep.append(fp); b.fps['M1'] = fp
NETS = {5: '/MCU/VDDBAT', 20: '/MCU/VDDBAT', 9: 'VBUS_SENSE', 11: 'LED_WL', 12: '/MCU/WL_ON', 21: '/MCU/WL_ON',
        19: '/MCU/WL_32K', 22: '/MCU/WL_DO', 23: '/MCU/WL_IRQ', 25: '/MCU/WL_D', 26: '/MCU/WL_D', 27: '/MCU/WL_CS',
        29: '/MCU/WL_CLK'}
for g in (1, 6, 14, 18, 24, 28, 30, 41, 42, 43, 44, 45, 46, 47): NETS[g] = 'GND'
for p in fp.Pads():
    k = int(p.GetNumber())
    p.SetNet(b.net(NETS[k]) if k in NETS else B.FindNet(''))
for k in (1, 15, 27, 28, 41):
    print('  M1 pad', k, xy(b.pad('M1', k).GetPosition()))

# --- the RM2's RF keep-out goes (the LWB+'s antenna is on a cable); the module's own keep-out comes with it ---
for z in list(b.zones):
    if z.GetIsRuleArea() and z.GetZoneName() == 'RM2 RF keep-out': B.Remove(z); b.zones.remove(z)

# --- copper of other nets left under the module ---
x0, y0, x1, y1 = 141.4, 138.0, 162.4, 153.5
under = []
for t in list(b.items):
    pts = [xy(t.GetPosition())] if t.GetClass() == 'PCB_VIA' else [xy(t.GetStart()), xy(t.GetEnd())]
    L = 'via' if t.GetClass() == 'PCB_VIA' else B.GetLayerName(t.GetLayer())
    if any(x0 - 0.3 < p[0] < x1 + 0.3 and y0 - 0.3 < p[1] < y1 + 0.3 for p in pts) and L in ('via', 'F.Cu'):
        under.append((t.GetNetname(), L, pts))
for u in under: print('  under M1:', u)

# --- J1 <-> J5 ---
j1, j5 = b.fps['J1'], b.fps['J5']
p1, p5 = j1.GetPosition(), j5.GetPosition()
r1, r5 = j1.GetOrientationDegrees(), j5.GetOrientationDegrees()
SWAPPIN = ('1', '10', '12', '33')
for j in (j1, j5):
    for p in j.Pads():
        if p.GetNumber() in SWAPPIN:
            c = xy(p.GetPosition()); nm = p.GetNetname(); k = 0
            for t in list(b.items):
                if t.GetNetname() != nm or nm == 'GND': continue
                pts = [xy(t.GetPosition())] if t.GetClass() == 'PCB_VIA' else [xy(t.GetStart()), xy(t.GetEnd())]
                if any(dist(q, c) < 0.05 for q in pts): b.remove(t); k += 1
            print('  %s.%s %s: %d items at the pad ripped' % (j.GetReference(), p.GetNumber(), nm, k))
j1.SetPosition(p5); j1.SetOrientationDegrees(r5); j5.SetPosition(p1); j5.SetOrientationDegrees(r1)
b.save(); print('e1 placed')
