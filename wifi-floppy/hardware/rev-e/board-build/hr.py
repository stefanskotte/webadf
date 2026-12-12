# hr.py: the whole-board hand re-route (operator 2026-12-02: "handroute to same standard", no Freerouting).
# Every track and via a group script places goes through hand.T / hand.V (exact 45-degree legs, clearance-checked as it
# is placed). A45() only proposes the geometry of one single-layer leg between two points I choose (the bench's own
# 45-degree path search with a minimum run, so no jogs); its result is frozen into the group script as explicit points.
import sys, os, math
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from hand import *
from dejog import score
import reg_pattern as RPX

REG_NETS_ALL = (RP.DV, RP.AV, RP.LXN, '+3.3V', 'GND')
# the 20 ROM-link lines routed by hand on 2026-12-02 (route_u1.py) and their column-side anchors (u1_anchor.py)
ROMLINK = ['MOSI_B_MCU', 'SCK_B_MCU', 'nCS_B_MCU', 'READY_B_MCU', 'MISO_B_MCU', 'SWCLK_B_MCU', 'SWDIO_B_MCU', 'RUN_B',
           'VSENSE_B', 'VSENSE_A', 'nCS_A_MCU', 'MOSI_A_MCU', 'READY_A_MCU', 'MISO_A_MCU', 'SWCLK_A_MCU', 'SWDIO_A_MCU',
           'SCK_A_MCU', 'RUN_A', 'RST_DRV', 'RST_SENSE']

def reg_item(b, t):
    """a track or via of Raspberry Pi's core-regulator pattern (verify_reg guards it): never ripped"""
    n = t.GetNetname()
    if n not in REG_NETS_ALL: return False
    if t.GetClass() == 'PCB_VIA':
        p = xy(t.GetPosition())
        return any(n == vn and dist(p, RPX.abs_((vx, vy))) < 0.02 for vn, vx, vy in RPX.VIAS)
    a, c = xy(t.GetStart()), xy(t.GetEnd()); L = b.B.GetLayerName(t.GetLayer())
    if L == 'F.Cu': return inside(a, REG_TOP) and inside(c, REG_TOP)
    if L == 'B.Cu' and n == RP.DV:
        net, w, pts = RPX.BACK; q = [RPX.abs_(p) for p in pts]
        return any(dist(a, x) < 0.02 for x in q) and any(dist(c, x) < 0.02 for x in q)
    return False

def rip(b, nets, keep=None):
    """remove every track and via of these nets but the regulator's and what keep(t) wants kept; returns the count"""
    n = 0
    for t in list(b.items):
        if t.GetNetname() in nets and not reg_item(b, t) and not (keep and keep(t)):
            b.remove(t); n += 1
    return n

def A45(b, net, L, a, c, w=0.15, d_in=None, d_out=None, margin=0.01, win=2.0, minruns=(0.6, 0.5), g=0.025,
        start_forbid=(), end_forbid=(), turn90=0.6, maxn=900000, first=0.1, quiet=False):
    """propose an exact 45-degree single-layer path a -> c (both exact, e.g. pad centres) with no jog, no 90 bend where a
    45 one fits (turn90 cost), every interior run >= minrun; None if there is none"""
    x0, y0 = min(a[0], c[0]) - win, min(a[1], c[1]) - win; x1, y1 = max(a[0], c[0]) + win, max(a[1], c[1]) + win
    fld = Field(b, net, (x0, y0, x1, y1)); fld.R = 0.8
    grid = fld.grid(L, a, g)
    for mr in minruns:
        runs = route45(fld, L, a, c, w, d_in=d_in, d_out=d_out, g=g, minrun=mr, first=first, margin=margin, turn90=turn90,
                       start_forbid=start_forbid, end_forbid=end_forbid, maxn=maxn, grid=grid)
        if not runs: continue
        for R2, pre, post in exact(a, c, runs, g, minrun=min(mr, 0.5), first=first):
            pts = tidy([r4(p) for p in runs_pts(a, R2)])
            if dist(pts[-1], c) > 2e-3: continue
            pts[-1] = r4(c)
            if not check_pts(pts): continue
            s = score(pts)
            if s[0] or s[1]: continue
            if fld.path_free(L, pts) - w / 2 < 0.003: continue
            return pts
    if not quiet: print('    A45 none', net, L, a, c)
    return None

def plen(pts): return sum(dist(p, q) for p, q in zip(pts, pts[1:]))

def emit(net, L, pts, w):
    return "T(b, %r, %r, %s, w=%g)" % (net, L, '[' + ', '.join('(%.4f, %.4f)' % p for p in pts) + ']', w)

def viaspots(b, net, c, r=1.5, step=0.05, d=0.45, h=0.2, n=12):
    """legal via centres for net within r of c (via_free), nearest first"""
    fld = Field(b, net, (c[0] - r - 1, c[1] - r - 1, c[0] + r + 1, c[1] + r + 1), vd=d, vh=h); fld.R = 0.8
    out = []
    k = int(r / step)
    for i in range(-k, k + 1):
        for j in range(-k, k + 1):
            p = (round(c[0] + i * step, 4), round(c[1] + j * step, 4))
            if dist(p, c) > r: continue
            fr = fld.via_free(p) - d / 2
            if fr >= 0.003 and p[0] - d / 2 > 88.1: out.append((dist(p, c), p, round(fr, 3)))
    out.sort(); return out[:n]

def rewidth(b, net, a, c, w, L='F.Cu'):
    """replace the track of net between a and c by the same line at width w (clearance-checked)"""
    t = b.rm(net, a, c, L, tol=0.01); p, q = xy(t.GetStart()), xy(t.GetEnd())
    try: T(b, net, L, [p, q], w=w)
    except Exception: b.restore(t); raise

def chain_pts(b, net, start, L):
    """the polyline of net's tracks on L from start, following single joints"""
    pts = [start]; used = set()
    while True:
        nxt = [t for t in b.find_tracks(net, pts[-1], L, 0.003) if id(t) not in used]
        if len(nxt) != 1: break
        t = nxt[0]; used.add(id(t)); a, c = xy(t.GetStart()), xy(t.GetEnd())
        pts.append(c if dist(a, pts[-1]) < 0.003 else a)
    return pts

def pc(b, ref, num): return b.pxy(ref, num)

def plan2(b, net, A, Z, w=0.15, r=2.5, nv=6, win=3.0, verbose=True, layers_direct=('F.Cu',)):
    """propose a route A -> Z (pad centres): one layer if A45 finds it, else top-via-back-via-top with the via pair that
    gives the shortest total (vias from viaspots near each end). Returns [('F.Cu', pts) | ('via', p) ...] or None."""
    import time; t0 = time.time()
    for L in layers_direct:
        p = A45(b, net, L, A, Z, w=w, win=win, quiet=True)
        if p: return [(L, p)]
    best = None
    va = [v for _, v, _ in viaspots(b, net, A, r, step=0.1, n=40)]
    vz = [v for _, v, _ in viaspots(b, net, Z, r, step=0.1, n=40)]
    def octd(p, q): dx, dy = abs(p[0]-q[0]), abs(p[1]-q[1]); return max(dx, dy) + 0.4142 * min(dx, dy)
    # keep vias that lie toward the other end, a spread of them
    va = sorted(va, key=lambda v: octd(A, v) + octd(v, Z))[:nv]; vz = sorted(vz, key=lambda v: octd(A, v) + octd(v, Z))[:nv]
    sa = {v: A45(b, net, 'F.Cu', A, v, w=w, win=1.0, quiet=True, minruns=(0.5, 0.3)) for v in va}
    sz = {v: A45(b, net, 'F.Cu', v, Z, w=w, win=1.0, quiet=True, minruns=(0.5, 0.3)) for v in vz}
    for v1 in va:
        if not sa[v1]: continue
        for v2 in vz:
            if not sz[v2] or dist(v1, v2) < 0.6: continue
            lb = plen(sa[v1]) + octd(v1, v2) + plen(sz[v2])
            if best and lb >= best[0]: continue
            mid = A45(b, net, 'B.Cu', v1, v2, w=w, win=win, quiet=True)
            if not mid: continue
            tot = plen(sa[v1]) + plen(mid) + plen(sz[v2])
            if not best or tot < best[0]: best = (tot, [('F.Cu', sa[v1]), ('via', v1), ('B.Cu', mid), ('via', v2), ('F.Cu', sz[v2])])
    if verbose: print('    plan2 %s %.1fs %s' % (net, time.time() - t0, '%.2f mm' % best[0] if best else 'none'))
    return best[1] if best else None

def place(b, net, plan, w=0.15):
    for kind, x in plan:
        if kind == 'via': V(b, net, x)
        else: T(b, net, kind, x, w=w)

def code(net, plan, w=0.15):
    out = []
    for kind, x in plan:
        if kind == 'via': out.append("V(b, %r, (%.4f, %.4f))" % (net, x[0], x[1]))
        else: out.append(emit(net, kind, x, w))
    return '\n'.join('    ' + s for s in out)
