#!/usr/bin/env python3
"""Generates lwb-adapter.kicad_pcb from lwb-adapter.kicad_sch: outline, parts, nets and the ground pours, unrouted.
Run with KiCad's Python. The routing is done by hand on top of this (.bench/lwb-adapter/route_adapter.py).

Coordinates: the adapter's frame is the RM2's own (origin at the RM2's centre, antenna end at -Y), placed at (100, 100).
 - Castellated part: the RM2's outline x -7.25..7.25, y -0.75..8.25, its pads 3-18 on the edge (RM2_Castellated). RM2 pads
   1, 21 (GND) and 2, 19, 20 (NC) are left off, so the module part comes down to y -0.75: a 3 mm strip below the module
   for the lines to re-sort in. On rev D that strip lies over the RM2's own pads 1, 2, 19-21 and bare board.
 - Module part: x -11..11, y -20..-0.75. The LWB+ on its side (rotation -90), centre (0, -11.5): its pads 28-41 face the
   castellations, the SDIO / supply row (15-27) is the west end, the keep-out end and MHF4 connector the east end. On its
   side the module's pins come out nearly in the RM2's order (upright they are mirrored), and it sticks out less.
   On a rev D board (RM2 centre (154.15, 145.75), rotated 180) this part lies over rev D's old RF keep-out strip and then
   past the board edge: about 11.8 mm beyond rev D's south edge, 2.8 mm beyond its east edge.
"""
import os, re, subprocess, tempfile, pcbnew

HERE = os.path.dirname(os.path.abspath(__file__))
K = '/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli'
FPLIB = '/Applications/KiCad/KiCad.app/Contents/SharedSupport/footprints'
mm = pcbnew.FromMM
O = (100.0, 100.0)
def P(x, y): return pcbnew.VECTOR2I(mm(O[0] + x), mm(O[1] + y))

OUTLINE = [(-7.25, 8.25), (7.25, 8.25), (7.25, -0.75), (11.0, -0.75), (11.0, -20.0), (-11.0, -20.0), (-11.0, -0.75), (-7.25, -0.75)]
PLACE = {  # ref: (x, y, rotation)
    'J1': (0, 0, 0),
    'M1': (0, -11.5, -90),
    'X1': (0.0, 2.5, 0),        # 32.768 kHz oscillator, middle of the castellated part
    'C1': (-2.6, 2.5, 90),      # X1's 100 nF
    'C2': (5.5, 4.0, 90),       # VIN 10 uF by the VIN castellation (16)
    'C3': (4.5, 6.2, 0),        # VDDIO 100 nF by the VDDIO castellation (14)
}

def netlist():
    out = os.path.join(tempfile.mkdtemp(), 'a.net')
    subprocess.run([K, 'sch', 'export', 'netlist', '--format', 'kicadsexpr', '-o', out, os.path.join(HERE, 'lwb-adapter.kicad_sch')],
                   capture_output=True, check=True)
    s = open(out).read()
    comps = {}
    for c in re.split(r'\n\t\t\(comp\n', s.split('(components', 1)[1].split('(libparts', 1)[0])[1:]:
        ref = re.search(r'\(ref "([^"]+)"\)', c).group(1)
        if ref.startswith('#'): continue
        fields = dict(re.findall(r'\(field\s*\(name "([^"]+)"\) "([^"]*)"\)', c))
        comps[ref] = (re.search(r'\(value "([^"]*)"\)', c).group(1), re.search(r'\(footprint "([^"]*)"\)', c).group(1), fields)
    pins = {}
    for n in re.split(r'\n\t\t\(net\n', s.split('(nets', 1)[1])[1:]:
        name = re.search(r'\(name "([^"]*)"\)', n).group(1)
        for nd in re.findall(r'\(node(.*?)\n\t\t\t\)', n, re.S):
            pins[(re.search(r'\(ref "([^"]+)"\)', nd).group(1), re.search(r'\(pin "([^"]+)"\)', nd).group(1))] = name
    return comps, pins

def main(path=os.path.join(HERE, 'lwb-adapter.kicad_pcb')):
    comps, pins = netlist()
    b = pcbnew.CreateEmptyBoard() if hasattr(pcbnew, 'CreateEmptyBoard') else pcbnew.BOARD()
    b.SetCopperLayerCount(2)
    keep = []
    nets = {}
    for name in sorted(set(pins.values())):
        n = pcbnew.NETINFO_ITEM(b, name); b.Add(n); nets[name] = n; keep.append(n)
    for ref, (val, fpid, fields) in sorted(comps.items()):
        lib, name = fpid.split(':')
        d = os.path.join(HERE, lib + '.pretty') if lib == 'lwb-adapter-lib' else os.path.join(FPLIB, lib + '.pretty')
        f = pcbnew.FootprintLoad(d, name); f.SetFPIDAsString(fpid)
        f.SetReference(ref); f.SetValue(val)
        for k in ('LCSC', 'MPN'):
            if k in fields: f.SetField(k, fields[k])
        for fld in f.GetFields():                       # part numbers stay off the silkscreen
            if fld.GetName() in ('LCSC', 'MPN'): fld.SetVisible(False)
        x, y, r = PLACE[ref]; f.SetPosition(P(x, y)); f.SetOrientationDegrees(r)
        for p in f.Pads():
            k = (ref, p.GetNumber())
            if k in pins: p.SetNet(nets[pins[k]])
            if pins.get(k) == 'GND' and ref in ('J1', 'M1'):   # castellations and module ground pads join the pours solid
                p.SetLocalZoneConnection(pcbnew.ZONE_CONNECTION_FULL)
        b.Add(f); keep.append(f)
    for a, c in zip(OUTLINE, OUTLINE[1:] + OUTLINE[:1]):
        s = pcbnew.PCB_SHAPE(b); s.SetShape(pcbnew.SHAPE_T_SEGMENT); s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(mm(0.05))
        s.SetStart(P(*a)); s.SetEnd(P(*c)); b.Add(s); keep.append(s)
    for L in (pcbnew.F_Cu, pcbnew.B_Cu):          # ground on both sides, the module's keep-out comes from its footprint
        z = pcbnew.ZONE(b); z.SetLayer(L); z.SetNet(nets['GND']); z.SetLocalClearance(mm(0.2)); z.SetMinThickness(mm(0.2))
        z.SetPadConnection(pcbnew.ZONE_CONNECTION_THERMAL); z.SetThermalReliefGap(mm(0.2)); z.SetThermalReliefSpokeWidth(mm(0.25))
        o = z.Outline(); o.NewOutline()
        for v in OUTLINE: o.Append(mm(O[0] + v[0]), mm(O[1] + v[1]))
        b.Add(z); keep.append(z)
    t = pcbnew.PCB_TEXT(b); t.SetText('LWB+ for RM2\nrev D adapter A'); t.SetLayer(pcbnew.B_SilkS); t.SetMirrored(True)
    t.SetPosition(P(0, -11.5)); t.SetTextSize(pcbnew.VECTOR2I(mm(1.0), mm(1.0))); t.SetTextThickness(mm(0.15)); b.Add(t); keep.append(t)
    for txt, (x, y), size in (('LWB+ > RM2', (-2.3, 6.35), 0.8), ('rev D', (-2.3, 5.25), 0.8)):
        t = pcbnew.PCB_TEXT(b); t.SetText(txt); t.SetLayer(pcbnew.F_SilkS); t.SetPosition(P(x, y))
        t.SetTextSize(pcbnew.VECTOR2I(mm(size), mm(size))); t.SetTextThickness(mm(0.12)); b.Add(t); keep.append(t)
    pcbnew.SaveBoard(path, b)
    print('lwb-adapter.kicad_pcb written,', len(comps), 'parts,', len(nets), 'nets')

if __name__ == '__main__':
    main()
