#!/usr/bin/env python3
"""Writes <board>/BOM.csv and prints a table from <board>/parts.json. Usage: gen_bom.py <board dir>"""
import collections
import csv
import json
import os
import re
import sys

d = sys.argv[1]
parts = json.load(open(os.path.join(d, 'parts.json')))
groups = collections.OrderedDict()
for ref, p in parts.items():
    if p['fields'].get('LCSC') == 'not assembled' and ref.startswith('TP'):
        continue
    key = (p['value'], p['footprint'], p['fields'].get('MPN', ''), p['fields'].get('LCSC', ''), p['dnp'])
    groups.setdefault(key, []).append(ref)
natural = lambda r: [int(x) if x.isdigit() else x for x in re.split(r'(\d+)', r)]
rows = sorted(((sorted(v, key=natural), k) for k, v in groups.items()), key=lambda r: natural(r[0][0]))
with open(os.path.join(d, 'BOM.csv'), 'w', newline='') as f:
    w = csv.writer(f)
    w.writerow(['Designator', 'Qty', 'Value', 'Footprint', 'MPN', 'LCSC', 'Fit'])
    for refs, (val, fp, mpn, lcsc, dnp) in rows:
        w.writerow([','.join(refs), len(refs), val, fp.split(':')[1], mpn, lcsc, 'DNP' if dnp else 'fit'])
print(sum(len(r) for r, _ in rows), 'parts on', len(rows), 'lines')
