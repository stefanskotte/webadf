#!/usr/bin/env python3
"""Places the ROM adapter from parts.json and writes rom-adapter.kicad_pcb, unrouted.
Run with KiCad's Python. Stage 2 (route_board.py) autoroutes it and pours the planes."""
import json
import math
import os
import shutil
import sys

sys.path.insert(0, '/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/lib/python3.9/site-packages')
import pcbnew

HERE = os.path.dirname(os.path.abspath(__file__))
PROJ = os.path.join(HERE, '..', 'rom-adapter')
LIB = os.path.join(HERE, '..', 'lib', 'wifirom.pretty')
STOCK = '/Applications/KiCad/KiCad.app/Contents/SharedSupport/footprints'

# Board geometry, mm. Socket centred on x=100; pin 1 at (92.38, 100.0).
X0, X1 = 91.4, 108.6      # 17.2 mm wide, so two fit side by side at the A1200's 17.60 mm estimate
Y0, Y1 = 98.6, 153.6      # 55 mm long
UX, UY = 100.0, 116.0     # RP2350B centre; rotated 180 so its regulator side faces the data pins

MM = pcbnew.FromMM


def V(x, y):
    return pcbnew.VECTOR2I(MM(x), MM(y))


# ref: (x, y, rotation). The first block mirrors Raspberry Pi's Minimal placement rotated 180
# degrees about U1: (dx, dy) -> (-dx, -dy), rotation + 180. Do not move these independently of U1.
def rel(dx, dy):
    return UX - dx, UY - dy


PLACE = {
    'U1': (UX, UY, 180),
    'C6': (*rel(3.0, -6.06), 180), 'C7': (*rel(3.0, -7.0), 180), 'L1': (*rel(3.0, -8.65), 180),
    'C9': (*rel(5.2, -6.5), 90), 'R3': (*rel(5.2, -8.35), 90),
    'Y1': (*rel(0.0, 14.0), 180), 'C3': (*rel(-1.375, 10.42), 0), 'C4': (*rel(1.595, 10.42), 180),
    'R2': (*rel(0.2, 8.305), 90), 'C10': (*rel(1.4, 8.3), 90), 'C13': (*rel(-1.3, 8.3), 90),
    # Everything else is ours.
    'J1': (100.0, 125.4, 0), 'J2': (100.0, 149.3, 0),
    'C12': (99.4, 122.2, 270), 'C14': (102.6, 122.2, 270), 'C15': (105.3, 122.2, 0), 'C11': (105.3, 123.2, 0),
    'C16': (105.6, 110.2, 90), 'C17': (103.2, 107.7, 90), 'C18': (94.5, 110.2, 90), 'C19': (94.3, 120.9, 0),
    'C8': (94.5, 107.7, 90),
    'U3': (102.0, 128.7, 0), 'C20': (105.4, 125.0, 0), 'R4': (96.6, 127.4, 0), 'R1': (96.6, 128.6, 0),
    'R5': (94.9, 100.3, 0), 'R6': (105.1, 100.3, 180), 'R7': (105.3, 124.1, 180), 'R9': (94.9, 130.5, 0),
    'U2': (102.8, 143.6, 0), 'C1': (105.2, 146.2, 0), 'C2': (105.3, 142.6, 90), 'C5': (100.1, 143.6, 90),
    'D1': (96.0, 143.2, 0), 'R8': (96.0, 141.8, 0),
}
PREFAN = [
    ('GND', 96.75, 147.96, 96.75, 149.0), ('GND', 97.75, 147.96, 97.75, 149.0),
    ('GND', 102.25, 147.96, 102.25, 149.0), ('GND', 103.25, 147.96, 103.25, 149.0),
    ('GND', 95.05, 150.64, 93.75, 150.64), ('GND', 104.95, 150.64, 106.25, 150.64),
    ('GND', 99.4, 122.675, 99.4, 123.4), ('GND', 102.6, 122.675, 102.6, 123.4),
    ('GND', 100.1, 143.125, 99.35, 143.1), ('GND', 101.6625, 143.6, 100.85, 143.6),
    ('GND', 105.675, 146.2, 106.3, 146.2),
]
TP_GRID = [(95.0 + 2.5 * c, 134.5 + 2.5 * r) for r in range(2) for c in range(4)]


def load_fp(fpid):
    lib, name = fpid.split(':')
    path = LIB if lib == 'wifirom' else f'{STOCK}/{lib}.pretty'
    fp = pcbnew.FootprintLoad(path, name)
    if fp is None:
        raise RuntimeError(f'missing footprint {fpid}')
    return fp


def main():
    parts = json.load(open(os.path.join(PROJ, 'parts.json')))
    b = pcbnew.BOARD()
    b.SetCopperLayerCount(4)
    ds = b.GetDesignSettings()
    ds.SetBoardThickness(MM(1.6))

    nets = {}
    def net(name):
        if name not in nets:
            n = pcbnew.NETINFO_ITEM(b, name)
            b.Add(n)
            nets[name] = n
        return nets[name]

    tp = iter(TP_GRID)
    for ref, p in sorted(parts.items()):
        fp = load_fp(p['footprint'])
        fp.SetParent(b)
        fp.SetReference(ref)
        fp.SetValue(p['value'])
        fp.SetFPIDAsString(p['footprint'])
        fp.SetPath(pcbnew.KIID_PATH(f"/{p['sid']}"))
        if ref.startswith('TP'):
            x, y = next(tp)
            rot = 0
        else:
            x, y, rot = PLACE[ref]
        fp.SetOrientationDegrees(rot)
        fp.SetPosition(V(x, y))
        fp.Reference().SetVisible(False)
        fp.Value().SetVisible(False)
        if p['dnp']:
            fp.SetDNP(True)
        for pad in fp.Pads():
            num = pad.GetNumber()
            if num in p['nets']:
                pad.SetNet(net(p['nets'][num]))
            elif num:
                pad.SetNet(pcbnew.NETINFO_ITEM(b, f'unconnected-{ref}-{num}', -1)) if False else None
        b.Add(fp)

    # Outline with a 0.5 mm corner chamfer so a corner cannot catch a neighbouring board.
    c = 0.5
    pts = [(X0 + c, Y0), (X1 - c, Y0), (X1, Y0 + c), (X1, Y1 - c), (X1 - c, Y1), (X0 + c, Y1), (X0, Y1 - c), (X0, Y0 + c)]
    for i, a in enumerate(pts):
        z = pts[(i + 1) % len(pts)]
        s = pcbnew.PCB_SHAPE(b)
        s.SetShape(pcbnew.SHAPE_T_SEGMENT)
        s.SetStart(V(*a))
        s.SetEnd(V(*z))
        s.SetLayer(pcbnew.Edge_Cuts)
        s.SetWidth(MM(0.05))
        b.Add(s)

    # Raspberry Pi's regulator copper, rotated with the chip and locked so the router leaves it alone.
    for t in json.load(open(os.path.join(HERE, 'rpi_regulator_copper.json'))):
        n = net({'VREG_AVDD': 'VREG_AVDD', 'VREG_LX': 'VREG_LX'}.get(t['net'], t['net']))
        sx, sy = rel(t['x1'], t['y1'])
        ex, ey = rel(t['x2'], t['y2'])
        if t['via']:
            v = pcbnew.PCB_VIA(b)
            v.SetPosition(V(sx, sy))
            v.SetDrill(MM(t['drill']))
            v.SetWidth(MM(t['w']))
            v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu)
            v.SetNet(n)
            v.SetLocked(True)
            b.Add(v)
        else:
            tr = pcbnew.PCB_TRACK(b)
            tr.SetStart(V(sx, sy))
            tr.SetEnd(V(ex, ey))
            tr.SetWidth(MM(t['w']))
            tr.SetLayer(pcbnew.F_Cu)
            tr.SetNet(n)
            tr.SetLocked(True)
            b.Add(tr)

    # The reference joins pin 63 to L1 with a narrow pour. A solid trace down its centre keeps that
    # joint made even when the pour's neck will not fill.
    for (ax, ay), (bx, by) in (((97.0, 120.9), (97.0, 123.45)), ((97.0, 123.45), (96.3, 124.15)), ((96.3, 124.15), (96.3, 124.65))):
        tr = pcbnew.PCB_TRACK(b)
        tr.SetStart(V(ax, ay))
        tr.SetEnd(V(bx, by))
        tr.SetWidth(MM(0.25))
        tr.SetLayer(pcbnew.F_Cu)
        tr.SetNet(net('VREG_LX'))
        tr.SetLocked(True)
        b.Add(tr)

    # Pads the router cannot fan out itself: tight FFC pins and caps right against the chip.
    # (net, pad x, pad y, via x, via y)
    for name, px, py, vx, vy in PREFAN:
        v = pcbnew.PCB_VIA(b)
        v.SetPosition(V(vx, vy))
        v.SetDrill(MM(0.25))
        v.SetWidth(MM(0.5))
        v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu)
        v.SetNet(net(name))
        v.SetLocked(True)
        b.Add(v)
        tr = pcbnew.PCB_TRACK(b)
        tr.SetStart(V(px, py))
        tr.SetEnd(V(vx, vy))
        tr.SetWidth(MM(0.2))
        tr.SetLayer(pcbnew.F_Cu)
        tr.SetNet(net(name))
        tr.SetLocked(True)
        b.Add(tr)

    for z in json.load(open(os.path.join(HERE, 'rpi_regulator_zones.json'))):
        if z['net'] == 'VBUS':
            continue
        zone = pcbnew.ZONE(b)
        zone.SetLayer(pcbnew.F_Cu)
        zone.SetNet(net(z['net']))
        zone.SetAssignedPriority(z['priority'] + 10)
        zone.SetMinThickness(MM(z['min']))
        zone.SetLocalClearance(MM(0.15))
        zone.SetPadConnection(pcbnew.ZONE_CONNECTION_FULL)
        ol = zone.Outline()
        ol.NewOutline()
        for dx, dy in z['pts']:
            ol.Append(*[MM(v) for v in rel(dx, dy)])
        b.Add(zone)

    out = os.path.join(PROJ, 'rom-adapter.kicad_pcb')
    pcbnew.SaveBoard(out, b)
    # SaveBoard rewrites the project with default rules, so put ours back afterwards.
    shutil.copy(os.path.join(HERE, 'adapter.kicad_pro.template'), os.path.join(PROJ, 'rom-adapter.kicad_pro'))
    print('saved', out, 'nets', len(nets))


if __name__ == '__main__':
    main()
