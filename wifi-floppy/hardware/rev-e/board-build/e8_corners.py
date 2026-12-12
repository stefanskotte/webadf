# e8_corners.py [board.kicad_pcb]: the pcb-routing standard's compact-90 and staircase rules on rev E (operator 2026-12-12).
# A compact 90 is two 45-degree turns the same way less than 0.5 mm apart; a staircase is 3+ bends with runs under 1 mm.
#  A. nine runs re-drawn by hand (REDRAW), with two neighbours moved out of the way: R28 0.1 mm east, +5V's via by U7.
#  B. every compact 90 left gets its chamfer lengthened to 0.502 mm, its outer legs kept on their own lines.
# Existing tracks are re-used (same UUIDs), so nothing in the file is random. Run twice: the second run changes nothing.
import sys, os, math, pcbnew
HERE = os.path.dirname(os.path.abspath(__file__))
sys.dont_write_bytecode = True
import trackgeom as TG
PCB = sys.argv[1] if len(sys.argv) > 1 else os.environ['PCB']
F, B = 'F.Cu', 'B.Cu'
b = pcbnew.LoadBoard(PCB)
V = lambda p: pcbnew.VECTOR2I(round(p[0] * 1e6), round(p[1] * 1e6))
XY = lambda v: (v.x / 1e6, v.y / 1e6)
near = lambda p, q, tol=0.012: math.dist(p, q) < tol

# net, layer, the run's old points (each consecutive pair is one track), its new points
REDRAW = [
    # CC1: the chamfer clears R28's pad once R28 is 0.1 mm east; CC2 and GND follow R28
    ('/Support/CC1', F, [(160.79, 112.4), (159.61, 112.4), (159.42, 112.21), (159.42, 111.0425)],
                        [(160.79, 112.4), (159.776, 112.4), (159.42, 112.044), (159.42, 111.0425)]),
    ('/Support/CC2', F, [(160.0, 112.91), (159.48, 113.43), (157.02, 113.43)], [(160.1, 112.91), (159.58, 113.43), (157.02, 113.43)]),
    ('GND', F, [(160.0, 111.89), (160.5, 111.39)], [(160.1, 111.79), (160.5, 111.39)]),
    # USB D- over the D+ pin: both diagonals end in their own pads
    ('/Support/USB_DM', F, [(157.75, 108.559), (157.458, 108.267), (157.102, 108.267), (156.75, 108.619)],
                           [(157.75, 108.53), (157.501, 108.281), (156.999, 108.281), (156.75, 108.53)]),
    # DRV_EN_N past U7: +5V via 0.03 mm up and right, then the run 0.09 mm higher
    ('+5V', F, [(90.85, 124.51), (91.9, 125.56), (91.9, 133.06)], [(90.87, 124.49), (91.9, 125.52), (91.9, 133.06)]),
    ('+5V', B, [(90.1, 122.51), (90.1, 123.76), (90.85, 124.51)], [(90.1, 122.51), (90.1, 123.72), (90.87, 124.49)]),
    ('DRV_EN_N', F, [(88.38, 123.743), (89.6, 124.963), (90.65, 124.963), (90.9, 125.213), (90.9, 128.162), (89.6, 129.4625)],
                    [(88.38, 123.743), (89.507, 124.87), (90.56, 124.87), (90.915, 125.225), (90.915, 128.1475), (89.6, 129.4625)]),
    # DRV_GATE between C32 and Q9: DRV_SEL_B leaves Q9 lower, so DRV_GATE's run is over 1 mm and no staircase
    ('DRV_SEL_B', F, [(89.46, 136.1525), (94.3, 131.3125), (95.3, 131.3125)], [(89.46, 136.5525), (94.7, 131.3125), (95.3, 131.3125)]),
    ('DRV_GATE', F, [(90.9, 130.4625), (90.9, 134.0125), (89.71, 135.2025), (88.96, 135.2025), (88.75, 135.4125), (88.75, 137.7875), (88.51, 138.0275)],
                    [(90.9, 130.4625), (90.9, 134.4), (90.11, 135.19), (89.085, 135.19), (88.73, 135.545), (88.73, 137.8075), (88.51, 138.0275)]),
    # MTR_B and the buzzer: one diagonal for the zig-zag
    ('MTR_B', F, [(114.611, 123.44), (114.611, 124.71), (114.761, 124.86), (115.308, 124.86), (116.593, 126.145), (119.8, 126.145)],
                 [(114.611, 123.44), (114.611, 124.511), (116.245, 126.145), (119.8, 126.145)]),
    ('Net-(BZ1-+)', F, [(122.05, 113.95), (117.796, 113.95), (116.3, 115.446), (115.8, 115.446), (115.55, 115.696), (115.55, 116.45)],
                       [(122.05, 113.95), (118.05, 113.95), (115.55, 116.45)]),
    # U1 pins: the diagonal ends in the pin's own pad
    ('SEL0', F, [(138.705, 116.445), (143.445, 116.445), (143.6, 116.6), (143.6, 117.05)],
                [(138.705, 116.445), (143.39, 116.445), (143.6, 116.655), (143.6, 117.05)]),
    ('SWCLK_A_MCU', F, [(160.37, 127.56), (150.6, 127.56), (150.4, 127.36), (150.4, 126.95)],
                       [(160.37, 127.56), (150.615, 127.56), (150.4, 127.345), (150.4, 126.95)]),
    # SWCLK: 0.06 mm east inside pin 33's pad clears DVDD's via, so the run goes straight up
    ('SWCLK', F, [(148.0, 126.95), (148.0, 125.6), (148.36, 125.24), (148.36, 124.6), (148.005, 124.25), (144.25, 124.25)],
                 [(148.0, 126.95), (148.06, 126.89), (148.06, 124.61), (147.7, 124.25), (144.25, 124.25)]),
]
VIAS = [('+5V', (90.85, 124.51), (90.87, 124.49))]
PARTS = [('R28', (160.0, 112.4), (160.1, 112.4))]

def tracks(net, L): return [t for t in b.GetTracks() if t.GetClass() == 'PCB_TRACK' and t.GetNetname() == net and t.GetLayerName() == L]

def put(t, p, q):
    if (t.GetStart(), t.GetEnd()) == (V(p), V(q)): return 0
    t.SetStart(V(p)); t.SetEnd(V(q)); return 1

changed = 0
def redraw(net, L, old, new):
    global changed
    def collect(pts, tol):
        """the tracks that make up the polyline pts, each leg one track or several in line; None if it is not there"""
        legs = []
        for p, q in zip(pts, pts[1:]):
            on = lambda x: abs((q[0]-p[0])*(x[1]-p[1]) - (q[1]-p[1])*(x[0]-p[0])) / math.dist(p, q) < tol and -tol <= ((x[0]-p[0])*(q[0]-p[0]) + (x[1]-p[1])*(q[1]-p[1])) / math.dist(p, q) <= math.dist(p, q) + tol
            S = [t for t in tracks(net, L) if on(XY(t.GetStart())) and on(XY(t.GetEnd()))]
            if not S or abs(sum(t.GetLength() for t in S) / 1e6 - math.dist(p, q)) > 2.5 * tol: return None
            legs += S
        return legs
    if collect(new, 0.0005) or len(new) > 2 and collect(new[1:], 0.0005): return      # done already (B may have moved its first point)
    S = collect(old, 0.015)
    if not S: sys.exit('%s: old run not found, board not saved' % net)
    w = {t.GetWidth() for t in S}; assert len(w) == 1, (net, w)
    assert len(S) >= len(new) - 1, (net, len(S))
    for t, p, q in zip(S, new, new[1:]): put(t, p, q)
    for t in S[len(new) - 1:]: b.Delete(t)
    changed += 1
    print('  redrawn %-16s %d -> %d tracks' % (net, len(S), len(new) - 1))

for net, L, old, new in REDRAW: redraw(net, L, old, new)
for net, p, q in VIAS:
    for t in b.GetTracks():
        if t.GetClass() == 'PCB_VIA' and t.GetNetname() == net and near(XY(t.GetPosition()), p): t.SetPosition(V(q)); changed += 1; print('  via', net, p, '->', q)
for ref, p, q in PARTS:
    f = b.FindFootprintByReference(ref)
    if near(XY(f.GetPosition()), p): f.SetPosition(V(q)); changed += 1; print('  part', ref, p, '->', q)
    else: assert near(XY(f.GetPosition()), q, 0.001), ref

# B. lengthen the remaining chamfers
pads = [p for f in b.GetFootprints() for p in f.Pads()]
# in order of place, not of the file: KiCad saves new tracks by their random UUIDs, and the order decides which way a chain is walked
items = sorted((t for t in b.GetTracks() if t.GetClass() == 'PCB_TRACK'),
               key=lambda t: (t.GetNetname(), t.GetLayerName(), *sorted([XY(t.GetStart()), XY(t.GetEnd())])))
def inpad(t, q): return any(p.IsOnLayer(t.GetLayer()) and p.GetNetname() == t.GetNetname() and p.HitTest(q) for p in pads)
tr = [dict(start=XY(t.GetStart()), end=XY(t.GetEnd()), width=t.GetWidth() / 1e6, net=t.GetNetname(), layer=t.GetLayerName(),
           start_in_pad=inpad(t, t.GetStart()), end_in_pad=inpad(t, t.GetEnd())) for t in items]
vi = [dict(pos=XY(v.GetPosition()), net=v.GetNetname(), d=v.GetWidth(pcbnew.F_Cu) / 1e6) for v in b.GetTracks() if v.GetClass() == 'PCB_VIA']
LEG, left = 0.502, []
for c in TG.build_chains(tr, vi)[0]:
    segs = c['segs']; n = len(segs)
    pt = [tr[i]['start'] if f else tr[i]['end'] for i, f in segs]; i, f = segs[-1]; pt.append(tr[i]['end'] if f else tr[i]['start'])
    vec = lambda k: (pt[k + 1][0] - pt[k][0], pt[k + 1][1] - pt[k][1])
    turn = lambda k: TG.signed_turn(vec(k - 1), vec(k)) if 0 < k < n else 0.0
    moved = set()
    for k in range(1, n - 1):
        s, t = turn(k), turn(k + 1); L = math.dist(pt[k], pt[k + 1])
        if abs(abs(s) - 45) > 1 or abs(abs(t) - 45) > 1 or s * t < 0 or L >= 0.5: continue
        u, w = vec(k - 1), vec(k + 1); lu, lw = math.hypot(*u), math.hypot(*w); g = (LEG - L) / math.sqrt(2)
        if lu - g < (0.5 if abs(turn(k - 1)) > 0.5 else 0.02) or lw - g < (0.5 if abs(turn(k + 2)) > 0.5 else 0.02):
            left.append((c['net'], c['layer'], pt[k])); continue
        pt[k] = (pt[k][0] - u[0] / lu * g, pt[k][1] - u[1] / lu * g); pt[k + 1] = (pt[k + 1][0] + w[0] / lw * g, pt[k + 1][1] + w[1] / lw * g)
        moved |= {k - 1, k, k + 1}; changed += 1
        print('  chamfer %-16s %s (%.2f, %.2f) %.3f -> %.3f' % (c['net'], c['layer'], *pt[k], L, LEG))
    for k in moved:
        i, f = segs[k]; put(items[i], *((pt[k], pt[k + 1]) if f else (pt[k + 1], pt[k])))
if left: sys.exit('compact 90s with no room, board not saved: %s' % left)
if changed:
    pro = os.path.splitext(PCB)[0] + '.kicad_pro'; keep = open(pro, 'rb').read()     # SaveBoard rewrites the project file
    pcbnew.ZONE_FILLER(b).Fill(b.Zones()); pcbnew.SaveBoard(PCB, b); open(pro, 'wb').write(keep)
print('e8 corners: %d changes' % changed)
