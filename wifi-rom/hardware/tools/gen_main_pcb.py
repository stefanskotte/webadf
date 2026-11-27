#!/usr/bin/env python3
"""Places the main board (Pico 2 W carrier) from parts.json and writes main-board.kicad_pcb, unrouted.
Run with KiCad's Python. route_main.sh routes it and pours ground on both layers.

Layout: the Pico sits in the middle with its USB end flush with the top edge, so it can still be
plugged in, and its antenna end flush with the bottom edge. The two FFC ports are on the left, cable
entering from the left edge, each level with the eight Pico pins it uses. Power, the Amiga reset and
the presence dividers are on the right, next to VSYS, GP20/21 and GP26/27.
"""
import json
import os
import shutil
import sys

sys.path.insert(0, '/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/lib/python3.9/site-packages')
import pcbnew

HERE = os.path.dirname(os.path.abspath(__file__))
PROJ = os.path.join(HERE, '..', 'main-board')
LIB = os.path.join(HERE, '..', 'lib', 'wifirom.pretty')
STOCK = '/Applications/KiCad/KiCad.app/Contents/SharedSupport/footprints'
MM = pcbnew.FromMM

PX, PY = 130.0, 100.0              # Pico centre; its board is 21 x 51 mm
X0, X1 = 104.0, 152.0              # 48 mm wide
Y0, Y1 = PY - 25.5, PY + 25.5      # flush with the Pico's ends
# Raspberry Pi asks for no copper or board under the antenna (the last 8 mm of the Pico, between the pad rows).
# A notch open to the bottom edge clears it while keeping every castellated pad supported. Grounded copper
# along the sides of the antenna helps its bandwidth, so the pour is allowed right up to the notch.
NOTCH = (PX - 6.0, PY + 17.0, PX + 6.0, Y1)


def pico_pin_y(pin):
    """y of a Pico castellated pin; pins 1-20 run down the left, 21-40 up the right."""
    return PY - 24.13 + 2.54 * ((pin - 1) if pin <= 20 else (40 - pin))


# Series resistors sit in a column level with the Pico pin each one feeds. Pad 1 (Pico side) faces right.
R_COL = 115.5
SERIES_PIN = [2, 4, 5, 6, 7, 9, 10, 12, 14, 15, 16, 17, 19, 20]   # R1-R14 -> GP1-7, GP9-15
PLACE = {
    'A1': (PX, PY, 0),
    'J1': (108.3, 87.3, 270), 'J2': (108.3, 112.0, 270),       # rotated so the cable enters from the left edge
    'C1': (112.0, 81.0, 90), 'C2': (112.0, 105.2, 90),
    'D1': (146.5, 78.6, 0), 'D2': (146.5, 81.6, 0), 'C3': (143.5, 84.6, 90),
    'R17': (144.5, 93.6, 180), 'R18': (144.5, 95.0, 180), 'R15': (144.5, 98.3, 180), 'R16': (144.5, 99.7, 180),
    'R20': (144.5, 103.0, 180), 'J3': (148.5, 108.5, 90), 'Q1': (144.0, 112.5, 0), 'R19': (144.5, 116.0, 180),
}
for i, pin in enumerate(SERIES_PIN):
    PLACE[f'R{i + 1}'] = (R_COL, min(pico_pin_y(pin), Y1 - 1.9), 180)
# RUN pull-ups take the two free rows of that column, level with GP0 (pin 1) and GP8 (pin 11). Pad 1 (RUN) faces right.
PLACE['R21'] = (R_COL, pico_pin_y(1), 180)
PLACE['R22'] = (R_COL, pico_pin_y(11), 180)
HOLES = [(148.5, 87.5), (148.0, 121.5), (107.0, 99.7)]   # M2.5, board-only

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


def load_fp(fpid):
    lib, name = fpid.split(':')
    path = LIB if lib == 'wifirom' else f'{STOCK}/{lib}.pretty'
    fp = pcbnew.FootprintLoad(path, name)
    if fp is None:
        raise RuntimeError(f'missing footprint {fpid}')
    return fp


def edge(b, a, z):
    s = pcbnew.PCB_SHAPE(b)
    s.SetShape(pcbnew.SHAPE_T_SEGMENT)
    s.SetStart(V(*a))
    s.SetEnd(V(*z))
    s.SetLayer(pcbnew.Edge_Cuts)
    s.SetWidth(MM(0.05))
    b.Add(s)


def main():
    parts = json.load(open(os.path.join(PROJ, 'parts.json')))
    b = pcbnew.BOARD()
    b.SetCopperLayerCount(2)
    b.GetDesignSettings().SetBoardThickness(MM(1.6))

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
        x, y, rot = PLACE[ref]
        fp.SetOrientationDegrees(rot)
        fp.SetPosition(V(x, y))
        if ref != 'A1':
            fp.Reference().SetVisible(False)
        fp.Value().SetVisible(False)
        fp.SetDNP(bool(p['dnp']))
        fp.SetExcludedFromBOM(not p.get('in_bom', True))
        for k, v in list(p['fields'].items()) + [('Datasheet', ''), ('Description', '')]:
            fp.SetField(k, v)
        if ref == 'A1':
            # KiCad's Pico W footprint puts paste layers in its RF keep-outs, and its own end pads' paste
            # pokes 0.2 mm into them. Paste is not copper, so the keep-outs only need the copper layers.
            for z in fp.Zones():
                ls = z.GetLayerSet()
                ls.RemoveLayer(pcbnew.F_Paste)
                ls.RemoveLayer(pcbnew.B_Paste)
                z.SetLayerSet(ls)
            # The footprint also pastes the pads under the Pico's own test points (USB, BOOTSEL, SWD).
            # They carry no net here, so leave them unsoldered rather than tying the Pico's test points to stray copper.
            for pad in fp.Pads():
                if not pad.GetNumber().isdigit() and pad.GetNumber():
                    ls = pad.GetLayerSet()
                    ls.RemoveLayer(pcbnew.F_Paste)
                    pad.SetLayerSet(ls)
        hide_fields(fp)
        for pad in fp.Pads():
            num = pad.GetNumber()
            if num in p['nets']:
                pad.SetNet(net(p['nets'][num]))
        b.Add(fp)

    for i, (x, y) in enumerate(HOLES):
        fp = load_fp('wifirom:none_mh_npth_fd2p75mm_sm3p15mm_ko6mm')
        fp.SetParent(b)
        fp.SetReference(f'H{i + 1}')
        fp.SetPosition(V(x, y))
        fp.SetBoardOnly(True)
        fp.SetExcludedFromBOM(True)
        fp.SetExcludedFromPosFiles(True)
        fp.Reference().SetVisible(False)
        fp.Value().SetVisible(False)
        b.Add(fp)

    # Outline: 1 mm corner chamfers and the antenna notch in the bottom edge.
    c = 1.0
    nx0, ny0, nx1, _ = NOTCH
    pts = [(X0 + c, Y0), (X1 - c, Y0), (X1, Y0 + c), (X1, Y1 - c), (X1 - c, Y1),
           (nx1, Y1), (nx1, ny0), (nx0, ny0), (nx0, Y1),
           (X0 + c, Y1), (X0, Y1 - c), (X0, Y0 + c)]
    for i, a in enumerate(pts):
        edge(b, a, pts[(i + 1) % len(pts)])

    out = os.path.join(PROJ, 'main-board.kicad_pcb')
    pcbnew.SaveBoard(out, b)
    # SaveBoard rewrites the project with default rules, so put ours back afterwards.
    shutil.copy(os.path.join(HERE, 'main.kicad_pro.template'), os.path.join(PROJ, 'main-board.kicad_pro'))
    print('saved', out, 'nets', len(nets))


if __name__ == '__main__':
    main()
