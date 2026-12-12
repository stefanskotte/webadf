# slide.py [net ...]: take out a short or crooked leg by sliding its neighbours, as a person would drag them. Exact, no grid.
from lib45 import *
from chains import analyse, K
from fix import bad_items, in_reg, KINK
def line_x(p, d, q, e):
    """intersection of the line through p along UV[d] with the line through q along UV[e]"""
    u, v = UV[d], UV[e]; det = u[0]*(-v[1])+v[0]*u[1]
    if abs(det) < 1e-9: return None
    rx, ry = q[0]-p[0], q[1]-p[1]
    t = (rx*(-v[1])+v[0]*ry)/det
    return (p[0]+u[0]*t, p[1]+u[1]*t)
def options(pts, k):
    """ways to lose leg k (between pts[k] and pts[k+1]); yields (first changed index, last changed index, new points for that span, label)"""
    n = len(pts)-1
    D = [dir_of(a, b) for a, b in zip(pts, pts[1:])]
    if k-1 >= 0 and k+1 <= n-1 and D[k-1] is not None and D[k+1] is not None:
        if D[k-1] % 4 != D[k+1] % 4:                      # the two neighbours meet: one corner instead of the leg
            x = line_x(pts[k-1], D[k-1], pts[k+2], D[k+1])
            if x: yield (k-1, k+2, [pts[k-1], x, pts[k+2]], 'corner')
        elif D[k-1] == D[k+1]:                               # a jog: put both neighbours on one line
            m = k+2
            while m <= n-1 and D[m] == D[k+1]: m += 1          # past any split of the same straight line
            if m <= n-1 and D[m] is not None:
                x = line_x(pts[k-1], D[k-1], pts[m+1], D[m])
                if x: yield (k-1, m+1, [pts[k-1], x, pts[m+1]], 'onto the first')
            m = k-2
            while m >= 0 and D[m] == D[k-1]: m -= 1
            if m >= 0 and D[m] is not None:
                x = line_x(pts[k+2], D[k+1], pts[m], D[m])
                if x: yield (m, k+2, [pts[m], x, pts[k+2]], 'onto the second')
    # a crooked leg kept, but straightened: its far end slides along the next leg, or its near end along the one before
    if D[k] is None:
        ang = math.degrees(math.atan2(pts[k+1][1]-pts[k][1], pts[k+1][0]-pts[k][0])); near = round(ang/45) % 8
        for d in (near, (near+1) % 8, (near-1) % 8):
            if k+1 <= n-1 and D[k+1] is not None:
                x = line_x(pts[k], d, pts[k+2], D[k+1])
                if x: yield (k, k+2, [pts[k], x, pts[k+2]], 'far end slid, dir %d' % d)
            if k-1 >= 0 and D[k-1] is not None:
                x = line_x(pts[k+1], d, pts[k-1], D[k-1])
                if x: yield (k-1, k+1, [pts[k-1], x, pts[k+1]], 'near end slid, dir %d' % d)
def forward(a, b, c):
    """b lies between a and c going the same way (no doubling back)"""
    return (b[0]-a[0])*(c[0]-b[0])+(b[1]-a[1])*(c[1]-b[1]) > -1e-9 and dist(a, b) > 1e-6 and dist(b, c) > 1e-6
def legs(pts, trk):
    """the chain as straight legs: (points, tracks of each leg)"""
    T = [pts[0]]; G = []
    for k, t in enumerate(trk):
        a, c = pts[k], pts[k+1]
        if len(T) >= 2:
            (x1, y1), (x2, y2) = T[-2], T[-1]
            if abs((x2-x1)*(c[1]-y2)-(y2-y1)*(c[0]-x2)) < 1e-7 and (x2-x1)*(c[0]-x2)+(y2-y1)*(c[1]-y2) > 0:
                T[-1] = c; G[-1].append(t); continue
        T.append(c); G.append([t])
    return T, G
def slide_chain(b, c, verbose=True, margin=0.0015):
    pts, G = legs(c['pts'], c['tracks']); L = c['layer']; net = c['net']; n = len(pts)-1
    bs, bv = bad_items(pts)
    todo = sorted(bs | set(k for v in bv for k in (v-1, v) if 0 <= k < n and dir_of(pts[k], pts[k+1]) is None))
    nbad0 = len(bs)+len(bv)
    for k in todo:
        for i, j, new, label in options(pts, k):
            new = [new[0], r4(new[1]), new[2]]
            if not (forward(new[0], new[1], new[2])): continue
            cand = tidy(pts[:i]+new+pts[j+1:])
            bs2, bv2 = bad_items(cand)
            if len(bs2)+len(bv2) >= nbad0: continue
            fld = Field(b, net, (min(p[0] for p in new)-1.5, min(p[1] for p in new)-1.5, max(p[0] for p in new)+1.5, max(p[1] for p in new)+1.5))
            da, db = dir_of(new[0], new[1]), dir_of(new[1], new[2])
            wsa = []; wsb = []; allw = []
            for g_, a_, b_ in zip(G[i:j], pts[i:j], pts[i+1:j+1]):
                for t in g_:
                    w_ = round(un(t.GetWidth()), 4); allw.append(w_)
                    if dir_of(a_, b_) == da: wsa.append(w_)
                    if dir_of(a_, b_) == db: wsb.append(w_)
            wsa = wsa or allw[:1]; wsb = wsb or allw[-1:]
            fa0 = fld.seg_free(L, new[0], new[1]); fb0 = fld.seg_free(L, new[1], new[2])
            wa = max(wsa) if fa0-max(wsa)/2 >= margin else min(wsa); wb = max(wsb) if fb0-max(wsb)/2 >= margin else min(wsb)
            fa = fa0-wa/2; fb = fb0-wb/2
            if min(fa, fb) < margin:
                if verbose: print('     %s leg %d %s: no room (%.3f, %.3f)' % (net, k, label, fa, fb))
                continue
            for g_ in G[i:j]:
                for t in g_: b.remove(t)
            b.add_track(new[:2], net, L, wa); b.add_track(new[1:], net, L, wb)
            if verbose: print('  slid %s %s leg at (%.4f,%.4f): %s -> (%.4f,%.4f), %d legs -> 2, spare %.3f/%.3f, w %s -> %s/%s' % (net, L, pts[k][0], pts[k][1], label, new[1][0], new[1][1], j-i, fa, fb, sorted(set(allw)), wa, wb))
            return True
    return False
if __name__ == '__main__':
    only = sys.argv[1:]
    b = Board()
    for rnd in range(12):
        chains, fl = analyse(b)
        todo = [c for c in chains if c['flags'] and not in_reg(c) and (not only or c['net'] in only)]
        nfix = sum(1 for c in todo if slide_chain(b, c))
        print('round', rnd, 'flags', len(fl), 'slid', nfix, flush=True)
        if not nfix: break
        b.save()
