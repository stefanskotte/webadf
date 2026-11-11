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

def hide_fields(fp):
    """SetField makes new fields visible, which prints part numbers on the silkscreen. Keep only the reference."""
    n = 0
    for f in fp.GetFields():
        if not f.IsReference() and f.IsVisible():
            f.SetVisible(False)
            n += 1
    return n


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
    # C12 and C14 sit just clear of the QSPI fan-out and of D0's escape (pin 77).
    'C12': (99.25, 122.2, 270), 'C14': (102.15, 122.2, 270), 'C15': (105.3, 122.2, 0),
    # C11 sits above U1's right side, on the via that feeds DVDD pin 10, so pin 10 has a cap within 9 mm of copper.
    'C11': (104.86, 107.925, 90),
    'C16': (105.6, 110.2, 90), 'C17': (103.2, 107.7, 90), 'C18': (94.5, 110.2, 90), 'C19': (94.3, 120.9, 0),
    'C8': (94.5, 107.7, 90),
    # Flash and PSRAM are turned 90 degrees so their pins line up under U1's QSPI pins (see QSPI below).
    # U4 is offset 0.635 mm left of U3 so SD3/SCLK/SD0 run straight through U3's pin gaps into U4.
    'U3': (100.435, 129.0, 90), 'C20': (97.3, 126.0, 180), 'R4': (97.3, 132.6, 90), 'R1': (96.3, 132.6, 270),
    'R5': (94.9, 100.3, 0), 'R6': (105.1, 100.3, 180), 'R7': (105.3, 124.1, 180), 'R9': (94.9, 130.5, 0),
    'U2': (102.8, 144.0, 0), 'C1': (105.2, 146.2, 0), 'C2': (105.3, 142.6, 90), 'C5': (100.1, 143.6, 90),
    'D1': (96.0, 143.2, 0), 'R8': (96.0, 141.8, 0),
    'U4': (99.8, 138.45, 90), 'C21': (96.7, 135.4, 180), 'R10': (96.6, 140.4, 90),
}
PREFAN = [
    ('GND', 96.75, 147.96, 96.75, 149.0), ('GND', 97.75, 147.96, 97.75, 149.0),
    ('GND', 102.25, 147.96, 102.25, 149.0), ('GND', 103.25, 147.96, 103.25, 149.0),
    ('GND', 95.05, 150.64, 93.75, 150.64), ('GND', 104.95, 150.64, 106.25, 150.64),
    ('GND', 99.25, 122.675, 99.25, 123.45), ('GND', 102.15, 122.675, 102.15, 123.45),
    ('GND', 100.1, 143.125, 99.35, 143.1), ('GND', 101.6625, 144.0, 100.85, 144.0),
    ('GND', 105.675, 146.2, 106.3, 146.2),
    # A15 and nBYTE sit mid-row on U1's crowded left side. Left to the autorouter they end up walled in,
    # so reserve their escapes: A15 out towards the socket row, nBYTE into the ring inside the pads.
    ('A15', 95.1, 112.6, 93.95, 112.6), ('nBYTE', 95.1, 113.8, 95.95, 113.8),
    # A11 (pin 37) otherwise runs across under U1 on F.Cu and cuts DVDD pin 32 off from the rest of +1V1.
    ('A11', 97.4, 111.1, 97.4, 112.05),
    # Ground pads the router kept walling in: C18 next to the socket row, and C15, in the gap before the
    # socket's right-hand pins.
    ('GND', 94.5, 109.725, 93.75, 109.725),
    ('GND', 105.775, 122.2, 106.35, 122.7),
    # C11's pads: +1V1 onto the via DVDD pin 10 escapes to, GND to its own plane via.
    ('+1V1', 104.86, 108.4, 104.86, 109.07), ('GND', 104.86, 107.45, 104.75, 106.85),
    # Flash and PSRAM supply: each chip's ground pin and its decoupling cap get their own plane vias.
    ('GND', 102.34, 132.6, 102.34, 133.85), ('GND', 101.705, 140.925, 101.705, 139.6),
    ('GND', 96.825, 126.0, 96.825, 126.8), ('+3V3', 97.775, 126.0, 97.775, 126.8),
    ('GND', 96.225, 135.4, 96.225, 134.6), ('+3V3', 97.175, 135.4, 97.175, 134.6),
]
POWER_NETS = {'GND', '+3V3', '+1V1', '+5V'}
SIGNAL_W, POWER_W = 0.12, 0.3   # one width per class. Raspberry Pi use 0.15 on their roomier boards; this one needs 0.12

# QSPI, routed by hand. U1's QSPI pins run SD3, SCLK, SD0, SD2, SD1, SS left to right along its bottom edge.
# With U3 and U4 turned 90 degrees, their top rows read VCC, SD3, SCLK, SD0, so those three drop straight in
# on F.Cu, then carry on through the gaps in U3's bottom row to U4's top row: no vias at all.
# SD2, SD1 and SS cannot cross them on F.Cu, so each takes one small via under U1, runs round U3's right
# side on B.Cu, and comes up once under U3's bottom row. From there SD1 and SD2 continue on F.Cu through
# U4's top-row gaps to its bottom row.
QSPI_TRACKS = [
    # (net, layer, [points])
    ('QSPI_SD3', 'F.Cu', [(99.8, 120.9), (99.8, 126.6), (99.165, 127.235), (99.165, 135.975)]),
    ('QSPI_SCLK', 'F.Cu', [(100.2, 120.9), (100.2, 122.9), (101.07, 123.77), (101.07, 126.6),
                           (100.435, 127.235), (100.435, 135.975)]),
    ('QSPI_SD0', 'F.Cu', [(100.6, 120.9), (100.6, 122.85), (102.34, 124.59), (102.34, 126.6),
                          (101.705, 127.235), (101.705, 135.975)]),
    # Under-U1 escapes for the B.Cu group.
    ('QSPI_SD2', 'F.Cu', [(101.0, 120.9), (101.0, 119.9)]),
    ('QSPI_SD1', 'F.Cu', [(101.4, 120.9), (101.4, 119.3)]),
    ('QSPI_SS', 'F.Cu', [(101.8, 120.9), (101.8, 118.7)]),
    ('QSPI_SD2', 'B.Cu', [(101.0, 119.9), (103.0, 119.9), (103.3, 120.2), (103.3, 134.1), (103.0, 134.4),
                          (101.37, 134.4), (101.07, 134.1), (101.07, 133.85)]),
    ('QSPI_SD1', 'B.Cu', [(101.4, 119.3), (103.3, 119.3), (103.6, 119.6), (103.6, 134.4), (103.3, 134.7),
                          (100.1, 134.7), (99.8, 134.4), (99.8, 133.85)]),
    ('QSPI_SS', 'B.Cu', [(101.8, 118.7), (103.6, 118.7), (103.9, 119.0), (103.9, 134.7), (103.6, 135.0),
                         (98.83, 135.0), (98.53, 134.7), (98.53, 133.85)]),
    # Up at U3's bottom row: into the flash pads, and on to U4 for SD1/SD2.
    ('QSPI_SS', 'F.Cu', [(98.53, 133.85), (98.53, 132.6)]),
    ('QSPI_SD1', 'F.Cu', [(99.8, 132.6), (99.8, 139.29), (99.165, 139.925), (99.165, 140.925)]),
    ('QSPI_SD2', 'F.Cu', [(101.07, 132.6), (101.07, 139.29), (100.435, 139.925), (100.435, 140.925)]),
]
# DVDD pin 32 (and C10) would otherwise sit alone: Raspberry Pi join all DVDD pins with a 1.1 V pour under
# the chip, which leaves this board too little room to route. One track down the left of the ground pad to
# the pin 65 via does the same job. 0.15 mm, like Raspberry Pi's own DVDD stubs.
POWER_TRACKS = [('+1V1', 0.15, [(99.4, 111.1), (99.4, 112.9), (98.0, 114.3), (98.0, 117.9), (98.3, 118.2)])]
QSPI_VIAS = [   # (net, x, y, diameter, drill)
    ('QSPI_SD2', 101.0, 119.9, 0.45, 0.2), ('QSPI_SD1', 101.4, 119.3, 0.45, 0.2), ('QSPI_SS', 101.8, 118.7, 0.45, 0.2),
    ('QSPI_SD2', 101.07, 133.85, 0.5, 0.25), ('QSPI_SD1', 99.8, 133.85, 0.5, 0.25), ('QSPI_SS', 98.53, 133.85, 0.5, 0.25),
]
# Test points are bare pads, never assembled, so they go on the bottom, in a row along the bottom edge under
# the FFC. Anywhere further up they block the B.Cu detour the data lines take round the QSPI.
TP_PLACE = {'TP1': (95.0, 151.9), 'TP2': (97.0, 151.9), 'TP3': (99.0, 151.9),
            'TP6': (101.0, 151.9), 'TP7': (103.0, 151.9), 'TP8': (105.0, 151.9)}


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

    for ref, p in sorted(parts.items()):
        fp = load_fp(p['footprint'])
        fp.SetParent(b)
        fp.SetReference(ref)
        fp.SetValue(p['value'])
        fp.SetFPIDAsString(p['footprint'])
        fp.SetPath(pcbnew.KIID_PATH(f"/{p['sid']}"))
        if ref.startswith('TP'):
            x, y = TP_PLACE[ref]
            rot = 0
        else:
            x, y, rot = PLACE[ref]
        fp.SetOrientationDegrees(rot)
        fp.SetPosition(V(x, y))
        if ref.startswith('TP'):
            fp.Flip(fp.GetPosition(), pcbnew.FLIP_DIRECTION_LEFT_RIGHT)
        fp.Reference().SetVisible(False)
        fp.Value().SetVisible(False)
        # Set from the schematic every time: a library footprint can carry its own flags.
        fp.SetDNP(bool(p['dnp']))
        fp.SetExcludedFromBOM(not p.get('in_bom', True))
        for k, v in p['fields'].items():
            fp.SetField(k, v)
        hide_fields(fp)
        for pad in fp.Pads():
            num = pad.GetNumber()
            if num in p['nets']:
                pad.SetNet(net(p['nets'][num]))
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

    # Raspberry Pi's regulator and crystal copper, rotated with the chip and locked so the router leaves it
    # alone. The crystal file also carries their C10/C13 supply stubs and the crystal's ground vias.
    copper = []
    for name in ('rpi_regulator_copper.json', 'rpi_crystal_copper.json'):
        copper += json.load(open(os.path.join(HERE, name)))
    for t in copper:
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
            tr.SetLayer(pcbnew.B_Cu if t.get("layer") == "B.Cu" else pcbnew.F_Cu)
            tr.SetNet(n)
            tr.SetLocked(True)
            b.Add(tr)

    for name, layer, pts in QSPI_TRACKS:
        for (ax, ay), (bx, by) in zip(pts, pts[1:]):
            tr = pcbnew.PCB_TRACK(b)
            tr.SetStart(V(ax, ay))
            tr.SetEnd(V(bx, by))
            tr.SetWidth(MM(POWER_W if name in POWER_NETS else SIGNAL_W))
            tr.SetLayer(pcbnew.F_Cu if layer == 'F.Cu' else pcbnew.B_Cu)
            tr.SetNet(net(name))
            tr.SetLocked(True)
            b.Add(tr)
    for name, w, pts in POWER_TRACKS:
        for (ax, ay), (bx, by) in zip(pts, pts[1:]):
            tr = pcbnew.PCB_TRACK(b)
            tr.SetStart(V(ax, ay))
            tr.SetEnd(V(bx, by))
            tr.SetWidth(MM(w))
            tr.SetLayer(pcbnew.F_Cu)
            tr.SetNet(net(name))
            tr.SetLocked(True)
            b.Add(tr)
    for name, x, y, d, drill in QSPI_VIAS:
        v = pcbnew.PCB_VIA(b)
        v.SetPosition(V(x, y))
        v.SetDrill(MM(drill))
        v.SetWidth(MM(d))
        v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu)
        v.SetNet(net(name))
        v.SetLocked(True)
        b.Add(v)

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
    vias = set()
    for name, px, py, vx, vy in PREFAN:
        tr = pcbnew.PCB_TRACK(b)
        tr.SetStart(V(px, py))
        tr.SetEnd(V(vx, vy))
        tr.SetWidth(MM(POWER_W if name in POWER_NETS else SIGNAL_W))
        tr.SetLayer(pcbnew.F_Cu)
        tr.SetNet(net(name))
        tr.SetLocked(True)
        b.Add(tr)
        if (vx, vy) in vias:
            continue
        vias.add((vx, vy))
        v = pcbnew.PCB_VIA(b)
        v.SetPosition(V(vx, vy))
        v.SetDrill(MM(0.25))
        v.SetWidth(MM(0.5))
        v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu)
        v.SetNet(net(name))
        v.SetLocked(True)
        b.Add(v)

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
