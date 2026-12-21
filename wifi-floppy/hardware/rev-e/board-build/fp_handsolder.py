# fp_handsolder.py: rewrites rev-e-lib:Ezurio_LWB+_453-00084 for hand soldering (operator 2026-12-21), from the
# datasheet footprint as committed in 5e9e0a79. Run with KiCad's Python from rev-e/; a second run changes nothing.
#  - LONG: connected edge pads with room on rev E run further out past the module, so an iron reaches them:
#    -X row and +Y row 0.9 mm (0.53 mm past the module), +X row 0.67 mm (rev E's board edge; 0.30 mm past).
#  - HOLE: connected pads with no room (a same-net resistor or another track at the module edge), and the six
#    centre GND pads: plated 0.4 mm holes, soldered from the back. Unconnected (NC) pads keep the datasheet's 0.76 mm.
#  - Courtyard: the datasheet footprint's own (-8..8 x -10.55..10.55) and 0.1 mm round each long pad (a rectangle, or
#    0.25 mm, would cover R30-R33, which sit at the module's edge by design: e3_parts.py).
import re, os, pcbnew
F = 'rev-e-lib.pretty/Ezurio_LWB+_453-00084.kicad_mod'
LONG = {1, 5, 6, 12, 14, 19, 20, 21, 24, 25, 26, 27, 29, 30, 41}
HOLE = {9, 11, 18, 22, 23, 28, 42, 43, 44, 45, 46, 47}
t = open(F).read()
pos = {int(n): (float(x), float(y)) for n, x, y in re.findall(r'\(pad "(\d+)" \w+ rect \(at ([-\d.]+) ([-\d.]+)\)', t)}
# datasheet positions: undo any earlier run (long pads were moved outward)
for n, (x, y) in list(pos.items()):
    if n <= 14: pos[n] = (-7.00, y)
    elif n <= 27: pos[n] = (x, 9.75)
    elif n <= 41: pos[n] = (7.00, y)
def pad(n):
    x, y = pos[n]
    if n in HOLE: return f'(pad "{n}" thru_hole rect (at {x:.2f} {y:.2f}) (size 0.76 0.76) (drill 0.4) (layers "*.Cu" "*.Mask"))', None
    if n in LONG and n <= 14: r = (-8.28, y - 0.38, -6.62, y + 0.38)
    elif n in LONG and n <= 27: r = (x - 0.38, 9.37, x + 0.38, 11.03)
    elif n in LONG: r = (6.62, y - 0.38, 8.05, y + 0.38)
    else: return f'(pad "{n}" smd rect (at {x:.2f} {y:.2f}) (size 0.76 0.76) (layers "F.Cu" "F.Paste" "F.Mask"))', None
    cx, cy, w, h = (r[0] + r[2]) / 2, (r[1] + r[3]) / 2, r[2] - r[0], r[3] - r[1]
    return f'(pad "{n}" smd rect (at {cx:.3f} {cy:.3f}) (size {w:.2f} {h:.2f}) (layers "F.Cu" "F.Paste" "F.Mask"))', r
pads, longs = [], []
for n in sorted(pos):
    s, r = pad(n); pads.append('  ' + s); r and longs.append(r)
t = re.sub(r'(  \(pad "\d+"[^\n]*\n)+', '\n'.join(pads) + '\n', t, count=1)
# courtyard
ps = pcbnew.SHAPE_POLY_SET()
def rect(a, b, c, d, g):
    o = pcbnew.SHAPE_LINE_CHAIN()
    for x, y in ((a - g, b - g), (c + g, b - g), (c + g, d + g), (a - g, d + g)): o.Append(pcbnew.FromMM(x), pcbnew.FromMM(y))
    o.SetClosed(True); ps.AddOutline(o)
rect(-8.0, -10.55, 8.0, 10.55, 0)       # the datasheet footprint's own courtyard
for r in longs: rect(*r, 0.1)
ps.Simplify()
o = ps.COutline(0); pts = ' '.join('(xy %s %s)' % (round(pcbnew.ToMM(o.CPoint(i).x), 3), round(pcbnew.ToMM(o.CPoint(i).y), 3)) for i in range(o.PointCount()))
cy = f'(fp_poly (pts {pts}) (stroke (width 0.05) (type solid)) (fill no) (layer "F.CrtYd"))'
t = re.sub(r'\(fp_(?:rect|poly) [^\n]*F\.CrtYd"\)\)', cy, t)
# silkscreen: corner marks clear of the long pads; pad-1 mark moved out past them
if '(fp_rect (start -7.75 -10.3)' in t:
    L = lambda a, b, c, d: f'  (fp_line (start {a} {b}) (end {c} {d}) (stroke (width 0.12) (type solid)) (layer "F.SilkS"))\n'
    silk = (L(-7.75, -10.3, 7.75, -10.3) + L(-7.75, -10.3, -7.75, -5.0) + L(7.75, -10.3, 7.75, -5.0)
            + L(-7.75, 9.4, -7.75, 10.5) + L(-7.75, 10.5, -6.6, 10.5) + L(7.75, 9.4, 7.75, 10.5) + L(7.75, 10.5, 6.6, 10.5)
            + '  (fp_poly (pts (xy -8.6 -5.3) (xy -8.9 -5.9) (xy -8.3 -5.9)) (stroke (width 0.1) (type solid)) (fill yes) (layer "F.SilkS"))\n')
    t = re.sub(r'  \(fp_rect \(start -7\.75 -10\.3\)[^\n]*\n  \(fp_poly [^\n]*F\.SilkS"\)\)\n', silk, t)
D = 'Datasheet v2.2 figure 19 (recommended footprint, top view).'
if D in t: t = t.replace(D, D[:-1] + ', changed for hand soldering by board-build/fp_handsolder.py (operator 2026-12-21): connected edge pads with room run out past the module; connected pads without room and the six centre GND pads are plated 0.4 mm holes, soldered from the back.')
open(F, 'w').write(t); print('pads long', len(longs), 'holes', len(HOLE), 'courtyard points', o.PointCount())
