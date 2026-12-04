#!/usr/bin/env python3
"""Writes lwb-adapter.kicad_pro, the adapter's design rules (KiCad's SaveBoard writes a default project file beside the board,
so this runs after the last board step). Rules: JLCPCB's standard 2-layer process with margin: 0.15 mm tracks and
clearance (0.25 mm for VIN, VDDIO, GND), 0.5 / 0.3 mm vias, 0.25 mm copper to edge (castellated pads exempt)."""
import json, os
HERE = os.path.dirname(os.path.abspath(__file__))
d = json.load(open(os.path.join(HERE, '../../../wifi-rom/hardware/tools/adapter.kicad_pro.template')))
d['meta']['filename'] = 'lwb-adapter.kicad_pro'
d['board']['design_settings']['rules'].update(min_clearance=0.127, min_track_width=0.127, min_via_diameter=0.5,
    min_through_hole_diameter=0.3, min_via_annular_width=0.1, min_copper_edge_clearance=0.25, min_hole_clearance=0.25)
for c in d['net_settings']['classes']:
    if c['name'] == 'Default': c.update(track_width=0.15, clearance=0.15, via_diameter=0.5, via_drill=0.3)
    if c['name'] == 'Power': c.update(track_width=0.25, clearance=0.15, via_diameter=0.5, via_drill=0.3)
d['net_settings']['netclass_patterns'] = [{'netclass': 'Power', 'pattern': p} for p in ('VIN', 'VDDIO', 'GND')]
json.dump(d, open(os.path.join(HERE, 'lwb-adapter.kicad_pro'), 'w'), indent=2)
print('lwb-adapter.kicad_pro written')
