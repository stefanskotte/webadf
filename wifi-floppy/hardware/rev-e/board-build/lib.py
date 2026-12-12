# lib.py: board editing helpers and a small grid router, for KiCad's Python (pcbnew). All coordinates mm.
import math, heapq, sys, os
import pcbnew
mm, un = pcbnew.FromMM, pcbnew.ToMM
V = pcbnew.VECTOR2I
LAY = {'F.Cu': pcbnew.F_Cu, 'B.Cu': pcbnew.B_Cu, 'In1.Cu': pcbnew.In1_Cu, 'In2.Cu': pcbnew.In2_Cu}
PCB = os.environ['PCB']      # set by build.sh; no default, so a step can never write to a board nobody named
sys.path.insert(0, os.path.dirname(PCB))
import reg_pattern as RP

REG_NETS = ('VSYS', '+5V', 'VBUS')
def ncl(net): return 0.15 if net in REG_NETS else 0.127      # LoadBoard does not bring the project's net classes
def P(x, y): return V(mm(x), mm(y))
def xy(v): return (un(v.x), un(v.y))
def dist(a, b): return math.hypot(a[0]-b[0], a[1]-b[1])
def seg_dist(p, a, b):
    dx, dy = b[0]-a[0], b[1]-a[1]; l = dx*dx+dy*dy
    t = 0 if l == 0 else max(0, min(1, ((p[0]-a[0])*dx+(p[1]-a[1])*dy)/l))
    return math.hypot(p[0]-(a[0]+t*dx), p[1]-(a[1]+t*dy))
def inside(p, poly):
    c = False
    for i in range(len(poly)):
        a, b = poly[i], poly[i-1]
        if (a[1] > p[1]) != (b[1] > p[1]) and p[0] < (b[0]-a[0])*(p[1]-a[1])/(b[1]-a[1])+a[0]: c = not c
    return c
def poly_dist(p, poly):
    if inside(p, poly): return 0.0
    return min(seg_dist(p, poly[i], poly[i-1]) for i in range(len(poly)))

class Board:
    def __init__(s, path=PCB):
        s.path = path; s.B = pcbnew.LoadBoard(path); s.keep = []
        s.fps = {}
        for f in s.B.Footprints():
            s.keep.append(f); s.fps[f.GetReference()] = f
            for p in f.Pads(): s.keep.append(p)
        s.items = []
        for t in s.B.Tracks(): s.keep.append(t); s.items.append(t)
        s.zones = []
        for z in s.B.Zones(): s.keep.append(z); s.zones.append(z)
        s.drawings = list(s.B.GetDrawings()); s.keep.extend(s.drawings)
    def net(s, n):
        x = s.B.FindNet(n); assert x is not None, n; return x
    def tracks(s, net=None, layer=None):
        return [t for t in s.items if t.GetClass() != 'PCB_VIA' and (net is None or t.GetNetname() == net) and (layer is None or t.GetLayer() == LAY[layer])]
    def vias(s, net=None):
        return [t for t in s.items if t.GetClass() == 'PCB_VIA' and (net is None or t.GetNetname() == net)]
    def pads(s):
        return [p for f in s.fps.values() for p in f.Pads()]
    def pad(s, ref, num):
        return next(p for p in s.fps[ref].Pads() if p.GetNumber() == str(num))
    def pxy(s, ref, num): return xy(s.pad(ref, num).GetPosition())
    def add_track(s, pts, net, layer='F.Cu', w=0.15):
        out = []
        for a, b in zip(pts, pts[1:]):
            if dist(a, b) < 1e-6: continue
            t = pcbnew.PCB_TRACK(s.B); t.SetStart(P(*a)); t.SetEnd(P(*b)); t.SetWidth(mm(w)); t.SetLayer(LAY[layer]); t.SetNet(s.net(net))
            s.B.Add(t); s.keep.append(t); s.items.append(t); out.append(t)
        return out
    def add_via(s, x, y, net, d=0.45, h=0.2):
        v = pcbnew.PCB_VIA(s.B); v.SetPosition(P(x, y)); v.SetDrill(mm(h)); v.SetWidth(mm(d)); v.SetNet(s.net(net))
        s.B.Add(v); s.keep.append(v); s.items.append(v); return v
    def remove(s, t):
        s.B.Remove(t); s.items.remove(t)        # wrapper stays in s.keep
    def restore(s, t):
        s.B.Add(t); s.items.append(t)
    def find_tracks(s, net, pt, layer=None, tol=0.01):
        """tracks of net with an end at pt"""
        return [t for t in s.tracks(net, layer) if dist(xy(t.GetStart()), pt) < tol or dist(xy(t.GetEnd()), pt) < tol]
    def rm(s, net, a, c, layer=None, tol=0.003):
        """remove the track of net between a and c"""
        for t in s.tracks(net, layer):
            p, q = xy(t.GetStart()), xy(t.GetEnd())
            if (dist(p, a) < tol and dist(q, c) < tol) or (dist(p, c) < tol and dist(q, a) < tol): s.remove(t); return t
        raise Exception('no track %s %s %s' % (net, a, c))
    def rmvia(s, net, pt, tol=0.003):
        v = s.find_via(pt, tol, net)
        if not v: raise Exception('no via %s %s' % (net, pt))
        s.remove(v); return v
    def find_via(s, pt, tol=0.01, net=None):
        r = [v for v in s.vias(net) if dist(xy(v.GetPosition()), pt) < tol]
        return r[0] if r else None
    def save(s, path=None):
        pcbnew.ZONE_FILLER(s.B).Fill(s.B.Zones()); pcbnew.SaveBoard(path or s.path, s.B)
    def show(s, net):
        for t in s.tracks(net):
            a, b = xy(t.GetStart()), xy(t.GetEnd())
            print(f'  {s.B.GetLayerName(t.GetLayer())} ({a[0]:.4f},{a[1]:.4f})-({b[0]:.4f},{b[1]:.4f}) w{un(t.GetWidth()):.3f} L{dist(a,b):.3f}')
        for v in s.vias(net):
            a = xy(v.GetPosition()); print(f'  via ({a[0]:.4f},{a[1]:.4f}) {un(v.GetWidth(pcbnew.F_Cu)):.2f}/{un(v.GetDrill()):.2f}')
        for p in s.pads():
            if p.GetNetname() == net:
                a = xy(p.GetPosition()); print(f'  pad {p.GetParentFootprint().GetReference()}.{p.GetNumber()} ({a[0]:.4f},{a[1]:.4f})')

REG_TOP = [RP.abs_(p) for p in RP.CLEAR_TOP]
REG_BACK = [RP.abs_(p) for p in RP.CLEAR_BACK]
REG_CUT = [RP.abs_(p) for p in RP.CUT_IN1]
DIRS = [(1, 0), (1, 1), (0, 1), (-1, 1), (-1, 0), (-1, -1), (0, -1), (1, -1)]

class Router:
    """free[layer][i] = how far a track centre at that cell is from the nearest forbidden copper, clearance already taken off."""
    def __init__(s, bd, win, net, w=0.15, via=(0.45, 0.2), g=0.05, origin=None, skip=(), reg_ok=False, cl=None, edge=0.3, vpad=0.1):
        s.bd = bd; s.net = net; s.w = w; s.vd, s.vh = via; s.g = g
        x0, y0, x1, y1 = win
        if origin:      # put the grid on this point
            x0 = origin[0] - round((origin[0]-x0)/g)*g; y0 = origin[1] - round((origin[1]-y0)/g)*g
        s.x0, s.y0 = x0, y0; s.nx = int((x1-x0)/g)+1; s.ny = int((y1-y0)/g)+1
        n = s.nx*s.ny
        s.free = {L: [9.0]*n for L in ('F.Cu', 'B.Cu')}
        s.viafree = [9.0]*n          # extra limits on via centres (holes, own pads)
        B = bd.B; skip = set(id(x) for x in skip)
        mycl = cl if cl is not None else ncl(net)
        s.mycl = mycl
        R = 0.6
        def cells(bx0, by0, bx1, by1):
            i0 = max(0, int((bx0-R-x0)/g)); i1 = min(s.nx-1, int((bx1+R-x0)/g)+1)
            j0 = max(0, int((by0-R-y0)/g)); j1 = min(s.ny-1, int((by1+R-y0)/g)+1)
            for j in range(j0, j1+1):
                yy = y0+j*g
                for i in range(i0, i1+1): yield j*s.nx+i, (x0+i*g, yy)
        def lower(arr, idx, v):
            if v < arr[idx]: arr[idx] = v
        for t in bd.items:
            if id(t) in skip: continue
            same = t.GetNetname() == net
            if t.GetClass() == 'PCB_VIA':
                c = xy(t.GetPosition()); r = un(t.GetWidth(pcbnew.F_Cu))/2; h = un(t.GetDrill())/2
                cl_ = max(mycl, ncl(t.GetNetname()))
                for idx, p in cells(c[0]-r, c[1]-r, c[0]+r, c[1]+r):
                    d = dist(p, c)
                    if not same:
                        for L in s.free: lower(s.free[L], idx, d-r-cl_)
                    lower(s.viafree, idx, d-h-0.25-s.vh/2+s.vd/2)      # hole to hole 0.25
            else:
                if same: continue
                a, b = xy(t.GetStart()), xy(t.GetEnd()); hw = un(t.GetWidth())/2; L = B.GetLayerName(t.GetLayer())
                if L not in s.free: continue
                cl_ = max(mycl, ncl(t.GetNetname()))
                for idx, p in cells(min(a[0], b[0])-hw, min(a[1], b[1])-hw, max(a[0], b[0])+hw, max(a[1], b[1])+hw):
                    lower(s.free[L], idx, seg_dist(p, a, b)-hw-cl_)
        for p in bd.pads():
            same = p.GetNetname() == net
            bb = p.GetBoundingBox(); box = (un(bb.GetX()), un(bb.GetY()), un(bb.GetRight()), un(bb.GetBottom()))
            if box[2] < x0-1 or box[0] > x1+1 or box[3] < y0-1 or box[1] > y1+1: continue
            th = p.GetAttribute() in (pcbnew.PAD_ATTRIB_PTH, pcbnew.PAD_ATTRIB_NPTH)
            layers = [L for L in s.free if p.IsOnLayer(LAY[L])]
            polys = {}
            for L in layers:
                ps = pcbnew.SHAPE_POLY_SET(); p.TransformShapeToPolygon(ps, LAY[L], 0, mm(0.005), pcbnew.ERROR_OUTSIDE)
                if ps.OutlineCount():
                    o = ps.Outline(0); polys[L] = [xy(o.CPoint(k)) for k in range(o.PointCount())]
            cl_ = max(mycl, ncl(p.GetNetname()))
            hole = un(p.GetDrillSizeX())/2 if th else 0; c = xy(p.GetPosition())
            hole2 = un(p.GetDrillSizeY())/2 if th else 0
            for idx, q in cells(*box):
                for L, poly in polys.items():
                    d = poly_dist(q, poly)
                    if not same: lower(s.free[L], idx, d-cl_)
                    else: lower(s.viafree, idx, d-vpad+ (0 if not th else 9))   # no via in or touching an own SMD pad
                if hole:
                    d = dist(q, c)-max(hole, hole2)
                    lower(s.viafree, idx, d-0.25-s.vh/2+s.vd/2)
                    if not same and not polys:
                        for L in s.free: lower(s.free[L], idx, d-0.25)
        for z in bd.zones:
            o = z.Outline()
            if not o.OutlineCount(): continue
            poly = [xy(o.Outline(0).CPoint(k)) for k in range(o.Outline(0).PointCount())]
            bx = (min(q[0] for q in poly), min(q[1] for q in poly), max(q[0] for q in poly), max(q[1] for q in poly))
            if bx[2] < x0-1 or bx[0] > x1+1 or bx[3] < y0-1 or bx[1] > y1+1: continue
            if z.GetIsRuleArea():
                if not (z.GetDoNotAllowTracks() or z.GetDoNotAllowVias()): continue
                for idx, q in cells(*bx):
                    d = poly_dist(q, poly)
                    for L in s.free:
                        if z.IsOnLayer(LAY[L]):
                            if z.GetDoNotAllowTracks(): lower(s.free[L], idx, d-0.2)
                            if z.GetDoNotAllowVias(): lower(s.viafree, idx, d-0.2)
            elif z.GetAssignedPriority() > 0 and z.GetNetname() != net:
                for idx, q in cells(*bx):
                    d = poly_dist(q, poly)
                    for L in s.free:
                        if z.IsOnLayer(LAY[L]): lower(s.free[L], idx, d-max(mycl, 0.15))
        if not reg_ok:
            for L, poly in (('F.Cu', REG_TOP), ('B.Cu', REG_BACK), ('B.Cu', REG_CUT)):
                bx = (min(q[0] for q in poly), min(q[1] for q in poly), max(q[0] for q in poly), max(q[1] for q in poly))
                for idx, q in cells(*bx):
                    d = poly_dist(q, poly); lower(s.free[L], idx, d-0.1); lower(s.viafree, idx, d-0.1)
        # board edge
        for d_ in bd.drawings:
            if d_.GetLayerName() != 'Edge.Cuts' or d_.GetClass() != 'PCB_SHAPE': continue
            a, b = xy(d_.GetStart()), xy(d_.GetEnd())
            if d_.ShowShape() not in ('Line', 'Segment'):
                bb = d_.GetBoundingBox(); a, b = (un(bb.GetX()), un(bb.GetY())), (un(bb.GetRight()), un(bb.GetBottom()))
                for idx, q in cells(a[0], a[1], b[0], b[1]):
                    for L in s.free: lower(s.free[L], idx, -1 if (a[0]-0.3 <= q[0] <= b[0]+0.3 and a[1]-0.3 <= q[1] <= b[1]+0.3) else 9)
                continue
            for idx, q in cells(min(a[0], b[0]), min(a[1], b[1]), max(a[0], b[0]), max(a[1], b[1])):
                for L in s.free: lower(s.free[L], idx, seg_dist(q, a, b)-edge)
        s.blocks = []
    def block(s, poly, layers=('F.Cu', 'B.Cu'), vias=True, margin=0.0):
        """keep new copper out of a polygon"""
        for j in range(s.ny):
            for i in range(s.nx):
                q = (s.x0+i*s.g, s.y0+j*s.g)
                if poly_dist(q, poly) <= margin:
                    for L in layers: s.free[L][j*s.nx+i] = -1
                    if vias: s.viafree[j*s.nx+i] = -1
    def cell(s, p): return (round((p[0]-s.x0)/s.g), round((p[1]-s.y0)/s.g))
    def pos(s, i, j): return (s.x0+i*s.g, s.y0+j*s.g)
    def ok(s, L, i, j, w=None):
        if not (0 <= i < s.nx and 0 <= j < s.ny): return False
        return s.free[L][j*s.nx+i] >= (w or s.w)/2 + 0.005
    def via_ok(s, i, j):
        if not (0 <= i < s.nx and 0 <= j < s.ny): return False
        idx = j*s.nx+i; r = s.vd/2 + 0.005
        return s.free['F.Cu'][idx] >= r and s.free['B.Cu'][idx] >= r and s.viafree[idx] >= r
    def route(s, src, dst, layers=('F.Cu', 'B.Cu'), via_cost=3.0, turn=0.15, lcost=None, maxn=3000000, start_free=0.0):
        """src, dst: lists of (x, y, layer). Returns list of ('F.Cu', [pts]) / ('via', (x, y)) or None."""
        lcost = lcost or {}
        g = s.g; LL = list(layers)
        goals = {}; gfn = None
        if callable(dst): gfn = dst; dst = []
        for (x, y, L) in dst:
            i, j = s.cell((x, y)); goals[(i, j, L)] = (x, y)
        gpts = [(k[0], k[1]) for k in goals]
        def h(i, j):
            if gfn: return 0.0
            best = 1e9
            for a, b in gpts:
                dx, dy = abs(a-i), abs(b-j); v = (max(dx, dy) + 0.41421356*min(dx, dy))*g
                if v < best: best = v
            return best
        # near a source or goal the pad's neighbours (QFN pitch) are closer than the clearance grid can show: allow straight escape
        ends = [(x, y) for x, y, _ in src] + [(x, y) for x, y, _ in dst]
        def legal(L, i, j):
            if s.ok(L, i, j): return True
            if not (0 <= i < s.nx and 0 <= j < s.ny): return False
            q = s.pos(i, j)
            return any(dist(q, e) <= start_free for e in ends) and s.free[L][j*s.nx+i] >= s.w/2 - 0.06
        pq = []; best = {}; prev = {}; cnt = 0
        for (x, y, L) in src:
            i, j = s.cell((x, y)); st = (i, j, L, 8, 0)
            best[st] = 0.0; heapq.heappush(pq, (h(i, j), cnt, st)); cnt += 1; prev[st] = None
        found = None; n = 0
        while pq:
            f, _, st = heapq.heappop(pq); n += 1
            if n > maxn: break
            i, j, L, d, tr = st; c = best[st]
            if f - h(i, j) > c + 1e-9: continue
            if (i, j, L) in goals or (gfn and gfn(i, j, L, st)): found = st; break
            for nd in range(8):
                if d != 8:
                    diff = min((nd-d) % 8, (d-nd) % 8)
                    if diff > 1 or (diff == 1 and tr): continue
                else: diff = 0
                di, dj = DIRS[nd]; ni, nj = i+di, j+dj
                if not legal(L, ni, nj): continue
                step = g*(1.41421356 if di and dj else 1.0)*lcost.get(L, 1.0)
                nc = c + step + (turn if diff else 0)
                ns = (ni, nj, L, nd, 1 if diff else 0)
                if nc < best.get(ns, 1e9):
                    best[ns] = nc; prev[ns] = st; heapq.heappush(pq, (nc+h(ni, nj), cnt, ns)); cnt += 1
            if len(LL) > 1 and not tr and s.via_ok(i, j):
                for L2 in LL:
                    if L2 == L or not legal(L2, i, j): continue
                    ns = (i, j, L2, 8, 0); nc = c + via_cost
                    if nc < best.get(ns, 1e9):
                        best[ns] = nc; prev[ns] = st; heapq.heappush(pq, (nc+h(i, j), cnt, ns)); cnt += 1
        if not found: return None
        chain = []; st = found
        while st is not None: chain.append(st); st = prev[st]
        chain.reverse()
        out = []; cur = None
        srcpt = {s.cell((x, y)) + (L,): (x, y) for x, y, L in src}
        for k, st in enumerate(chain):
            i, j, L, d, tr = st
            p = s.pos(i, j)
            if k == 0: p = srcpt.get((i, j, L), p)
            if k == len(chain)-1: p = goals.get((i, j, L), p)
            if cur is None or cur[0] != L:
                if cur is not None: out.append(('via', cur[1][-1])); p = cur[1][-1]
                cur = (L, [p]); out.append(cur)
            else: cur[1].append(p)
        # collapse collinear points
        res = []
        for L, pts in out:
            if L == 'via': res.append((L, pts)); continue
            q = [pts[0]]
            for a in pts[1:]:
                if len(q) >= 2:
                    (x1, y1), (x2, y2) = q[-2], q[-1]
                    if abs((x2-x1)*(a[1]-y2)-(y2-y1)*(a[0]-x2)) < 1e-7 and (x2-x1)*(a[0]-x2)+(y2-y1)*(a[1]-y2) > 0: q[-1] = a; continue
                if dist(q[-1], a) > 1e-6: q.append(a)
            if len(q) >= 3 and dist(q[-1], q[-2]) < 0.15: del q[-2]      # the snap onto the exact end point leaves no crumb
            if len(q) >= 3 and dist(q[0], q[1]) < 0.15: del q[1]
            if len(q) >= 2: res.append((L, q))
        return res
    def pad_cells(s, pad, layer='F.Cu', inset=None):
        """grid cells inside a pad, a track's half-width in from its edge where the pad is big enough"""
        inset = s.w/2 if inset is None else inset
        bb = pad.GetBoundingBox(); x0, y0, x1, y1 = un(bb.GetX()), un(bb.GetY()), un(bb.GetRight()), un(bb.GetBottom())
        ix = min(inset, (x1-x0)/2-0.01); iy = min(inset, (y1-y0)/2-0.01); out = []
        i0, j0 = s.cell((x0+ix, y0+iy)); i1, j1 = s.cell((x1-ix, y1-iy))
        for j in range(j0-1, j1+2):
            for i in range(i0-1, i1+2):
                q = s.pos(i, j)
                if x0+ix-1e-6 <= q[0] <= x1-ix+1e-6 and y0+iy-1e-6 <= q[1] <= y1-iy+1e-6: out.append((q[0], q[1], layer))
        return out
    def route_to_pad(s, src, pad, layer='F.Cu', **kw):
        """route to anywhere inside the pad, then a last leg inside the pad to its centre"""
        cells = s.pad_cells(pad, layer); c = xy(pad.GetPosition())
        if not cells: cells = [(c[0], c[1], layer)]
        res = s.route(src, cells, **kw)
        if not res: return None
        L, pts = res[-1]
        if dist(pts[-1], c) > 0.01:
            if len(pts) >= 2 and abs((pts[-1][0]-pts[-2][0])*(c[1]-pts[-1][1])-(pts[-1][1]-pts[-2][1])*(c[0]-pts[-1][0])) < 1e-6: pts[-1] = c
            else: pts.append(c)
        return res
    def apply(s, res, w=None):
        added = []
        for L, pts in res:
            if L == 'via': added.append(s.bd.add_via(pts[0], pts[1], s.net, s.vd, s.vh))
            else: added.extend(s.bd.add_track(pts, s.net, L, w or s.w))
        return added
def plen(res): return sum(dist(a, b) for L, pts in res if L != 'via' for a, b in zip(pts, pts[1:]))
def nvias(res): return sum(1 for L, _ in res if L == 'via')
