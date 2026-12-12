# rt.py: routing helpers on lib.Router for the new parts.
import sys
from man import *
WIN = (87.9, 100.0, 140.0, 154.0)
def pc(b, ref, num): return b.pxy(ref, num)
def tht(p): return p.GetAttribute() == pcbnew.PAD_ATTRIB_PTH
def ends(b, ref, num, r):
    p = b.pad(ref, num)
    Ls = ['F.Cu', 'B.Cu'] if tht(p) else ['F.Cu']
    out = []
    for L in Ls: out += r.pad_cells(p, L)
    return out
def connect(b, net, a, z, win=WIN, w=0.15, via_cost=1.5, g=0.05, layers=("F.Cu", "B.Cu"), start_free=0.3, lcost=None, apply=True, kw_maxn=800000):
    """a, z: (ref, num) or (x, y, layer). Routes a -> z."""
    r = Router(b, win, net, w=w, g=g, origin=(pc(b, *a) if len(a) == 2 else a[:2]))
    src = ends(b, a[0], a[1], r) if len(a) == 2 else [a]
    if len(z) == 2:
        dst = ends(b, z[0], z[1], r); c = pc(b, *z)
    else: dst = [z]; c = z[:2]
    res = r.route(src, dst, layers=layers, via_cost=via_cost, start_free=start_free, lcost=lcost, maxn=kw_maxn)
    if not res: print('  FAIL', net, a, z); return None
    # snap ends onto pad centres
    L0, p0 = res[0]; p0[0] = pc(b, *a) if len(a) == 2 else a[:2]
    L1, p1 = res[-1]
    if p1[-1] != c: p1.append(c)
    if apply: r.apply(res, w)
    print('  %s %s->%s: %.2f mm, %d vias' % (net, a, z, plen(res), nvias(res)))
    return res
def plane_via(b, ref, num, win=None):
    """a short stub from an SMD pad to a via into the inner plane of its net"""
    p = b.pad(ref, num); c = xy(p.GetPosition()); net = p.GetNetname()
    win = win or (max(87.9, c[0] - 2.5), c[1] - 2.5, c[0] + 2.5, c[1] + 2.5)
    r = Router(b, win, net, w=0.2, g=0.05, origin=c)
    src = r.pad_cells(p, 'F.Cu')
    res = r.route(src, lambda i, j, L, st: L == 'B.Cu', layers=('F.Cu', 'B.Cu'), via_cost=0.3, start_free=0.3, maxn=400000)
    if not res: print('  FAIL via', ref, num); return None
    res = [x for x in res if not (x[0] == 'B.Cu')]
    res[0][1][0] = c
    r.apply(res, 0.2)
    print('  %s.%s %s: via at %s, %.2f mm' % (ref, num, net, [x[1] for x in res if x[0] == 'via'], plen(res)))
    return res
