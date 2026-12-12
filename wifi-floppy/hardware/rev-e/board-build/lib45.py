# lib45.py: exact 45-degree re-routing between fixed points, on top of lib.py's Board. All mm.
from lib import *
import collections
S2 = math.sqrt(2)
UV = [(1, 0), (1/S2, 1/S2), (0, 1), (-1/S2, 1/S2), (-1, 0), (-1/S2, -1/S2), (0, -1), (1/S2, -1/S2)]
def dir_of(a, b, tol=0.05):
    """index 0..7 of the 45-degree direction a->b, or None"""
    ang = math.degrees(math.atan2(b[1]-a[1], b[0]-a[0])) % 360
    k = round(ang/45) % 8
    d = abs((ang-k*45+180) % 360-180)
    return k if d <= tol else None
def ddiff(a, b): return min((a-b) % 8, (b-a) % 8)

class Field:
    REGM = 0.1      # margin kept from the regulator's own keep-out outlines (REG_TOP/BACK/CUT); a group may lower it for one piece, DRC still applies
    """Everything a new track or via of `net` must keep away from, as exact distance functions."""
    def __init__(s, bd, net, win, skip=(), reg_ok=False, cl=None, edge=0.3, vpad=0.1, vd=0.5, vh=0.25, extra_cl=0.0):
        s.bd = bd; s.net = net; s.win = win; x0, y0, x1, y1 = win
        s.prims = {'F.Cu': [], 'B.Cu': [], 'via': []}       # (bbox, fn) ; fn(p) -> free distance for a zero-width centre line
        B = bd.B; skip = set(id(x) for x in skip)
        mycl = (cl if cl is not None else ncl(net)) + extra_cl; s.mycl = mycl; s.vd, s.vh = vd, vh
        def inwin(bx): return not (bx[2] < x0-1 or bx[0] > x1+1 or bx[3] < y0-1 or bx[1] > y1+1)
        def add(L, bx, fn):
            if inwin(bx): s.prims[L].append((bx, fn))
        for t in bd.items:
            if id(t) in skip: continue
            same = t.GetNetname() == net
            if t.GetClass() == 'PCB_VIA':
                c = xy(t.GetPosition()); r = un(t.GetWidth(pcbnew.F_Cu))/2; h = un(t.GetDrill())/2
                cl_ = max(mycl, ncl(t.GetNetname()) + extra_cl); bx = (c[0]-r, c[1]-r, c[0]+r, c[1]+r)
                if not same:
                    f = (lambda c, r, cl_: lambda p: dist(p, c)-r-cl_)(c, r, cl_)
                    add('F.Cu', bx, f); add('B.Cu', bx, f)
                add('via', bx, (lambda c, h: lambda p: dist(p, c)-h-0.25-s.vh/2+s.vd/2)(c, h))
            else:
                if same: continue
                a, b = xy(t.GetStart()), xy(t.GetEnd()); hw = un(t.GetWidth())/2; L = B.GetLayerName(t.GetLayer())
                if L not in ('F.Cu', 'B.Cu'): continue
                cl_ = max(mycl, ncl(t.GetNetname()) + extra_cl)
                bx = (min(a[0], b[0])-hw, min(a[1], b[1])-hw, max(a[0], b[0])+hw, max(a[1], b[1])+hw)
                add(L, bx, (lambda a, b, k: lambda p: seg_dist(p, a, b)-k)(a, b, hw+cl_))
        for p in bd.pads():
            same = p.GetNetname() == net
            bb = p.GetBoundingBox(); box = (un(bb.GetX()), un(bb.GetY()), un(bb.GetRight()), un(bb.GetBottom()))
            if not inwin(box): continue
            th = p.GetAttribute() in (pcbnew.PAD_ATTRIB_PTH, pcbnew.PAD_ATTRIB_NPTH)
            cl_ = max(mycl, ncl(p.GetNetname()) + extra_cl)
            for L in ('F.Cu', 'B.Cu'):
                if not p.IsOnLayer(LAY[L]): continue
                ps = pcbnew.SHAPE_POLY_SET(); p.TransformShapeToPolygon(ps, LAY[L], 0, mm(0.005), pcbnew.ERROR_OUTSIDE)
                if not ps.OutlineCount(): continue
                o = ps.Outline(0); poly = [xy(o.CPoint(k)) for k in range(o.PointCount())]
                if not same: add(L, box, (lambda poly, cl_: lambda q: poly_dist(q, poly)-cl_)(poly, cl_))
                elif not th: add('via', box, (lambda poly: lambda q: poly_dist(q, poly)-vpad)(poly))
            if th:
                c = xy(p.GetPosition()); hole = max(un(p.GetDrillSizeX()), un(p.GetDrillSizeY()))/2
                if hole:
                    add('via', box, (lambda c, hole: lambda q: dist(q, c)-hole-0.25-s.vh/2+s.vd/2)(c, hole))
                    if not same:
                        f = (lambda c, hole: lambda q: dist(q, c)-hole-0.25)(c, hole)
                        add('F.Cu', box, f); add('B.Cu', box, f)
        for z in bd.zones:
            o = z.Outline()
            if not o.OutlineCount(): continue
            poly = [xy(o.Outline(0).CPoint(k)) for k in range(o.Outline(0).PointCount())]
            bx = (min(q[0] for q in poly), min(q[1] for q in poly), max(q[0] for q in poly), max(q[1] for q in poly))
            if not inwin(bx): continue
            if z.GetIsRuleArea():
                if not (z.GetDoNotAllowTracks() or z.GetDoNotAllowVias()): continue
                f = (lambda poly: lambda q: poly_dist(q, poly)-0.2)(poly)
                for L in ('F.Cu', 'B.Cu'):
                    if z.IsOnLayer(LAY[L]):
                        if z.GetDoNotAllowTracks(): add(L, bx, f)
                        if z.GetDoNotAllowVias(): add('via', bx, f)
            elif z.GetAssignedPriority() > 0 and z.GetNetname() != net:
                f = (lambda poly, k: lambda q: poly_dist(q, poly)-k)(poly, max(mycl, 0.15))
                for L in ('F.Cu', 'B.Cu'):
                    if z.IsOnLayer(LAY[L]): add(L, bx, f)
        if not reg_ok:
            for L, poly in (('F.Cu', REG_TOP), ('B.Cu', REG_BACK), ('B.Cu', REG_CUT)):
                bx = (min(q[0] for q in poly), min(q[1] for q in poly), max(q[0] for q in poly), max(q[1] for q in poly))
                f = (lambda poly, m: lambda q: poly_dist(q, poly)-m)(poly, s.REGM)
                add(L, bx, f); add('via', bx, f)
        for d_ in bd.drawings:
            if d_.GetLayerName() != 'Edge.Cuts' or d_.GetClass() != 'PCB_SHAPE': continue
            a, b = xy(d_.GetStart()), xy(d_.GetEnd())
            if d_.ShowShape() not in ('Line', 'Segment'):
                bb = d_.GetBoundingBox(); a, b = (un(bb.GetX()), un(bb.GetY())), (un(bb.GetRight()), un(bb.GetBottom()))
                f = (lambda a, b: lambda q: -1 if (a[0]-0.3 <= q[0] <= b[0]+0.3 and a[1]-0.3 <= q[1] <= b[1]+0.3) else 9)(a, b)
                bx = (a[0], a[1], b[0], b[1])
            else:
                f = (lambda a, b: lambda q: seg_dist(q, a, b)-edge)(a, b)
                bx = (min(a[0], b[0]), min(a[1], b[1]), max(a[0], b[0]), max(a[1], b[1]))
            add('F.Cu', bx, f); add('B.Cu', bx, f)
        s.R = 0.75
    def free(s, L, p, cap=9.0):
        best = cap; R = s.R
        for bx, f in s.prims[L]:
            if bx[0]-R <= p[0] <= bx[2]+R and bx[1]-R <= p[1] <= bx[3]+R:
                v = f(p)
                if v < best: best = v
        return best
    def seg_free(s, L, a, b, step=0.02):
        n = max(1, int(dist(a, b)/step)+1); best = 9.0
        mb = (min(a[0], b[0]), min(a[1], b[1]), max(a[0], b[0]), max(a[1], b[1])); R = s.R
        near = [f for bx, f in s.prims[L] if not (bx[2]+R < mb[0] or bx[0]-R > mb[2] or bx[3]+R < mb[1] or bx[1]-R > mb[3])]
        for k in range(n+1):
            p = (a[0]+(b[0]-a[0])*k/n, a[1]+(b[1]-a[1])*k/n)
            for f in near:
                v = f(p)
                if v < best: best = v
        return best
    def path_free(s, L, pts):
        return min([s.seg_free(L, a, b) for a, b in zip(pts, pts[1:])] or [9.0])
    def via_free(s, p):
        """room for a via of diameter s.vd centred at p: >= s.vd/2 is legal"""
        return min(s.free('F.Cu', p), s.free('B.Cu', p), s.free('via', p))
    def grid(s, L, origin, g):
        x0, y0, x1, y1 = s.win
        gx0 = origin[0]-math.ceil((origin[0]-x0)/g)*g; gy0 = origin[1]-math.ceil((origin[1]-y0)/g)*g
        nx = int((x1-gx0)/g)+1; ny = int((y1-gy0)/g)+1; arr = [9.0]*(nx*ny); R = s.R
        for bx, f in s.prims[L]:
            i0 = max(0, int((bx[0]-R-gx0)/g)); i1 = min(nx-1, int((bx[2]+R-gx0)/g)+1)
            j0 = max(0, int((bx[1]-R-gy0)/g)); j1 = min(ny-1, int((bx[3]+R-gy0)/g)+1)
            for j in range(j0, j1+1):
                yy = gy0+j*g; row = j*nx
                for i in range(i0, i1+1):
                    v = f((gx0+i*g, yy))
                    if v < arr[row+i]: arr[row+i] = v
        return (gx0, gy0, nx, ny, arr)

DIRS8 = [(1, 0), (1, 1), (0, 1), (-1, 1), (-1, 0), (-1, -1), (0, -1), (1, -1)]
def route45(fld, L, src, dst, w, d_in=None, d_out=None, pre=9.0, g=0.05, minrun=0.3, first=0.1, margin=0.02, turn45=0.08, turn90=0.25,
            start_forbid=(), end_forbid=(), maxn=600000, grid=None, end_min=None, pen=None):
    """Exact 45-degree polyline src..dst on layer L, width w. d_in: direction of the track arriving at src (a bend there must be 45/90, and
    `pre` is how long that track runs straight before src); d_out likewise for the track leaving dst. Without d_in the path may leave in any
    direction not in start_forbid. Returns [pts] or None."""
    gx0, gy0, nx, ny, arr = grid or fld.grid(L, src, g)
    need = w/2+0.005+margin
    def cell(p): return (round((p[0]-gx0)/g), round((p[1]-gy0)/g))
    def ok(i, j): return 0 <= i < nx and 0 <= j < ny and arr[j*nx+i] >= need
    si, sj = cell(src); ti, tj = cell(dst)
    KA = max(1, math.ceil(minrun/g-1e-9)); KD = max(1, math.ceil(minrun/(g*S2)-1e-9)); KF = max(1, math.ceil(first/g-1e-9))
    def K(d): return KD if d % 2 else KA
    def h(i, j):
        dx, dy = abs(ti-i), abs(tj-j); return (max(dx, dy)+0.41421356*min(dx, dy))*g
    pq = []; best = {}; prev = {}; cnt = 0
    if d_in is None:
        st = (si, sj, 8, 0, 0)
    else:
        st = (si, sj, d_in, min(K(d_in), int(pre/(g*(S2 if d_in % 2 else 1))+1e-6)), 1)
    best[st] = 0.0; prev[st] = None; heapq.heappush(pq, (h(si, sj), cnt, st)); cnt += 1
    found = None; n = 0
    endmin = minrun if end_min is None else end_min
    while pq:
        f, _, st = heapq.heappop(pq); n += 1
        if n > maxn: break
        i, j, d, r, bent = st; c = best[st]
        if f-h(i, j) > c+1e-9: continue
        if (i, j) == (ti, tj) and d != 8:
            okend = d not in end_forbid
            if okend and d_out is not None:
                df = ddiff(d, d_out)
                okend = df == 0 or (df <= 2 and r*g*(S2 if d % 2 else 1) >= endmin-1e-9)
            if okend: found = st; break
        for nd in range(8):
            if d == 8:
                if nd in start_forbid: continue
                df = 0; nr = 1; nb = 0
            else:
                df = ddiff(nd, d)
                if df > 2: continue
                if df == 0: nr = min(r+1, 99); nb = bent
                else:
                    if bent == 0:
                        if r < KF: continue
                    elif r < K(d): continue
                    nr = 1; nb = 1
            di, dj = DIRS8[nd]; ni, nj = i+di, j+dj
            if not ok(ni, nj): continue
            step = g*(S2 if di and dj else 1.0)
            nc = c+step+(turn45 if df == 1 else turn90 if df == 2 else 0)
            if pen: nc += pen(gx0+ni*g, gy0+nj*g)*step
            ns = (ni, nj, nd, min(nr, 12), nb)
            if nc < best.get(ns, 1e9):
                best[ns] = nc; prev[ns] = st; heapq.heappush(pq, (nc+h(ni, nj), cnt, ns)); cnt += 1
    if not found: return None
    chain = []; st = found
    while st is not None: chain.append(st); st = prev[st]
    chain.reverse()
    runs = []    # [dir, steps]
    for st in chain[1:]:
        if runs and runs[-1][0] == st[2]: runs[-1][1] += 1
        else: runs.append([st[2], 1])
    return runs
def runs_pts(src, runs, g=0.05):
    pts = [src]
    for d, l in runs:
        u = UV[d]; p = pts[-1]; pts.append((p[0]+u[0]*l, p[1]+u[1]*l))
    return pts
def exact(src, dst, runs, g, minrun=0.3, first=0.1, pre_adj=None, post_adj=None):
    """runs [dir, steps] -> lengths in mm, adjusted so the path ends exactly on dst. Yields candidate [(dir, len)] lists.
    pre_adj=(dir, room): the track before src may be lengthened (+) or shortened (-) by up to room; same for post_adj after dst."""
    R = [[d, n*g*(S2 if d % 2 else 1)] for d, n in runs]
    end = runs_pts(src, R)[-1]; e = (dst[0]-end[0], dst[1]-end[1])
    if math.hypot(*e) < 1e-7: yield R, 0.0, 0.0; return
    cand = [('r', k) for k in range(len(R))]
    if pre_adj: cand.append(('pre', None))
    if post_adj: cand.append(('post', None))
    def ud(c): return UV[R[c[1]][0]] if c[0] == 'r' else UV[pre_adj[0]] if c[0] == 'pre' else UV[post_adj[0]]
    out = []
    for a in range(len(cand)):
        for b in range(a+1, len(cand)):
            u, v = ud(cand[a]), ud(cand[b]); det = u[0]*v[1]-u[1]*v[0]
            if abs(det) < 1e-9: continue
            da = (e[0]*v[1]-e[1]*v[0])/det; db = (u[0]*e[1]-u[1]*e[0])/det
            # a 'post' change moves dst the other way: the path must end at dst - db*v, i.e. path gains ... handled by sign below
            R2 = [list(x) for x in R]; pre = post = 0.0; good = True
            for c, dl in ((cand[a], da), (cand[b], db)):
                if c[0] == 'r':
                    R2[c[1]][1] += dl
                    lim = first if (c[1] == 0 and not pre_adj) else minrun
                    if len(R2) == 1: lim = 0.05
                    if R2[c[1]][1] < min(lim, R[c[1]][1])-1e-9: good = False
                elif c[0] == 'pre':
                    pre = dl
                    if abs(dl) > pre_adj[1]: good = False
                else:
                    post = dl
                    if abs(dl) > post_adj[1]: good = False
            if good: out.append((abs(da)+abs(db)+(0.01 if pre or post else 0), R2, pre, post))
    out.sort(key=lambda x: x[0])
    for _, R2, pre, post in out: yield R2, pre, post
def tidy(pts):
    q = [pts[0]]
    for a in pts[1:]:
        if dist(q[-1], a) < 1e-6: continue
        if len(q) >= 2:
            (x1, y1), (x2, y2) = q[-2], q[-1]
            if abs((x2-x1)*(a[1]-y2)-(y2-y1)*(a[0]-x2)) < 1e-7 and (x2-x1)*(a[0]-x2)+(y2-y1)*(a[1]-y2) > 0: q[-1] = a; continue
        q.append(a)
    return q
def r4(p): return (round(p[0], 4), round(p[1], 4))
def check_pts(pts, tol=0.02):
    """every leg on a 45-degree multiple, every bend 45 or 90, after rounding to the file's 0.1 um"""
    ds = []
    for a, b in zip(pts, pts[1:]):
        d = dir_of(a, b, tol)
        if d is None: return False
        ds.append(d)
    return all(ddiff(a, b) in (0, 1, 2) for a, b in zip(ds, ds[1:]))
