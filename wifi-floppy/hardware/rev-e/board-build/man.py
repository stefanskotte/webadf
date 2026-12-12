# man.py: hand edits with a clearance check. Used by the per-case scripts.
from lib45 import *
def ends_at(b, net, pt, layer=None, tol=0.003):
    return [(t, 's' if dist(xy(t.GetStart()), pt) < tol else 'e') for t in b.tracks(net, layer) if dist(xy(t.GetStart()), pt) < tol or dist(xy(t.GetEnd()), pt) < tol]
def move_point(b, net, old, new, layer=None):
    """every track end of the net at old (and a via there) goes to new"""
    n = 0
    for t, e in ends_at(b, net, old, layer):
        (t.SetStart if e == 's' else t.SetEnd)(P(*new)); n += 1
    v = b.find_via(old, 0.003, net)
    if v and layer is None: v.SetPosition(P(*new)); n += 1
    return n
def redraw(b, net, layer, old, new, w=None, check=True, margin=0.004, skipvia=None, cl=None):
    """the polyline old (existing track ends, in order) is replaced by new; returns the least free distance minus half the width"""
    removed = []
    try:
        for a, c in zip(old, old[1:]): removed.append(b.rm(net, a, c, layer))
    except Exception:
        for t in removed: b.restore(t)
        raise
    w = w or un(removed[0].GetWidth())
    new = tidy([r4(p) for p in new])
    assert check_pts(new), ('not 45', new)
    xs = [p[0] for p in new]; ys = [p[1] for p in new]
    fld = Field(b, net, (min(xs)-1.5, min(ys)-1.5, max(xs)+1.5, max(ys)+1.5), cl=cl)
    fr = fld.path_free(layer, new)-w/2
    if check and fr < margin:
        for t in removed: b.restore(t)
        raise Exception('%s: only %.3f mm free' % (net, fr))
    b.add_track(new, net, layer, w)
    print('  %s %s: %d -> %d segments, %.2f -> %.2f mm, w %.3f, spare clearance %.3f' % (net, layer, len(old)-1, len(new)-1,
          sum(dist(a, c) for a, c in zip(old, old[1:])), sum(dist(a, c) for a, c in zip(new, new[1:])), w, fr))
    return fr
def via_room(b, net, pt, vd, vh, skip=()):
    fld = Field(b, net, (pt[0]-2, pt[1]-2, pt[0]+2, pt[1]+2), skip=skip, vd=vd, vh=vh)
    return fld.via_free(pt)-vd/2
def probe(b, net, layer, a, c, w, step=0.01):
    """where a leg a-c of width w comes closest to other copper, and to what"""
    fld = Field(b, net, (min(a[0], c[0])-1.5, min(a[1], c[1])-1.5, max(a[0], c[0])+1.5, max(a[1], c[1])+1.5))
    n = max(1, int(dist(a, c)/step)); best = (9, None)
    for k in range(n+1):
        p = (a[0]+(c[0]-a[0])*k/n, a[1]+(c[1]-a[1])*k/n); v = fld.free(layer, p)
        if v < best[0]: best = (v, p)
    v, p = best; near = []
    for t in b.items:
        if t.GetNetname() == net: continue
        if t.GetClass() == 'PCB_VIA':
            d = dist(p, xy(t.GetPosition()))-un(t.GetWidth(pcbnew.F_Cu))/2
            if d < 0.4: near.append(('via', t.GetNetname(), xy(t.GetPosition()), round(d, 3)))
        elif b.B.GetLayerName(t.GetLayer()) == layer:
            d = seg_dist(p, xy(t.GetStart()), xy(t.GetEnd()))-un(t.GetWidth())/2
            if d < 0.4: near.append(('track', t.GetNetname(), xy(t.GetStart()), xy(t.GetEnd()), round(d, 3)))
    for pd in b.pads():
        if pd.GetNetname() != net and pd.IsOnLayer(LAY[layer]):
            c_ = xy(pd.GetPosition())
            if dist(c_, p) < 1.2: near.append(('pad', pd.GetParentFootprint().GetReference()+'.'+pd.GetNumber(), pd.GetNetname(), c_))
    print('  probe %s: spare %.3f at (%.4f,%.4f)' % (net, v-w/2, p[0], p[1]))
    for x in sorted(near, key=lambda x: str(x[-1]))[:8]: print('     ', x)
    return v-w/2
