# fix.py [only-net ...]: re-draw the flagged part of each chain as an exact 45-degree path between fixed points
from lib45 import *
from chains import analyse, K
import reg_pattern as RP
REGTOP = [RP.abs_(p) for p in RP.CLEAR_TOP]
KINK = 0.25
def turns(pts):
    ds = [dir_of(a, b) for a, b in zip(pts, pts[1:])]
    return ds
def bad_items(pts):
    """indices of bad segments and bad interior vertices, check45's way"""
    n = len(pts)-1; ds = turns(pts); L = [dist(a, b) for a, b in zip(pts, pts[1:])]
    def ang(a, b): return math.degrees(math.atan2(b[1]-a[1], b[0]-a[0]))
    A = [ang(a, b) for a, b in zip(pts, pts[1:])]
    T = [None]+[((A[k]-A[k-1]+180) % 360)-180 for k in range(1, n)]+[None]     # signed turn at vertex k
    bs = set(k for k in range(n) if ds[k] is None); bv = set()
    for k in range(1, n):
        a = abs(T[k])
        if not (a < 0.05 or abs(a-45) < 0.05 or abs(a-90) < 0.05): bv.add(k)
    def bend(k): return T[k] is not None and abs(T[k]) > 0.05
    def short_bent(k): return L[k] < KINK and bend(k) and bend(k+1)
    for k in range(n):
        if short_bent(k):
            mitre = abs(abs(T[k])-45) < 0.05 and abs(abs(T[k+1])-45) < 0.05 and (T[k] > 0) == (T[k+1] > 0) and not any(short_bent(j) for j in (k-1, k+1) if 0 <= j < n)
            if not mitre: bs.add(k)
    return bs, bv
def others_at(b, layer, net, pt, mine):
    """directions (leaving pt) of the net's other tracks ending at pt on this layer"""
    out = []
    for t in b.tracks(net, layer):
        if any(t is m for m in mine): continue
        a, c = xy(t.GetStart()), xy(t.GetEnd())
        if dist(a, pt) < 0.003: out.append(math.degrees(math.atan2(c[1]-a[1], c[0]-a[0])))
        elif dist(c, pt) < 0.003: out.append(math.degrees(math.atan2(a[1]-c[1], a[0]-c[0])))
    return out
def forbid(leaving_angles, isvia):
    """directions my track may not LEAVE the point in"""
    f = set()
    for a in leaving_angles:
        for d in range(8):
            df = abs((d*45-a+180) % 360-180)      # angle between the two tracks leaving the point
            if df < 44: f.add(d)                    # doubling back along it, or an acid trap
            elif len(leaving_angles) == 1 and not isvia and df < 89: f.add(d)   # a joint of two: the turn would be 135
    return f
LOG = []
def fix_chain(b, c, verbose=True, widen=0, g=0.05, margin=0.02, whole=False, endslide=True, cluster=0):
    pts = c['pts']; n = len(pts)-1; trk = c['tracks']; L = c['layer']; net = c['net']
    # a joint of exactly two at an end (not a via): the other chain's last leg counts as this path's neighbour
    ext = [None, None]
    for e, k in ((0, 0), (1, n)):
        oth = b.adj[(L, net, K(pts[k]))]
        oth = [t for t in oth if not any(t is m for m in trk)]
        if len(oth) == 1 and K(pts[k]) not in b.viasat:
            t = oth[0]; far = xy(t.GetEnd()) if dist(xy(t.GetStart()), pts[k]) < 0.003 else xy(t.GetStart())
            ext[e] = far
    epts = ([ext[0]] if ext[0] else [])+pts+([ext[1]] if ext[1] else [])
    off = 1 if ext[0] else 0
    bs_, bv_ = bad_items(epts)
    bs = set(k-off for k in bs_ if 0 <= k-off < n); bv = set(k-off for k in bv_ if 0 < k-off < n)
    endflag = [False, False]
    # the end joint itself, or a short leg next to it: mine to fix only if the other leg is straight on a 45 multiple
    if ext[0] and dir_of(ext[0], pts[0]) is not None and (off in bv_ or (0 in bs)): endflag[0] = True
    if ext[1] and dir_of(pts[n], ext[1]) is not None and ((n+off) in bv_ or (n-1 in bs)): endflag[1] = True
    if ext[0] and dir_of(ext[0], pts[0]) is not None and dir_of(pts[0], pts[1]) is not None and off in bv_ and dist(ext[0], pts[0]) < 0.25: endflag[0] = False
    if not bs and not bv and not any(endflag): return 'clean'
    iv = sorted([(k, k+1) for k in bs]+[(k-1, k+1) for k in bv]+([(0, 1)] if endflag[0] else [])+([(n-1, n)] if endflag[1] else []))
    cl_ = []
    for a_, b_ in iv:                  # one cluster of trouble at a time
        if cl_ and a_ <= cl_[-1][1]+1: cl_[-1][1] = max(cl_[-1][1], b_)
        else: cl_.append([a_, b_])
    if whole: cl_ = [[iv[0][0], max(x[1] for x in iv)]]
    if cluster >= len(cl_): return 'nomore'
    lo, hi = cl_[cluster]
    if any(dir_of(pts[k], pts[k+1]) is not None and dist(pts[k], pts[k+1]) < KINK for k in bs): widen += 1      # a kink goes with its neighbours
    lo = max(0, lo-widen); hi = min(n, hi+widen)
    if whole: lo, hi = 0, n
    # do not leave a short leg next to the cut
    while lo > 0 and (dist(pts[lo-1], pts[lo]) < 0.35 or dir_of(pts[lo-1], pts[lo]) is None): lo -= 1
    while hi < n and (dist(pts[hi], pts[hi+1]) < 0.35 or dir_of(pts[hi], pts[hi+1]) is None): hi += 1
    src, dst = pts[lo], pts[hi]
    d_in = dir_of(pts[lo-1], pts[lo]) if lo > 0 else (dir_of(ext[0], pts[0]) if ext[0] else None)
    d_out = dir_of(pts[hi], pts[hi+1]) if hi < n else (dir_of(pts[n], ext[1]) if ext[1] else None)
    pre = dist(pts[lo-1], pts[lo]) if lo > 0 else (dist(ext[0], pts[0]) if ext[0] else 9)
    post = dist(pts[hi], pts[hi+1]) if hi < n else (dist(pts[n], ext[1]) if ext[1] else 9)
    sf = forbid(others_at(b, L, net, src, trk), K(src) in b.viasat) if lo == 0 else ()
    ef_leave = forbid(others_at(b, L, net, dst, trk), K(dst) in b.viasat) if hi == n else ()
    ef = set((d+4) % 8 for d in ef_leave)      # arriving in direction d = leaving in d+4
    old = trk[lo:hi]; ws = [round(un(t.GetWidth()), 4) for t in old]
    xs = [p[0] for p in pts[lo:hi+1]]; ys = [p[1] for p in pts[lo:hi+1]]; m = 1.6+0.4*widen
    win = (min(xs)-m, min(ys)-m, max(xs)+m, max(ys)+m)
    fld = Field(b, net, win)
    pre_adj = (d_in, min(0.25, pre-0.35)) if lo > 0 and d_in is not None and pre > 0.4 else None
    post_adj = (d_out, min(0.25, post-0.35)) if hi < n and d_out is not None and post > 0.4 else None
    oldlen = sum(dist(a, b_) for a, b_ in zip(pts[lo:hi+1], pts[lo+1:hi+1]))
    for w in sorted(set(ws), reverse=True):
        for mg in (margin, 0.008):
            grid = fld.grid(L, src, g)
            for attempt in range(6):
                runs = route45(fld, L, src, dst, w, d_in=d_in, d_out=d_out, pre=pre, g=g, margin=mg, start_forbid=sf, end_forbid=ef, grid=grid,
                               end_min=min(0.3, post) if d_out is not None else None, turn45=0.08+0.1*attempt, turn90=0.25+0.2*attempt, first=0.1 if attempt < 3 else 0.3)
                if not runs: break
                for R2, dpre, dpost in exact(src, dst, runs, g, pre_adj=pre_adj, post_adj=post_adj):
                    s2 = (src[0]+UV[d_in][0]*dpre, src[1]+UV[d_in][1]*dpre) if dpre else src
                    e2 = (dst[0]-UV[d_out][0]*dpost, dst[1]-UV[d_out][1]*dpost) if dpost else dst
                    np_ = runs_pts(s2, R2); np_[-1] = e2
                    np_ = [r4(p) if 0 < i < len(np_)-1 else p for i, p in enumerate(np_)]
                    np_[0] = r4(np_[0]); np_[-1] = r4(np_[-1])
                    full = ([pts[lo-1]] if lo > 0 else [ext[0]] if ext[0] and d_in is not None else [])+np_+([pts[hi+1]] if hi < n else [ext[1]] if ext[1] and d_out is not None else [])
                    if not check_pts(tidy(full)): continue
                    bs2, bv2 = bad_items(pts[:max(lo-1, 0)]+full+pts[hi+2:])
                    if bs2 or bv2: continue
                    newlen = sum(dist(a, b_) for a, b_ in zip(np_, np_[1:]))
                    if newlen > oldlen+max(0.6, 0.25*oldlen): continue
                    if fld.path_free(L, np_) < w/2+0.004: continue
                    # apply
                    for t in old: b.remove(t)
                    if dpre: (trk[lo-1].SetEnd if dist(xy(trk[lo-1].GetEnd()), src) < 0.003 else trk[lo-1].SetStart)(P(*np_[0]))
                    if dpost: (trk[hi].SetStart if dist(xy(trk[hi].GetStart()), dst) < 0.003 else trk[hi].SetEnd)(P(*np_[-1]))
                    b.add_track(tidy(np_), net, L, w)
                    newlen = sum(dist(a, b_) for a, b_ in zip(np_, np_[1:]))
                    LOG.append(dict(net=net, layer=L, old=pts[lo:hi+1], new=np_, w=w, oldw=ws, oldlen=oldlen, newlen=newlen))
                    if verbose: print(f"  fixed {net} {L} {c['a']}->{c['b']} v{lo}..{hi} of {n}: {oldlen:.2f} -> {newlen:.2f} mm, w {ws} -> {w}, margin {mg}, pre {dpre:+.3f} post {dpost:+.3f}")
                    return 'fixed'
                # found a path but no exact version: make turning cheaper/dearer and retry
    return 'fail'
def in_reg(c):
    return c['layer'] == 'F.Cu' and all(inside(p, REGTOP) for p in c['pts']) and c['net'] in (RP.DV, RP.AV, RP.LXN, '+3.3V', 'GND')
if __name__ == '__main__':
    only = sys.argv[1:]
    b = Board()
    for rnd in range(8):
        chains, fl = analyse(b)
        todo = [c for c in chains if c['flags'] and not in_reg(c) and (not only or c['net'] in only)]
        print('round', rnd, 'flags', len(fl), 'chains to do', len(todo), flush=True)
        nfix = 0
        for c in todo:
            if any(t not in b.items for t in c['tracks']): continue
            import time; t0 = time.time()
            for ci in range(8):
                opts = [dict(cluster=ci), dict(widen=1, cluster=ci), dict(widen=2, cluster=ci)]
                if c['len'] < 12 and ci == 0: opts += [dict(whole=True)]
                for kw in opts:
                    r = fix_chain(b, c, **kw)
                    if r != 'fail': break
                if r != 'fail': break
            if r == 'nomore': r = 'fail'
            print('   %.1fs' % (time.time()-t0), c['net'], r, flush=True)
            if r == 'fixed': nfix += 1
            elif r == 'fail': print('  FAIL', c['net'], c['layer'], c['a'], c['b'], ' '.join('(%.4f,%.4f)' % p for p in c['pts'][:6]))
        b.save()
        if not nfix: break
    import json; json.dump(LOG, open('fixlog-%d.json' % os.getpid(), 'w'))
