#!/usr/bin/env python3
"""Writes BOM.csv in the wifirom layout (Designator, Qty, Value, Footprint, MPN, LCSC, Fit) from lwb-adapter.kicad_pcb,
whose fields follow the schematic. Fit: JLC = JLC places it (it is in jlc/lwb-adapter-bom.csv); hand = fitted by hand
(excluded from the JLC files); test pad = bare copper, nothing fitted; no LCSC = to be fitted, no JLC number (sourcing open). Fiducials are left out.
Usage: gen_bom.py   (run with KiCad's Python, which has pcbnew)"""
import collections, csv, os, re
import pcbnew
here = os.path.dirname(os.path.abspath(__file__))
board = pcbnew.LoadBoard(os.path.join(here, 'lwb-adapter.kicad_pcb'))
field = lambda fp, k: fp.GetField(k).GetText().strip() if fp.HasField(k) else ''
natural = lambda r: [int(x) if x.isdigit() else x for x in re.split(r'(\d+)', r)]
groups = collections.OrderedDict()
for fp in board.GetFootprints():
    ref = fp.GetReference()
    if ref.startswith('FID'): continue
    lcsc = field(fp, 'LCSC')
    fit = ('DNP' if fp.IsDNP() else 'test pad' if ref.startswith('TP') else 'hand' if fp.IsExcludedFromBOM() else
           'JLC' if re.fullmatch(r'C\d+', lcsc) else 'no LCSC')
    key = (fp.GetValue(), fp.GetFPID().GetLibItemName().wx_str(), field(fp, 'MPN'), lcsc, fit)
    groups.setdefault(key, []).append(ref)
rows = sorted(((sorted(v, key=natural), k) for k, v in groups.items()), key=lambda r: natural(r[0][0]))
with open(os.path.join(here, 'BOM.csv'), 'w', newline='') as f:
    w = csv.writer(f); w.writerow(['Designator', 'Qty', 'Value', 'Footprint', 'MPN', 'LCSC', 'Fit'])
    for refs, (val, fpn, mpn, lcsc, fit) in rows: w.writerow([','.join(refs), len(refs), val, fpn, mpn, lcsc, fit])
c = collections.Counter()
for refs, k in rows: c[k[4]] += len(refs)
print(sum(c.values()), 'parts on', len(rows), 'lines:', dict(c))
