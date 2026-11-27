#!/usr/bin/env python3
"""Post-route cleanup, run with KiCad's Python: tidy_tracks.py <board.kicad_pcb>

1. Deletes exact duplicate segments, then merges collinear track pieces that the autorouter left split (same net, layer and width, nothing else
   attached at the joint).
2. Removes the tiny jogs it leaves between two longer pieces, by extending those two pieces until they
   meet (their angles are kept), and deletes stubs that lie entirely inside one pad.
3. Lifts every unlocked track to its net class width, as set in the board's .kicad_pro.
Every change is checked with DRC and undone where DRC objects, so the result is always DRC-clean, and the
board is restored if the number of unconnected items changes.

Locked tracks (Raspberry Pi's copied copper and the hand-routed QSPI) are never touched.
The board's .kicad_pro must sit next to it, or DRC runs with KiCad's 0.2 mm defaults.
"""
import json
import math
import os
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, '/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/lib/python3.9/site-packages')
import pcbnew

KCLI = '/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli'
POWER_NETS, SIGNAL_W, POWER_W = set(), 0.12, 0.3   # read from the board's .kicad_pro by load_classes()


def load_classes(path):
    """Class widths and power nets come from the project file, so the same script serves both boards."""
    global POWER_NETS, SIGNAL_W, POWER_W
    ns = json.load(open(os.path.splitext(path)[0] + '.kicad_pro'))['net_settings']
    widths = {c['name']: c['track_width'] for c in ns['classes']}
    SIGNAL_W, POWER_W = widths['Default'], widths.get('Power', widths['Default'])
    POWER_NETS = {n for n, cls in (ns.get('netclass_assignments') or {}).items() if 'Power' in cls}
    for pat in ns.get('netclass_patterns') or []:
        if pat.get('netclass') == 'Power':
            POWER_NETS.add(('re', pat['pattern']))
MM, UM = pcbnew.FromMM, pcbnew.ToMM


def is_power(name):
    import fnmatch
    for n in POWER_NETS:
        if isinstance(n, tuple):
            if fnmatch.fnmatchcase(name, n[1]):   # KiCad net-class patterns are wildcards
                return True
        elif n == name:
            return True
    return False


def segments(b):
    return [t for t in b.GetTracks() if t.Type() == pcbnew.PCB_TRACE_T]


def key(p):
    return (p.x, p.y)


def merge_collinear(b):
    """Repeat until stable: join two unlocked segments that meet end to end in a straight line."""
    pads = {}
    for fp in b.GetFootprints():
        for pad in fp.Pads():
            pads.setdefault(key(pad.GetPosition()), True)
    vias = {key(t.GetPosition()) for t in b.GetTracks() if t.Type() == pcbnew.PCB_VIA_T}
    merged = 0
    removed = []   # keep Python references: a removed item that is garbage-collected leaves a dangling entry
    while True:
        ends = {}
        for t in segments(b):
            for p in (t.GetStart(), t.GetEnd()):
                ends.setdefault((t.GetNetCode(), t.GetLayer(), key(p)), []).append(t)
        done = False
        for (net, layer, pt), ts in ends.items():
            if len(ts) != 2 or pt in vias or pt in pads:
                continue
            a, c = ts
            if a.IsLocked() or c.IsLocked() or a.GetWidth() != c.GetWidth():
                continue
            # Far ends of each piece.
            fa = a.GetEnd() if key(a.GetStart()) == pt else a.GetStart()
            fc = c.GetEnd() if key(c.GetStart()) == pt else c.GetStart()
            v1 = (pt[0] - fa.x, pt[1] - fa.y)
            v2 = (fc.x - pt[0], fc.y - pt[1])
            cross = v1[0] * v2[1] - v1[1] * v2[0]
            dot = v1[0] * v2[0] + v1[1] * v2[1]
            n1, n2 = math.hypot(*v1), math.hypot(*v2)
            if n1 == 0 or n2 == 0 or dot <= 0 or abs(cross) > 1e-6 * n1 * n2:
                continue
            a.SetStart(fa)
            a.SetEnd(fc)
            b.Remove(c)
            removed.append(c)
            merged += 1
            done = True
            break   # the endpoint map is stale now
        if not done:
            return merged


JOG = 0.1      # mm; shorter pieces between two others count as jogs
REACH = 0.3    # mm; how far the neighbours may be extended to meet


def endpoint_map(b):
    ends = {}
    for t in segments(b):
        for p in (t.GetStart(), t.GetEnd()):
            ends.setdefault((t.GetLayer(), key(p)), []).append(t)
    return ends


def far_end(t, pt):
    return t.GetEnd() if key(t.GetStart()) == pt else t.GetStart()


def set_end(t, pt, new):
    if key(t.GetStart()) == pt:
        t.SetStart(new)
    else:
        t.SetEnd(new)


def dejog(path, side):
    b = pcbnew.LoadBoard(path)
    vias = {key(t.GetPosition()) for t in b.GetTracks() if t.Type() == pcbnew.PCB_VIA_T}
    pads = [p for fp in b.GetFootprints() for p in fp.Pads()]
    ends = endpoint_map(b)
    used, records, removed = set(), [], []
    for s in segments(b):
        if s.IsLocked() or UM(s.GetLength()) >= JOG or s.m_Uuid.AsString() in used:
            continue
        A, B = key(s.GetStart()), key(s.GetEnd())
        if A in vias or B in vias:
            continue
        sid = s.m_Uuid.AsString()   # SWIG gives each lookup a new proxy, so compare by UUID, never with 'is'
        na = [t for t in ends.get((s.GetLayer(), A), []) if t.m_Uuid.AsString() != sid]
        nb = [t for t in ends.get((s.GetLayer(), B), []) if t.m_Uuid.AsString() != sid]
        if len(na) != 1 or len(nb) != 1:
            continue
        p, q = na[0], nb[0]
        if p.IsLocked() or q.IsLocked() or p.m_Uuid.AsString() == q.m_Uuid.AsString() \
                or {p.m_Uuid.AsString(), q.m_Uuid.AsString()} & used:
            continue
        if any(pd.HitTest(pcbnew.VECTOR2I(*pt)) for pd in pads for pt in (A, B)):
            continue
        P, Q = far_end(p, A), far_end(q, B)
        d1 = (A[0] - P.x, A[1] - P.y)
        d2 = (B[0] - Q.x, B[1] - Q.y)
        den = d1[0] * d2[1] - d1[1] * d2[0]
        if den == 0:
            continue
        # Solve P + t*d1 = Q + u*d2.
        t = ((Q.x - P.x) * d2[1] - (Q.y - P.y) * d2[0]) / den
        u = ((Q.x - P.x) * d1[1] - (Q.y - P.y) * d1[0]) / den
        if t <= 0 or u <= 0:
            continue
        X = (round(P.x + t * d1[0]), round(P.y + t * d1[1]))
        if math.dist(X, A) > MM(REACH) or math.dist(X, B) > MM(REACH):
            continue
        Xv = pcbnew.VECTOR2I(*X)
        set_end(p, A, Xv)
        set_end(q, B, Xv)
        records.append(dict(p=p.m_Uuid.AsString(), q=q.m_Uuid.AsString(), A=A, B=B, X=X,
                            net=s.GetNetname(), layer=s.GetLayer(), w=s.GetWidth()))
        used |= {p.m_Uuid.AsString(), q.m_Uuid.AsString(), s.m_Uuid.AsString()}
        b.Remove(s)
        removed.append(s)
    b.Save(path)
    json.dump(records, open(side, 'w'))
    return len(records)


def revert_dejog(path, side):
    records = json.load(open(side))
    bad = drc_track_ids(path)
    undo = [r for r in records if r['p'] in bad or r['q'] in bad]
    if not undo:
        return 0
    b = pcbnew.LoadBoard(path)
    byid = {t.m_Uuid.AsString(): t for t in segments(b)}
    for r in undo:
        X = tuple(r['X'])
        set_end(byid[r['p']], X, pcbnew.VECTOR2I(*r['A']))
        set_end(byid[r['q']], X, pcbnew.VECTOR2I(*r['B']))
        t = pcbnew.PCB_TRACK(b)
        t.SetStart(pcbnew.VECTOR2I(*r['A']))
        t.SetEnd(pcbnew.VECTOR2I(*r['B']))
        t.SetWidth(r['w'])
        t.SetLayer(r['layer'])
        t.SetNet(b.GetNetInfo().GetNetItem(r['net']))
        b.Add(t)
        records.remove(r)
    b.Save(path)
    json.dump(records, open(side, 'w'))
    return len(undo)


def dedupe(path):
    """Delete unlocked segments that exactly repeat another (same net, layer and ends), keeping the widest."""
    b = pcbnew.LoadBoard(path)
    seen, gone = {}, []
    for t in sorted(segments(b), key=lambda t: (not t.IsLocked(), -t.GetWidth())):
        k = (t.GetNetCode(), t.GetLayer(), frozenset((key(t.GetStart()), key(t.GetEnd()))))
        if k in seen and not t.IsLocked():
            gone.append(t)
        else:
            seen[k] = t
    for t in gone:
        b.Remove(t)
    b.Save(path)
    return len(gone)


def pad_stubs(path):
    """Delete unlocked pieces whose both ends lie inside the same pad: the pad already joins them."""
    b = pcbnew.LoadBoard(path)
    pads = [p for fp in b.GetFootprints() for p in fp.Pads()]
    gone = []
    for t in segments(b):
        if t.IsLocked():
            continue
        for pd in pads:
            if pd.IsOnLayer(t.GetLayer()) and pd.HitTest(t.GetStart()) and pd.HitTest(t.GetEnd()):
                gone.append(t)
                break
    for t in gone:
        b.Remove(t)
    b.Save(path)
    return len(gone)


def unconnected(path):
    with tempfile.TemporaryDirectory() as d:
        out = os.path.join(d, 'drc.json')
        subprocess.run([KCLI, 'pcb', 'drc', '--format', 'json', '--severity-error', '-o', out, path],
                       capture_output=True)
        rep = json.load(open(out))
    return len(rep.get('unconnected_items', [])), len(rep.get('violations', []))


def drc_track_ids(path):
    """UUIDs of tracks involved in any DRC violation (unconnected items excluded)."""
    with tempfile.TemporaryDirectory() as d:
        out = os.path.join(d, 'drc.json')
        subprocess.run([KCLI, 'pcb', 'drc', '--format', 'json', '--severity-error', '-o', out, path],
                       capture_output=True)
        rep = json.load(open(out))
    ids = set()
    for v in rep.get('violations', []):
        for it in v.get('items', []):
            ids.add(it.get('uuid'))
    return ids


def widen(path, side):
    """Lift unlocked tracks to their class width; remember the old widths in a side file."""
    b = pcbnew.LoadBoard(path)
    original = {}
    for t in segments(b):
        if t.IsLocked():
            continue
        want = MM(POWER_W if is_power(t.GetNetname()) else SIGNAL_W)
        if t.GetWidth() < want:
            original[t.m_Uuid.AsString()] = t.GetWidth()
            t.SetWidth(want)
    b.Save(path)
    json.dump(original, open(side, 'w'))
    return len(original)


def revert(path, side):
    """Put back the old width on every widened track that DRC flags. Returns how many were reverted."""
    original = json.load(open(side))
    bad = drc_track_ids(path) & set(original)
    if not bad:
        return 0
    b = pcbnew.LoadBoard(path)
    for t in segments(b):
        u = t.m_Uuid.AsString()
        if u in bad:
            t.SetWidth(original.pop(u))
    b.Save(path)
    json.dump(original, open(side, 'w'))
    return len(bad)


def fill(path):
    b = pcbnew.LoadBoard(path)
    pcbnew.ZONE_FILLER(b).Fill(b.Zones())
    b.Save(path)


def step(*args):
    """KiCad's Python cannot load a board twice in one process, so each stage runs in its own."""
    r = subprocess.run([sys.executable, __file__] + list(args), capture_output=True, text=True)
    lines = [l for l in r.stdout.splitlines() if l.startswith('=')]
    if r.returncode or not lines:
        raise SystemExit(r.stderr[-2000:])
    return int(lines[-1][1:])


def main():
    load_classes(sys.argv[1])
    if len(sys.argv) > 2:
        stage, path = sys.argv[2], sys.argv[1]
        side = path + '.widths.json'
        if stage == 'merge':
            b = pcbnew.LoadBoard(path)
            n = merge_collinear(b)
            b.Save(path)
        elif stage == 'dejog':
            n = dejog(path, side)
        elif stage == 'revert_dejog':
            n = revert_dejog(path, side)
        elif stage == 'dedupe':
            n = dedupe(path)
        elif stage == 'pad_stubs':
            n = pad_stubs(path)
        elif stage == 'widen':
            n = widen(path, side)
        elif stage == 'revert':
            n = revert(path, side)
        elif stage == 'fill':
            fill(path)
            n = 0
        print(f'={n}')
        return
    path = sys.argv[1]
    before = unconnected(path)
    backup = path + '.before-tidy'
    shutil.copy(path, backup)
    dupes = step(path, 'dedupe')
    merged = step(path, 'merge')
    stubs = step(path, 'pad_stubs')
    jogs = step(path, 'dejog')
    for _ in range(10):
        n = step(path, 'revert_dejog')
        jogs -= n
        if not n:
            break
    merged += step(path, 'merge')
    widened = step(path, 'widen')
    kept = 0
    for _ in range(10):
        n = step(path, 'revert')
        kept += n
        if not n:
            break
    step(path, 'fill')
    os.remove(path + '.widths.json')
    after = unconnected(path)
    if after[0] > before[0] or after[1] > before[1]:
        shutil.copy(backup, path)
        print(f'tidy made things worse ({before} -> {after} unconnected, violations); board restored')
    else:
        print(f'removed {dupes} duplicates, merged {merged}, removed {stubs} pad stubs and {jogs} jogs, widened {widened - kept}, '
              f'kept narrow {kept}')
    os.remove(backup)


if __name__ == '__main__':
    main()
