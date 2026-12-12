# rt2.py: Router paths that start on a pad centre (so the grid is the pad's) and end on one exactly, every leg on 45 deg.
from rt import *
def dirk(a, c):
    return dir_of(a, c, 0.5)
def fix_end(b, net, L, pts, w):
    """pts[-1] is an exact target off the grid; re-draw the last legs with route45 so they land on it on 45 deg"""
    if len(pts) < 2 or dirk(pts[-2], pts[-1]) is not None and check_pts(pts[-3:] if len(pts) >= 3 else pts): return pts
    dst = pts[-1]
    for k in range(2, min(7, len(pts)) + 1):
        a = pts[-k]
        d_in = dirk(pts[-k - 1], a) if len(pts) > k else None
        xs = [p[0] for p in pts[-k:]]; ys = [p[1] for p in pts[-k:]]
        fld = Field(b, net, (min(xs) - 1.2, min(ys) - 1.2, max(xs) + 1.2, max(ys) + 1.2)); fld.R = 0.6
        runs = route45(fld, L, a, dst, w, d_in=d_in, pre=0.3, g=0.025, minrun=0.26, first=0.05, maxn=200000)
        if not runs: continue
        for R2, pre, post in exact(a, dst, runs, 0.025, minrun=0.26, first=0.05):
            seg = tidy([r4(p) for p in runs_pts(a, R2)])
            if dist(seg[-1], dst) > 1e-3: continue
            seg[-1] = dst
            full = tidy([r4(p) for p in pts[:-k]] + seg)
            if not check_pts(full): continue
            if fld.path_free(L, seg) - w / 2 < 0.003: continue
            return full
    print('    fix_end failed', net, L, pts[-3:])
    return pts
def connect2(b, net, a, z, win=WIN, w=0.15, via_cost=1.5, g=0.05, layers=('F.Cu', 'B.Cu'), start_free=0.35, maxn=1500000):
    A = pc(b, *a) if len(a) == 2 else a[:2]
    r = Router(b, win, net, w=w, g=g, origin=A)
    pa = b.pad(*a) if len(a) == 2 else None
    src = [(A[0], A[1], L) for L in (['F.Cu', 'B.Cu'] if pa is not None and tht(pa) else ['F.Cu'])] if len(a) == 2 else [a]
    if len(z) == 2:
        pz = b.pad(*z); dst = r.pad_cells(pz, 'F.Cu', inset=w / 2) + (r.pad_cells(pz, 'B.Cu', inset=w / 2) if tht(pz) else []); Z = pc(b, *z)
    else: dst = [z]; Z = z[:2]
    res = r.route(src, dst, layers=layers, via_cost=via_cost, start_free=start_free, maxn=maxn)
    if not res: print('  FAIL', net, a, z, flush=True); return None
    L, pts = res[-1]
    if dist(pts[-1], Z) > 1e-4: pts.append(Z)
    res[-1] = (L, fix_end(b, net, L, pts, w))
    for L, pts in res:
        if L != 'via' and not check_pts(pts): print('    not 45:', net, L, pts)
    r.apply(res, w)
    print('  %s %s->%s: %.2f mm, %d vias' % (net, a, z, plen(res), nvias(res)), flush=True)
    return res
def pvia(b, ref, num, w=0.2):
    """plane via: a straight or 45 deg stub from the pad centre to the nearest legal via"""
    p = b.pad(ref, num); c = xy(p.GetPosition()); net = p.GetNetname()
    fld = Field(b, net, (c[0] - 2, c[1] - 2, c[0] + 2, c[1] + 2), vd=0.45, vh=0.2); fld.R = 0.6
    best = None
    for d in range(8):
        u = UV[d]
        for k in range(8, 40):
            q = (r4((c[0] + u[0] * k * 0.05, c[1] + u[1] * k * 0.05)))
            if q[0] < 88.25: break
            if fld.via_free(q) - 0.225 < 0.003: continue
            if fld.path_free('F.Cu', [c, q]) - w / 2 < 0.003: break
            if best is None or k * 0.05 < best[0]: best = (k * 0.05, q)
            break
    if not best: print('  no via for', ref, num); return None
    b.add_track([c, best[1]], net, 'F.Cu', w); b.add_via(best[1][0], best[1][1], net)
    print('  %s.%s %s via %s (%.2f mm)' % (ref, num, net, best[1], best[0]), flush=True)
    return best[1]
