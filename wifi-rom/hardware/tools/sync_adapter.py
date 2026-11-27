#!/usr/bin/env python3
"""Bring a routed adapter board in line with its schematic without regenerating it, so routing survives.
Copies DNP, BOM exclusion, value and part fields from parts.json, and gives pads the schematic leaves unconnected
the `unconnected-(...)` nets KiCad's netlist names them with. Run with KiCad's Python.
Usage: sync_adapter.py <board.kicad_pcb> <parts.json> <netlist from kicad-cli sch export netlist --format kicadsexpr>"""
import json
import re
import sys

sys.path.insert(0, '/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/3.9/lib/python3.9/site-packages')
import pcbnew

board, parts_path, netlist = sys.argv[1:4]
b = pcbnew.LoadBoard(board)
parts = json.load(open(parts_path))
changed = 0

def hide_fields(fp):
    """SetField makes new fields visible, which prints part numbers on the silkscreen. Keep only the reference."""
    n = 0
    for f in fp.GetFields():
        if not f.IsReference() and f.IsVisible():
            f.SetVisible(False)
            n += 1
    return n

for ref, p in parts.items():
    fp = b.FindFootprintByReference(ref)
    if fp is None:
        sys.exit(f'{ref} is in the schematic but not on the board')
    want_bom = not p.get('in_bom', True)
    if fp.IsDNP() != bool(p['dnp']) or fp.IsExcludedFromBOM() != want_bom:
        fp.SetDNP(bool(p['dnp']))
        fp.SetExcludedFromBOM(want_bom)
        changed += 1
    if fp.GetValue() != p['value']:
        fp.SetValue(p['value'])
        changed += 1
    if fp.HasField('manufacturer_pn') and p['fields'].get('MPN') and fp.GetFieldText('manufacturer_pn') != p['fields']['MPN']:
        fp.SetField('manufacturer_pn', p['fields']['MPN'])
        changed += 1
    # Footprints imported from Raspberry Pi's board carry Windows-local datasheet paths and their own part descriptions; the schematic wins.
    for k, v in list(p['fields'].items()) + [('Datasheet', ''), ('Description', '')]:
        if fp.GetFieldText(k) != v if fp.HasField(k) else True:
            fp.SetField(k, v)
            changed += 1
    changed += hide_fields(fp)

# Each net block in KiCad's s-expression netlist: (net (code ..) (name "..") (class ..) (node (ref "..") (pin "..") ...) ...)
text = open(netlist, encoding='utf-8').read()
for block in re.split(r'\(net\s*\(code ', text)[1:]:
    name = re.search(r'\(name "([^"]*)"\)', block).group(1)
    name = name.replace('/', '{slash}')  # board net names store '/' escaped
    if not name.startswith('unconnected-'):
        continue
    for ref, pin in re.findall(r'\(node\s*\(ref "([^"]*)"\)\s*\(pin "([^"]*)"\)', block):
        pad = b.FindFootprintByReference(ref).FindPadByNumber(pin)
        if pad.GetNetname() == name:
            continue
        if pad.GetNetCode() > 0:
            sys.exit(f'{ref}.{pin} is on {pad.GetNetname()} but the schematic leaves it unconnected')
        ni = b.FindNet(name)
        if ni is None:
            ni = pcbnew.NETINFO_ITEM(b, name)
            b.Add(ni)
        pad.SetNet(ni)
        changed += 1

pro = board[:-len('.kicad_pcb')] + '.kicad_pro'
saved_pro = open(pro, 'rb').read()
pcbnew.SaveBoard(board, b)
open(pro, 'wb').write(saved_pro)   # SaveBoard rewrites the .kicad_pro with defaults; keep the rules
print('changes', changed)
