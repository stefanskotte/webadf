"""board_sexp.py: pads and courtyards out of a .kicad_pcb in plain Python (no pcbnew), for check45.py and check_ports.py."""
import math, re

TOK = re.compile(r'"(?:[^"\\]|\\.)*"|[()]|[^\s()]+')

def parse(text):
    """the s-expression as nested lists of strings"""
    stack, cur = [], []
    for m in TOK.finditer(text):
        t = m.group(0)
        if t == '(': stack.append(cur); cur = []
        elif t == ')': done = cur; cur = stack.pop(); cur.append(done)
        else: cur.append(t[1:-1] if t[0] == '"' else t)
    return cur[0]

def kids(n, name): return [c for c in n if isinstance(c, list) and c and c[0] == name]
def kid(n, name): return next(iter(kids(n, name)), None)
def nums(n): return [float(x) for x in n[1:] if re.fullmatch(r'-?[\d.]+', x)]

def rot(p, deg):
    """a footprint-frame point on the board: KiCad angles are counter-clockwise with y down"""
    a = math.radians(deg)
    return (p[0] * math.cos(a) + p[1] * math.sin(a), -p[0] * math.sin(a) + p[1] * math.cos(a))

def footprints(path):
    out = []
    for f in kids(parse(open(path).read()), 'footprint'):
        at = nums(kid(f, 'at')) + [0.0]; fx, fy, fr = at[:3]
        place = lambda p: (fx + rot(p, fr)[0], fy + rot(p, fr)[1])
        ref = next((p[2] for p in kids(f, 'property') if p[1] == 'Reference'), '?')
        pads = []
        for p in kids(f, 'pad'):
            pa = nums(kid(p, 'at')) + [0.0]; net = kid(p, 'net'); rr = kid(p, 'roundrect_rratio')
            w, h = nums(kid(p, 'size'))[:2]
            r = {'circle': 0.5, 'oval': 0.5, 'roundrect': float(rr[1]) if rr else 0.0}.get(p[3], 0.0) * min(w, h)
            pads.append(dict(ref=ref, num=p[1], at=place(pa[:2]), rot=pa[2], size=(w, h), r=r, net=net[-1] if net else '',
                             layers=kid(p, 'layers')[1:]))
        pts = []
        for g in f:
            if isinstance(g, list) and g[0] in ('fp_line', 'fp_rect', 'fp_poly', 'fp_circle', 'fp_arc') and kid(g, 'layer') and kid(g, 'layer')[1].endswith('.CrtYd'):
                if g[0] == 'fp_circle':
                    c, e = nums(kid(g, 'center')), nums(kid(g, 'end')); R = math.dist(c, e)
                    pts += [(c[0] - R, c[1] - R), (c[0] + R, c[1] + R), (c[0] - R, c[1] + R), (c[0] + R, c[1] - R)]
                elif g[0] == 'fp_poly': pts += [tuple(nums(x)) for x in kids(kid(g, 'pts'), 'xy')]
                else:
                    P = [nums(kid(g, k)) for k in ('start', 'mid', 'end') if kid(g, k)]; pts += [tuple(p) for p in P]
                    if g[0] == 'fp_rect': pts += [(P[0][0], P[1][1]), (P[1][0], P[0][1])]
        q = [place(p) for p in pts]
        box = (min(p[0] for p in q), min(p[1] for p in q), max(p[0] for p in q), max(p[1] for p in q)) if q else None
        out.append(dict(ref=ref, layer=kid(f, 'layer')[1], at=(fx, fy), pads=pads, box=box))
    return out

def in_pad(pad, layer, p, tol=0.001):
    """p is on the pad's copper on this layer (rounded corners respected)"""
    if not any(l in (layer, '*.Cu') or l == 'F&B.Cu' and layer in ('F.Cu', 'B.Cu') for l in pad['layers']): return False
    x, y = rot((p[0] - pad['at'][0], p[1] - pad['at'][1]), -pad['rot'])
    dx, dy = abs(x) - (pad['size'][0] / 2 - pad['r']), abs(y) - (pad['size'][1] / 2 - pad['r'])
    return math.hypot(max(dx, 0), max(dy, 0)) + min(max(dx, dy), 0) <= pad['r'] + tol
