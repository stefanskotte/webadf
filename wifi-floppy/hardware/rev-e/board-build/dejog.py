# dejog.py [rounds]: on the ROM-link nets only: take out jogs (a +45/-45 pair round a leg under 0.5 mm) by sliding a
# neighbouring straight run onto the other's line, and turn 90-degree corners into two 45-degree bends where the chamfer
# fits. Every change keeps its clearance (lib45.Field); rev C's copper is never touched. Board: $PCB.
import sys, os, math
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from lib45 import *
from chains import analyse
from slide import options, legs, forward
from newnets import NEW
from fix import in_reg
ALL = os.environ.get('ALL') == '1'          # every net (rev C's copper too), but never the regulator's pattern
JOG = 0.5
def score(pts):
    """(kinks + acute + off45 + reversals, jogs, 90s, short legs) of a polyline, trackgeom's way (no width merging)"""
    n = len(pts) - 1; bad = jog = n90 = 0
    A = [math.degrees(math.atan2(b[1] - a[1], b[0] - a[0])) for a, b in zip(pts, pts[1:])]
    Lg = [dist(a, b) for a, b in zip(pts, pts[1:])]
    for a in A:
        if min(a % 45, 45 - a % 45) > 0.5: bad += 1
    T = [((A[k] - A[k - 1] + 180) % 360) - 180 for k in range(1, n)]
    for t in T:
        at = abs(t)
        if at > 90.5 or not (at < 0.5 or abs(at - 45) < 0.5 or abs(at - 90) < 0.5): bad += 1
        elif abs(at - 90) < 0.5: n90 += 1
    for k in range(len(T) - 1):
        if abs(abs(T[k]) - 45) < 0.5 and abs(T[k] + T[k + 1]) < 0.5 and Lg[k + 1] < JOG: jog += 1
    return (bad, jog, n90)
def better(a, b): return (a[0], a[1], a[2]) < (b[0], b[1], b[2])
def room(b, net, L, pts, w, margin=0.002):
    xs = [p[0] for p in pts]; ys = [p[1] for p in pts]
    fld = Field(b, net, (min(xs) - 1.5, min(ys) - 1.5, max(xs) + 1.5, max(ys) + 1.5))
    return fld.path_free(L, pts) - w / 2 >= margin
def replace(b, G, i, j, new, net, L, w):
    for g_ in G[i:j]:
        for t in g_: b.remove(t)
    b.add_track(new, net, L, w)
def mitres(pts):
    """candidate chamfers for each 90-degree vertex: (k, new pts)"""
    n = len(pts) - 1
    for k in range(1, n):
        a, v, c = pts[k - 1], pts[k], pts[k + 1]
        ua = ((v[0] - a[0]) / dist(a, v), (v[1] - a[1]) / dist(a, v)); uc = ((c[0] - v[0]) / dist(v, c), (c[1] - v[1]) / dist(v, c))
        t = math.degrees(math.atan2(uc[1], uc[0]) - math.atan2(ua[1], ua[0])); t = (t + 180) % 360 - 180
        if abs(abs(t) - 90) > 0.5: continue
        room_a = dist(a, v) - (0.0 if k == 1 else 0.3); room_c = dist(v, c) - (0.0 if k == n - 1 else 0.3)
        for s in (0.6, 0.5, 0.4, 0.3, 0.25, 0.2, 0.15):
            if s > room_a or s > room_c: continue
            p1 = r4((v[0] - ua[0] * s, v[1] - ua[1] * s)); p2 = r4((v[0] + uc[0] * s, v[1] + uc[1] * s))
            yield k, pts[:k] + [p1, p2] + pts[k + 1:]
def run(b, verbose=True):
    chains, fl = analyse(b, b.path)
    done = 0
    for c in chains:
        if (not ALL and c['net'] not in NEW) or in_reg(c): continue
        pts, G = legs(c['pts'], c['tracks']); L = c['layer']; net = c['net']
        w = min(round(un(t.GetWidth()), 4) for t in c['tracks'])
        s0 = score(pts); n = len(pts) - 1
        if s0 == (0, 0, 0): continue
        cands = []
        D = [dir_of(a, b_) for a, b_ in zip(pts, pts[1:])]
        for k in range(1, n - 1):
            if dist(pts[k], pts[k + 1]) < JOG and D[k - 1] is not None and D[k - 1] == D[k + 1]:
                for i, j, new, label in options(pts, k):
                    new = [new[0], r4(new[1]), new[2]]
                    if forward(*new): cands.append((i, j, new, 'jog ' + label))
        for k, cand in mitres(pts):
            cands.append((None, None, cand, 'mitre'))
        for i, j, new, label in cands:
            full = tidy(pts[:i] + new + pts[j + 1:]) if i is not None else tidy(new)
            if not check_pts(full): continue
            s1 = score(full)
            if not better(s1, s0): continue
            if not room(b, net, L, full, w): continue
            replace(b, G, 0, len(G), full, net, L, w)
            if verbose: print('  %s %s %s: %s -> %s' % (net, L, label, s0, s1))
            done += 1
            break
    return done
if __name__ == '__main__':
    b = Board()
    for rnd in range(int(sys.argv[1]) if len(sys.argv) > 1 else 20):
        n = run(b)
        b.save()
        print('round', rnd, 'changed', n, flush=True)
        if not n: break
