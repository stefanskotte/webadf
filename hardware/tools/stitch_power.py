#!/usr/bin/env python3
"""After routing: tie any power pad the router left open to its plane with a short stub and via.
GND goes to the In1 plane, +3V3 to the In2 pour. Usage (KiCad Python): stitch_power.py <board> <drc report>"""
import math
import re
import sys

sys.path.insert(0, '/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/lib/python3.9/site-packages')
import pcbnew

MM, UM = pcbnew.FromMM, pcbnew.ToMM
board, report = sys.argv[1:3]
b = pcbnew.LoadBoard(board)
VIA_D, VIA_H, CLR = 0.5, 0.25, 0.11
EDGE = b.GetBoardEdgesBoundingBox()


def obstacles(net):
    out = []
    for t in b.GetTracks():
        same = t.GetNetname() == net
        if t.GetClass() == 'PCB_VIA':
            out.append(('c', UM(t.GetPosition().x), UM(t.GetPosition().y), UM(t.GetWidth()) / 2, same, None))
        else:
            out.append(('s', UM(t.GetStart().x), UM(t.GetStart().y), UM(t.GetWidth()) / 2, same,
                        (UM(t.GetEnd().x), UM(t.GetEnd().y), t.GetLayer())))
    for f in b.GetFootprints():
        for p in f.Pads():
            r = max(UM(p.GetSize().x), UM(p.GetSize().y)) / 2
            out.append(('p', UM(p.GetPosition().x), UM(p.GetPosition().y), r, p.GetNetname() == net, p.IsOnLayer(pcbnew.F_Cu)))
    return out


def seg_dist(px, py, ax, ay, bx, by):
    dx, dy = bx - ax, by - ay
    k = max(0, min(1, ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy or 1e-9)))
    return math.hypot(px - ax - k * dx, py - ay - k * dy)


def free_spot(x, y, net):
    obs = obstacles(net)
    best = None
    for rad in [0.45 + 0.1 * i for i in range(20)]:
        for a in range(0, 360, 15):
            vx, vy = x + rad * math.cos(math.radians(a)), y + rad * math.sin(math.radians(a))
            if not (UM(EDGE.GetLeft()) + 0.55 < vx < UM(EDGE.GetRight()) - 0.55 and UM(EDGE.GetTop()) + 0.55 < vy < UM(EDGE.GetBottom()) - 0.55):
                continue
            ok = True
            for kind, ox, oy, r, same, extra in obs:
                if same:
                    continue
                if kind == 's':
                    d = seg_dist(vx, vy, ox, oy, extra[0], extra[1])
                    stub = 9
                    if extra[2] == pcbnew.F_Cu:
                        # Sample along the existing track so a stub can never cross it.
                        stub = min(seg_dist(ox + (extra[0] - ox) * i / 30, oy + (extra[1] - oy) * i / 30, x, y, vx, vy)
                                   for i in range(31))
                    if d < r + VIA_D / 2 + CLR or stub < r + 0.06 + CLR:
                        ok = False
                else:
                    d = math.hypot(vx - ox, vy - oy)
                    if d < r + VIA_D / 2 + CLR:
                        ok = False
                    if (kind == 'c' or extra) and seg_dist(ox, oy, x, y, vx, vy) < r + 0.06 + CLR:
                        ok = False
                if not ok:
                    break
            if ok:
                return vx, vy
    return best


pads = {}
for f in b.GetFootprints():
    for p in f.Pads():
        pads[(f.GetReference(), p.GetNumber())] = p
done, failed = [], []
for ref, num in sorted(set(re.findall(r'Pad (\w+) \[(?:GND|\+3V3)\] of (\w+)', open(report).read()))):
    p = pads.get((num, ref))
    if p is None or not p.IsOnLayer(pcbnew.F_Cu) or p.GetAttribute() == pcbnew.PAD_ATTRIB_PTH:
        continue
    x, y = UM(p.GetPosition().x), UM(p.GetPosition().y)
    spot = free_spot(x, y, p.GetNetname())
    if not spot:
        failed.append(f'{num}.{ref}')
        continue
    v = pcbnew.PCB_VIA(b)
    v.SetPosition(pcbnew.VECTOR2I(MM(spot[0]), MM(spot[1])))
    v.SetDrill(MM(VIA_H))
    v.SetWidth(MM(VIA_D))
    v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu)
    v.SetNet(p.GetNet())
    b.Add(v)
    t = pcbnew.PCB_TRACK(b)
    t.SetStart(p.GetPosition())
    t.SetEnd(v.GetPosition())
    t.SetWidth(MM(0.12))
    t.SetLayer(pcbnew.F_Cu)
    t.SetNet(p.GetNet())
    b.Add(t)
    done.append(f'{num}.{ref}')
pcbnew.ZONE_FILLER(b).Fill(b.Zones())
b.Save(board)
print('stitched', len(done), 'failed', failed)
