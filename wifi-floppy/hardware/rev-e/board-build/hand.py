# hand.py: explicit 45-degree copper with a clearance check on every piece.
from rt2 import *
def T(b, net, L, pts, w=0.15, margin=0.003, edge=0.3):
    pts = tidy([r4(p) for p in pts])
    assert check_pts(pts), ('not 45', net, pts)
    xs = [p[0] for p in pts]; ys = [p[1] for p in pts]
    fld = Field(b, net, (min(xs) - 1.5, min(ys) - 1.5, max(xs) + 1.5, max(ys) + 1.5), edge=edge); fld.R = 0.8
    fr = fld.path_free(L, pts) - w / 2
    if fr < margin:
        for a, c in zip(pts, pts[1:]):
            if fld.seg_free(L, a, c) - w / 2 < margin: probe(b, net, L, a, c, w)
        raise Exception('%s %s: only %.3f free' % (net, L, fr))
    for p in (pts[0], pts[-1]):
        if p[0] - w / 2 < 87.9 + 0.2: raise Exception('edge')
    b.add_track(pts, net, L, w)
    print('  T %s %s %d legs, spare %.3f' % (net, L, len(pts) - 1, fr), flush=True)
def V(b, net, p, d=0.45, h=0.2):
    p = r4(p)
    fld = Field(b, net, (p[0] - 2, p[1] - 2, p[0] + 2, p[1] + 2), vd=d, vh=h); fld.R = 0.8
    fr = fld.via_free(p) - d / 2
    if fr < 0.003 or p[0] - d / 2 < 87.9 + 0.2:
        probe(b, net, 'F.Cu', p, (p[0] + 0.001, p[1]), d); raise Exception('%s via %s: %.3f' % (net, p, fr))
    b.add_via(p[0], p[1], net, d, h)
    print('  V %s %s spare %.3f' % (net, p, fr), flush=True)
def rip(b, net, keep):
    n = 0
    for t in list(b.items):
        if t.GetNetname() == net and id(t) not in keep: b.remove(t); n += 1
    return n
