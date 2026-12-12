# chains.py: nets as chains between anchors; which chains carry a check45 flag
from lib import *
import collections, json, subprocess
W = os.path.dirname(PCB)
def K(p): return (round(p[0], 4), round(p[1], 4))
def flags(path=PCB):
    r = subprocess.run(['python3', W+'/check45.py', path, '--json'], capture_output=True, text=True)
    return json.loads(r.stdout)
class Net:
    pass
def analyse(b, path=PCB):
    fl = flags(path)['flags']
    fset = collections.defaultdict(list)
    for f in fl: fset[(f['layer'], f['net'], K(f['at']))].append(f)
    vias = collections.defaultdict(list)
    for v in b.vias(): vias[K(xy(v.GetPosition()))].append(v)
    padsby = collections.defaultdict(list)
    for p in b.pads(): padsby[p.GetNetname()].append(p)
    adj = collections.defaultdict(list)   # (layer, net, pt) -> [track]
    for t in b.tracks():
        L = b.B.GetLayerName(t.GetLayer()); n = t.GetNetname()
        adj[(L, n, K(xy(t.GetStart())))].append(t); adj[(L, n, K(xy(t.GetEnd())))].append(t)
    def anchor(k):
        L, n, p = k
        if p in vias: return 'via'
        for pd in padsby[n]:
            if pd.IsOnLayer(LAY[L]) and pd.HitTest(P(*p)):
                c = xy(pd.GetPosition())
                if dist(c, p) < 0.002: return 'pad:%s.%s' % (pd.GetParentFootprint().GetReference(), pd.GetNumber())
                if len(adj[k]) == 1: return 'padoff:%s.%s' % (pd.GetParentFootprint().GetReference(), pd.GetNumber())
        if len(adj[k]) >= 3: return 'T'
        if len(adj[k]) == 1: return 'end'
        return None
    anc = {k: anchor(k) for k in adj}
    b.adj = adj; b.anc = anc; b.viasat = vias
    seen = set(); chains = []
    for k, a in anc.items():
        if not a: continue
        for t in adj[k]:
            if id(t) in seen: continue
            ch = [t]; seen.add(id(t)); pts = [k[2]]; cur = k
            while True:
                t = ch[-1]; s, e = K(xy(t.GetStart())), K(xy(t.GetEnd()))
                nxt = e if s == cur[2] else s
                pts.append(nxt); cur = (k[0], k[1], nxt)
                if anc[cur]: break
                o = [x for x in adj[cur] if id(x) not in seen]
                if not o: break
                ch.append(o[0]); seen.add(id(o[0]))
            chains.append(dict(layer=k[0], net=k[1], tracks=ch, pts=pts, a=a, b=anc[cur]))
    # loops without anchors ignored
    for c in chains:
        c['flags'] = []
        for p in c['pts']:
            for f in fset.get((c['layer'], c['net'], p), []):
                if f not in c['flags']: c['flags'].append(f)
        c['len'] = sum(dist(a, b_) for a, b_ in zip(c['pts'], c['pts'][1:]))
        c['w'] = sorted(set(round(un(t.GetWidth()), 4) for t in c['tracks']))
    return chains, fl
if __name__ == '__main__':
    b = Board(sys.argv[1]) if len(sys.argv) > 1 else Board()
    chains, fl = analyse(b, b.path)
    tot = sum(c['len'] for c in chains); print('chains', len(chains), 'len %.1f' % tot, 'flags', len(fl))
    bad = [c for c in chains if c['flags']]
    print('flagged chains', len(bad))
    cov = set()
    for c in sorted(bad, key=lambda c: (c['net'], c['pts'][0])):
        for f in c['flags']: cov.add((f['kind'], f['layer'], f['net'], tuple(f['at']), f['detail']))
        print(f"{c['net']:16} {c['layer']} {c['a']:14} -> {c['b']:14} n{len(c['tracks'])} L{c['len']:.2f} w{c['w']} {collections.Counter(f['kind'] for f in c['flags'])}")
        print('     ', ' '.join('(%.4f,%.4f)' % p for p in c['pts']))
    print('flags covered', len(cov), 'of', len(fl))
